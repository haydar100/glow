#include <functional>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <QNetworkDatagram>
#include <QUdpSocket>

#include "backend.h"
#include "circadian.h"
#include "cli.h"
#include "instance.h"
#include "scheduler.h"
#include "tray.h"
#include "theme.h"
#include "translator.h"
#include "wiz.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// A WiZ bulb on a loopback address: answers getPilot and getSystemConfig the
// way real bulbs do, and keeps every setPilot it is sent.
class FakeBulb : public QObject {
public:
    FakeBulb(const QString &address, quint16 port, const QString &mac, const QString &module)
        : m_mac(mac), m_module(module) {
        m_ok = m_socket.bind(QHostAddress(address), port);
        connect(&m_socket, &QUdpSocket::readyRead, this, [this] {
            while (m_socket.hasPendingDatagrams()) {
                const QNetworkDatagram in = m_socket.receiveDatagram();
                const QJsonObject message = QJsonDocument::fromJson(in.data()).object();
                const QString method = message.value("method").toString();
                if (deaf && method == "setPilot")
                    continue;
                QJsonObject result;
                if (method == "getPilot") {
                    if (silent)
                        continue;
                    result = pilot;
                    result["mac"] = m_mac;
                } else if (method == "getSystemConfig") {
                    result = {{"mac", m_mac}, {"moduleName", m_module}};
                } else if (method == "setPilot") {
                    const QJsonObject params = message.value("params").toObject();
                    sent << params;
                    for (auto it = params.begin(); it != params.end(); ++it)
                        pilot[it.key()] = it.value();
                    result = {{"success", true}};
                }
                m_socket.writeDatagram(QJsonDocument(QJsonObject{{"method", method}, {"result", result}}).toJson(QJsonDocument::Compact),
                                       in.senderAddress(), in.senderPort());
            }
        });
    }
    bool ok() const { return m_ok; }
    quint16 port() const { return m_socket.localPort(); }

    QJsonObject pilot{{"state", true}, {"dimming", 80}, {"temp", 3000}, {"sceneId", 0}};
    QList<QJsonObject> sent;
    bool silent = false;  // ignores getPilot
    bool deaf = false;    // ignores setPilot

private:
    QUdpSocket m_socket;
    QString m_mac, m_module;
    bool m_ok = false;
};

// Two bulbs, a color one and a white one, and a Backend that scans only them.
struct Home {
    QTemporaryDir config;
    std::unique_ptr<FakeBulb> color, white;
    std::unique_ptr<Backend> backend;

    bool start() {
        color = std::make_unique<FakeBulb>("127.0.0.1", 0, "aa0000000001", "ESP24_SHRGBC_01");
        if (!color->ok())
            return false;
        white = std::make_unique<FakeBulb>("127.0.0.2", color->port(), "aa0000000002", "ESP14_SHTW1C_01");
        return white->ok() && restart();
    }
    bool restart() {
        backend = std::make_unique<Backend>(config.path(), color->port());
        // The lights are listed in the order they answer, so on a first scan
        // the color one is found alone before the white one is asked: the
        // order is the same on every run, however the two would race.
        if (backend->lights()->count() == 0 && backend->circadianCount() == 0 && !QFile::exists(config.filePath("lights.json"))) {
            backend->setScanTargets({QHostAddress("127.0.0.1")});
            backend->scan();
            if (!QTest::qWaitFor([&] { return backend->lights()->count() == 1; }))
                return false;
        }
        backend->setScanTargets({QHostAddress("127.0.0.1"), QHostAddress("127.0.0.2"), QHostAddress("127.0.0.3")});
        backend->scan();
        return QTest::qWaitFor([&] {
            const auto &lights = backend->lights()->lights();
            return lights.size() == 2 && !lights[0].module.isEmpty() && !lights[1].module.isEmpty();
        });
    }
    int row(const QString &mac) const { return backend->lights()->indexOfMac(mac); }
    const Light &light(const QString &mac) const { return backend->lights()->lights().at(row(mac)); }
};

} // namespace

class GlowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void parsesWhatABulbReports() {
        wiz::Pilot white = wiz::parsePilot(QJsonObject{{"mac", "ab"}, {"state", true}, {"dimming", 5}, {"temp", 2700}, {"sceneId", 11}});
        QVERIFY(white.valid);
        QVERIFY(white.on);
        QCOMPARE(white.brightness, 10);
        QCOMPARE(white.temperature, 2700);
        QVERIFY(!white.color.isValid());
        QCOMPARE(white.scene, 11);

        wiz::Pilot color = wiz::parsePilot(QJsonObject{{"state", false}, {"r", 255}, {"g", 0}, {"b", 128}, {"dimming", 50}});
        QVERIFY(!color.on);
        QCOMPARE(color.color, QColor(255, 0, 128));
        QCOMPARE(color.temperature, 0);

        QVERIFY(!wiz::parsePilot(QJsonObject{{"success", true}}).valid);
    }

    void knowsWhatEachModuleCanDo() {
        QVERIFY(wiz::moduleHasColor("ESP24_SHRGBC_01"));
        QVERIFY(wiz::moduleHasTemperature("ESP24_SHRGBC_01"));
        QVERIFY(!wiz::moduleHasColor("ESP14_SHTW1C_01"));
        QVERIFY(wiz::moduleHasTemperature("ESP14_SHTW1C_01"));
        QVERIFY(!wiz::moduleHasTemperature("ESP06_SHDW1_01"));
        QVERIFY(wiz::isWhiteScene(12));
        QVERIFY(!wiz::isWhiteScene(4));
        // Warm whites are orange, cool ones blue.
        QVERIFY(wiz::kelvinToColor(2200).red() > wiz::kelvinToColor(2200).blue());
        QVERIFY(wiz::kelvinToColor(9000).blue() > wiz::kelvinToColor(9000).red());
    }

    void findsTheLights() {
        Home home;
        QVERIFY(home.start());
        const Light &color = home.light("aa0000000001");
        QCOMPARE(color.ip, QString("127.0.0.1"));
        QVERIFY(color.on);
        QCOMPARE(color.brightness, 80);
        QCOMPARE(color.temperature, 3000);
        QVERIFY(color.hasColor());
        QVERIFY(!home.light("aa0000000002").hasColor());
        QVERIFY(home.backend->lights()->anyColor());
        QTRY_VERIFY(!home.backend->scanning());
    }

    void sendsOneChangeForADrag() {
        Home home;
        QVERIFY(home.start());
        const int row = home.row("aa0000000001");
        for (int value = 20; value <= 60; value += 10)
            home.backend->setBrightness(row, value);
        QCOMPARE(home.light("aa0000000001").brightness, 60);
        QTRY_COMPARE(home.color->sent.size(), 1);
        QTest::qWait(150);
        QCOMPARE(home.color->sent.size(), 1);
        QCOMPARE(home.color->sent[0].value("dimming").toInt(), 60);
        QVERIFY(home.white->sent.isEmpty());
    }

    void colorReplacesWhite() {
        Home home;
        QVERIFY(home.start());
        const int row = home.row("aa0000000001");
        home.backend->setTemperature(row, 5000);
        home.backend->setColor(row, QColor(255, 0, 0));
        QTRY_COMPARE(home.color->sent.size(), 1);
        const QJsonObject sent = home.color->sent[0];
        QCOMPARE(sent.value("r").toInt(), 255);
        QVERIFY(!sent.contains("temp"));
        QCOMPARE(home.light("aa0000000001").mode(), QString("color"));
    }

    void allLightsGetWhatEachCanShow() {
        Home home;
        QVERIFY(home.start());
        home.backend->setColor(-1, QColor(0, 0, 255));
        home.backend->setScene(-1, 4);  // Party, color only
        home.backend->setTemperature(-1, 2000);
        QTRY_COMPARE(home.color->sent.size(), 1);
        QTRY_COMPARE(home.white->sent.size(), 1);
        // The white bulb starts at 2700 K, the color one at 2200 K.
        QCOMPARE(home.white->sent[0].value("temp").toInt(), 2700);
        QCOMPARE(home.color->sent[0].value("temp").toInt(), 2200);
        QVERIFY(!home.white->sent[0].contains("sceneId"));
    }

    void togglesAllTogether() {
        Home home;
        QVERIFY(home.start());
        home.backend->setPower(home.row("aa0000000002"), false);
        QVERIFY(home.backend->lights()->anyOn());
        home.backend->togglePower(-1);
        QVERIFY(!home.backend->lights()->anyOn());
        QTRY_VERIFY(!home.color->sent.isEmpty() && !home.color->sent.last().value("state").toBool());
        QTRY_VERIFY(!home.white->sent.isEmpty() && !home.white->sent.last().value("state").toBool());
    }

    void remembersNames() {
        Home home;
        QVERIFY(home.start());
        home.backend->rename(home.row("aa0000000002"), "  Desk  ");
        QCOMPARE(home.light("aa0000000002").name, QString("Desk"));
        QVERIFY(home.restart());
        QCOMPARE(home.light("aa0000000002").name, QString("Desk"));
        // Named lights come first.
        QCOMPARE(home.row("aa0000000002"), 0);
    }

    void commandsDriveTheLightsWithoutAWindow() {
        Home home;
        QVERIFY(home.start());
        const QString config = home.config.path();
        const quint16 port = home.color->port();
        home.backend.reset();  // the command finds the lights from what was saved

        QCOMPARE(cli::run({"glow", "status", "--json"}, config, port), 0);
        QCOMPARE(cli::run({"glow", "toggle", "--json"}, config, port), 0);
        QVERIFY(!home.color->pilot.value("state").toBool());
        QVERIFY(!home.white->pilot.value("state").toBool());

        QCOMPARE(cli::run({"glow", "on", "AA0000000002"}, config, port), 0);
        QVERIFY(home.white->pilot.value("state").toBool());
        QVERIFY(!home.color->pilot.value("state").toBool());

        QCOMPARE(cli::run({"glow", "on", "Nowhere"}, config, port), 1);
        // A light that never confirms is a failure, not a quiet success.
        home.color->deaf = true;
        QCOMPARE(cli::run({"glow", "off"}, config, port), 1);
    }

    void findsWhereATimeZoneIs() {
        const QByteArray table = "+5050+00420\tEurope/Brussels\n@Europe/Brussels\tEurope/Amsterdam\n-3352+15113\tAustralia/Sydney\n";
        const circadian::Location amsterdam = circadian::locationOfZone("Europe/Amsterdam", table);
        QVERIFY(amsterdam.valid);
        QCOMPARE(qRound(amsterdam.latitude * 100), 5083);
        QCOMPARE(qRound(amsterdam.longitude * 100), 433);
        QVERIFY(circadian::locationOfZone("Australia/Sydney", table).latitude < -33);
        QVERIFY(!circadian::locationOfZone("Mars/Olympus", table).valid);
        // The table compiled into the app knows the zones and their aliases.
        QFile file(":/zones.tab");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(circadian::locationOfZone("Europe/Amsterdam", file.readAll()).valid);
    }

    void knowsWhenTheSunRisesAndSets() {
        const circadian::Location brussels{true, 50.83, 4.33};
        const QTimeZone zone("Europe/Brussels");
        const circadian::Sun summer = circadian::sunOn(QDate(2026, 6, 21), brussels, zone);
        QVERIFY2(qAbs(summer.sunrise.msecsTo(QTime(5, 29))) < 5 * 60000, qPrintable(summer.sunrise.toString()));
        QVERIFY2(qAbs(summer.sunset.msecsTo(QTime(22, 0))) < 5 * 60000, qPrintable(summer.sunset.toString()));
        const circadian::Sun winter = circadian::sunOn(QDate(2026, 12, 21), brussels, zone);
        QVERIFY2(qAbs(winter.sunrise.msecsTo(QTime(8, 44))) < 5 * 60000, qPrintable(winter.sunrise.toString()));
        QVERIFY2(qAbs(winter.sunset.msecsTo(QTime(16, 39))) < 5 * 60000, qPrintable(winter.sunset.toString()));
        // No sunset at the pole in June: a plain day instead.
        const circadian::Sun polar = circadian::sunOn(QDate(2026, 6, 21), {true, 85, 0}, QTimeZone::UTC);
        QCOMPARE(polar.sunrise, QTime(7, 0));
    }

    void followsTheDay() {
        const circadian::Sun sun{QTime(7, 0), QTime(19, 0)};
        QCOMPARE(circadian::stepAt(QTime(3, 0), sun).kelvin, 2200);
        QCOMPARE(circadian::stepAt(QTime(3, 0), sun).brightness, 40);
        QCOMPARE(circadian::stepAt(QTime(13, 0), sun).kelvin, 5500);
        QCOMPARE(circadian::stepAt(QTime(13, 0), sun).brightness, 100);
        const circadian::Step morning = circadian::stepAt(QTime(7, 0), sun);
        QVERIFY(morning.kelvin > 2200 && morning.kelvin < 4000);
        const circadian::Step evening = circadian::stepAt(QTime(20, 0), sun);
        QVERIFY(evening.kelvin < 3000 && evening.brightness < 85);
        // Never a jump of more than a little from one minute to the next.
        for (int minute = 1; minute < 1440; ++minute) {
            const auto a = circadian::stepAt(QTime(0, 0).addSecs((minute - 1) * 60), sun);
            const auto b = circadian::stepAt(QTime(0, 0).addSecs(minute * 60), sun);
            QVERIFY(qAbs(a.kelvin - b.kelvin) <= 100);
            QVERIFY(qAbs(a.brightness - b.brightness) <= 2);
        }
    }

    void followsTheWhitesItIsGiven() {
        const circadian::Sun sun{QTime(7, 0), QTime(19, 0)};
        const circadian::Range range{2700, 4500};
        QCOMPARE(circadian::stepAt(QTime(3, 0), sun, range).kelvin, 2700);
        QCOMPARE(circadian::stepAt(QTime(13, 0), sun, range).kelvin, 4500);
        for (int minute = 0; minute < 1440; minute += 7) {
            const int k = circadian::stepAt(QTime(0, 0).addSecs(minute * 60), sun, range).kelvin;
            QVERIFY2(k >= 2700 && k <= 4500, qPrintable(QString::number(k)));
        }
    }

    void followsTheUsersHours() {
        circadian::Schedule schedule;
        schedule.ownHours = true;
        schedule.week = {QTime(7, 0), QTime(23, 0)};
        const circadian::Sun sun;  // ignored with hours of one's own
        const QDate friday(2026, 3, 20);
        const auto at = [&](const QDate &date, QTime time) {
            return circadian::stepOn(QDateTime(date, time), schedule, sun);
        };
        // Night until the day starts, full day in the middle, and night again
        // once it starts, with a warm evening before.
        QCOMPARE(at(friday, QTime(6, 30)).kelvin, 2200);
        QCOMPARE(at(friday, QTime(6, 30)).brightness, 40);
        QVERIFY(at(friday, QTime(7, 30)).kelvin > 2200);
        // Midway between an hour after the day starts and three and a half
        // hours before night, as noon sits between sunrise and sunset.
        QCOMPARE(at(friday, QTime(13, 45)).kelvin, 5500);
        QCOMPARE(at(friday, QTime(13, 45)).brightness, 100);
        const circadian::Step evening = at(friday, QTime(21, 0));
        QVERIFY(evening.kelvin > 2200 && evening.kelvin < 4000);
        QCOMPARE(at(friday, QTime(23, 0)).kelvin, 2200);
        QCOMPARE(at(friday, QTime(23, 0)).brightness, 40);

        // A night owl's night starts after midnight, and the hour past
        // midnight still belongs to the evening before.
        schedule.week = {QTime(9, 30), QTime(1, 30)};
        // (The last hour before night is already at its warmest white, and
        // still dimming.)
        QVERIFY(at(friday, QTime(0, 30)).brightness > 40);
        QVERIFY(at(friday.addDays(-1), QTime(23, 30)).kelvin > 2200);
        QCOMPARE(at(friday, QTime(2, 0)).brightness, 40);
        QCOMPARE(at(friday, QTime(9, 0)).kelvin, 2200);
        QCOMPARE(at(friday, QTime(16, 0)).kelvin, 5500);

        // Weekends keep hours of their own: Saturday sleeps in, and Friday's
        // night is still the weekday's.
        schedule.week = {QTime(6, 0), QTime(22, 0)};
        schedule.weekendHours = true;
        schedule.weekend = {QTime(9, 0), QTime(0, 30)};
        const QDate saturday = friday.addDays(1);
        QVERIFY(at(friday, QTime(7, 30)).kelvin > 2200);
        QCOMPARE(at(saturday, QTime(7, 30)).kelvin, 2200);
        QCOMPARE(at(saturday, QTime(0, 15)).brightness, 40);
        QVERIFY(at(saturday, QTime(22, 0)).kelvin > 2200);
        QVERIFY(at(saturday.addDays(1), QTime(0, 15)).brightness > 40);
        QCOMPARE(at(saturday.addDays(2), QTime(7, 30)), at(friday, QTime(7, 30)));

        // Without hours of its own, it follows the sun as before.
        schedule.ownHours = false;
        QCOMPARE(at(friday, QTime(6, 30)), circadian::stepAt(QTime(6, 30), sun));
    }

    void changingTheHoursMovesTheLights() {
        Home home;
        QVERIFY(home.start());
        Backend &backend = *home.backend;
        QDateTime now(QDate(2026, 3, 20), QTime(20, 0));
        backend.setClock([&] { return now; });
        backend.setLocation({});  // 7:00 to 19:00: night comes at 22:30
        backend.setCircadian(home.row("aa0000000001"), true);
        QTRY_COMPARE(home.color->sent.size(), 1);
        const int bySun = home.color->sent[0].value("temp").toInt();
        QVERIFY(bySun < 4000);

        // Hours that run late keep eight in the evening cool and bright,
        // where the sun had already made it warm.
        QVERIFY(backend.setHours(false, 9 * 60, 90));
        backend.setOwnHours(true);
        QTRY_COMPARE(home.color->sent.size(), 2);
        QVERIFY(home.color->sent[1].value("temp").toInt() > bySun + 1000);
        QCOMPARE(home.color->sent[1].value("dimming").toInt(), 100);
        QVERIFY(home.light("aa0000000001").circadian);

        // A day too short or too long changes nothing.
        QVERIFY(!backend.setHours(false, 9 * 60, 12 * 60));
        QVERIFY(!backend.setHours(false, 6 * 60, 3 * 60));
        QCOMPARE(backend.dayStart(), 9 * 60);
        QCOMPARE(backend.nightStart(), 90);
        QVERIFY(backend.validHours(23 * 60, 9 * 60));

        // Remembered, weekends included.
        backend.setWeekendHours(true);
        QVERIFY(backend.setHours(true, 10 * 60, 2 * 60));
        QTest::qWait(600);
        QVERIFY(home.restart());
        Backend &again = *home.backend;
        QVERIFY(again.ownHours());
        QVERIFY(again.weekendHours());
        QCOMPARE(again.dayStart(), 9 * 60);
        QCOMPARE(again.nightStart(), 90);
        QCOMPARE(again.weekendDayStart(), 10 * 60);
        QCOMPARE(again.weekendNightStart(), 2 * 60);
    }

    void changingTheWhitesMovesTheLights() {
        Home home;
        QVERIFY(home.start());
        Backend &backend = *home.backend;
        QDateTime now(QDate(2026, 3, 20), QTime(13, 0));
        backend.setClock([&] { return now; });
        backend.setLocation({});
        backend.setCircadian(home.row("aa0000000001"), true);
        QTRY_COMPARE(home.color->sent.size(), 1);
        QCOMPARE(home.color->sent[0].value("temp").toInt(), 5500);

        // A cooler limit for the day: the light follows at once, and still
        // follows afterwards rather than taking it for a change made elsewhere.
        backend.setDayKelvin(4500);
        QTRY_COMPARE(home.color->sent.size(), 2);
        QCOMPARE(home.color->sent[1].value("temp").toInt(), 4500);
        backend.refresh();
        QTest::qWait(300);
        backend.applyCircadian();
        QVERIFY(home.light("aa0000000001").circadian);
        // Out of range is held to what bulbs can show.
        backend.setNightKelvin(1000);
        QCOMPARE(backend.nightKelvin(), 2200);

        // Remembered once the slider rests.
        backend.setNightKelvin(2700);
        QTest::qWait(600);
        QVERIFY(home.restart());
        QCOMPARE(home.backend->nightKelvin(), 2700);
        QCOMPARE(home.backend->dayKelvin(), 4500);
    }

    void runsTheCircadianRhythm() {
        Home home;
        QVERIFY(home.start());
        Backend &backend = *home.backend;
        QDateTime now(QDate(2026, 3, 20), QTime(22, 30));
        backend.setClock([&] { return now; });
        backend.setLocation({});  // 7:00 to 19:00
        QList<bool> scheduled;
        backend.setScheduler([&](bool on) { scheduled << on; });

        // The white light is off: it follows, but isn't turned on.
        backend.setPower(home.row("aa0000000002"), false);
        QTRY_VERIFY(!home.white->pilot.value("state").toBool());
        home.white->sent.clear();
        backend.setCircadian(-1, true);
        QCOMPARE(scheduled, QList<bool>{true});
        QVERIFY(backend.lights()->allCircadian());
        QTRY_COMPARE(home.color->sent.size(), 1);
        QCOMPARE(home.color->sent[0].value("temp").toInt(), 2200);
        QCOMPARE(home.color->sent[0].value("dimming").toInt(), 40);
        QVERIFY(!home.color->sent[0].contains("state"));
        QTest::qWait(150);
        QVERIFY(home.white->sent.isEmpty());

        // Turned on, it comes on at the step it is at: 2700 K is as warm as
        // a white bulb goes.
        backend.setPower(home.row("aa0000000002"), true);
        QTRY_COMPARE(home.white->sent.size(), 1);
        QCOMPARE(home.white->sent[0].value("temp").toInt(), 2700);
        QVERIFY(home.white->sent[0].value("state").toBool());

        // Noon brings daylight.
        now.setTime(QTime(13, 0));
        backend.applyCircadian();
        QTRY_COMPARE(home.color->sent.size(), 2);
        QCOMPARE(home.color->sent[1].value("temp").toInt(), 5500);
        QCOMPARE(home.color->sent[1].value("dimming").toInt(), 100);

        // A color picked by hand stops the rhythm on that light alone.
        backend.setColor(home.row("aa0000000001"), Qt::red);
        QVERIFY(!home.light("aa0000000001").circadian);
        QVERIFY(home.light("aa0000000002").circadian);

        // A change made from a phone is seen at the next step, and respected.
        home.white->pilot["dimming"] = 30;
        backend.refresh();
        QTRY_COMPARE(home.light("aa0000000002").brightness, 30);
        backend.applyCircadian();
        QVERIFY(!home.light("aa0000000002").circadian);
        QTRY_COMPARE(scheduled.last(), false);
    }

    void remembersTheRhythm() {
        Home home;
        QVERIFY(home.start());
        home.backend->setCircadian(home.row("aa0000000002"), true);
        QTRY_VERIFY(!home.white->sent.isEmpty());
        QVERIFY(home.restart());
        QVERIFY(home.light("aa0000000002").circadian);
        QVERIFY(!home.light("aa0000000001").circadian);
        QCOMPARE(home.backend->circadianCount(), 1);
        // What was sent last is remembered, so the next step carries on
        // rather than taking its own last step for someone else's change.
        home.backend->applyCircadian();
        QVERIFY(home.light("aa0000000002").circadian);
    }

    void circadianCommands() {
        Home home;
        QVERIFY(home.start());
        const QString config = home.config.path();
        const quint16 port = home.color->port();
        home.backend.reset();

        // Nothing follows the rhythm: the step does nothing, without the network.
        QCOMPARE(cli::run({"glow", "circadian"}, config, port), 0);
        QVERIFY(home.color->sent.isEmpty());
        QCOMPARE(cli::run({"glow", "circadian", "on", "aa0000000001"}, config, port), 0);
        QCOMPARE(home.color->sent.size(), 1);
        QVERIFY(home.color->sent[0].contains("dimming"));
        // A step in the same minute finds the light already there: nothing to send.
        QCOMPARE(cli::run({"glow", "circadian"}, config, port), 0);
        QCOMPARE(home.color->sent.size(), 1);
        QVERIFY(home.white->sent.isEmpty());
        QVERIFY(home.color->pilot.value("state").toBool());
        QCOMPARE(cli::run({"glow", "circadian", "sideways"}, config, port), 1);
        QCOMPARE(cli::run({"glow", "circadian", "off"}, config, port), 0);
        QCOMPARE(cli::run({"glow", "circadian"}, config, port), 0);
        QCOMPARE(home.color->sent.size(), 1);
    }

    void schedulesTheBackgroundJobInOrder() {
#ifndef Q_OS_LINUX
        QSKIP("The systemd timer is Linux only");
#else
        // A systemctl that notes each call and whether the unit file is there.
        QTemporaryDir dir;
        const QString log = dir.filePath("calls");
        const QString unit = dir.filePath("config/systemd/user/glow-circadian.timer");
        QVERIFY(write(dir.filePath("systemctl"), "#!/bin/sh\nif [ -e '" + unit.toUtf8() + "' ]; then f=yes; else f=no; fi\n"
                                                  "echo \"$* $f\" >> '" + log.toUtf8() + "'\n"));
        QFile::setPermissions(dir.filePath("systemctl"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QByteArray config = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", dir.filePath("config").toUtf8());

        Scheduler scheduler(dir.filePath("systemctl"));
        QSignalSpy finished(&scheduler, &Scheduler::finished);
        scheduler.apply(true);
        // Off at once after on: the files stay until systemd has let go of them.
        scheduler.apply(false);
        QTRY_COMPARE(finished.size(), 1);
        QFile calls(log);
        QVERIFY(calls.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(calls.readAll()).trimmed().split('\n'),
                 QStringList({"--user daemon-reload yes", "--user enable --now glow-circadian.timer yes",
                              "--user disable --now glow-circadian.timer yes", "--user daemon-reload no"}));
        QVERIFY(!QFile::exists(unit));
        QVERIFY(Scheduler::serviceUnit("/opt/my \"glow\"/glow").contains("ExecStart=\"/opt/my \\\"glow\\\"/glow\" circadian"));

        if (config.isEmpty())
            qunsetenv("XDG_CONFIG_HOME");
        else
            qputenv("XDG_CONFIG_HOME", config);
#endif
    }

    void trayMenuDrivesTheLights() {
        Home home;
        QVERIFY(home.start());
        int opened = 0;
        Tray tray(home.backend.get(), [&] { ++opened; });
        QCOMPARE(tray.toolTip(), QString("2 of 2 lights on"));

        auto action = [&](const QString &text) -> QAction * {
            for (QAction *a : tray.menu()->actions())
                if (a->text() == text)
                    return a;
            return nullptr;
        };
        QVERIFY(action("All lights") && action("All lights")->isChecked());
        QAction *white = action("White light 0002");
        QVERIFY(white && white->isChecked());
        white->trigger();
        QTRY_VERIFY(!home.white->pilot.value("state").toBool());
        QCOMPARE(tray.toolTip(), QString("1 of 2 lights on"));

        tray.rebuild();
        QAction *rhythm = action("Circadian rhythm");
        QVERIFY(rhythm && !rhythm->isChecked());
        rhythm->trigger();
        QVERIFY(home.backend->lights()->allCircadian());
        tray.rebuild();
        QVERIFY(action("Circadian rhythm")->isChecked());

        action("Open Glow")->trigger();
        QCOMPARE(opened, 1);
        QVERIFY(action("Quit Glow"));
    }

    void reachesTheRunningGlow() {
        const QString name = "glow-test-" + QString::number(QCoreApplication::applicationPid());
        // Sending blocks while it waits for the answer, so it runs on a thread
        // of its own while this one answers.
        auto onThread = [](const std::function<void()> &work) {
            std::unique_ptr<QThread> thread(QThread::create(work));
            thread->start();
            QDeadlineTimer deadline(5000);
            while (!thread->isFinished() && !deadline.hasExpired())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            thread->wait();
        };
        auto sendFromThread = [&](const QByteArray &message) {
            bool sent = false;
            onThread([&] { sent = Instance(name).send(message); });
            return sent;
        };
        auto commandFromThread = [&](const QString &command) {
            int code = -1;
            onThread([&] { code = cli::run({"glow", command}, {}, 0, name); });
            return code;
        };

        QCOMPARE(commandFromThread("running"), 1);
        QCOMPARE(commandFromThread("quit"), 1);

        Instance first(name);
        QVERIFY(first.listen());
        QSignalSpy shown(&first, &Instance::showRequested);
        QSignalSpy quit(&first, &Instance::quitRequested);
        // A second Glow finds the first, and shows it rather than opening.
        Instance second(name);
        bool listened = true;
        onThread([&] { listened = second.listen(); });
        QVERIFY(!listened);
        QVERIFY(sendFromThread("show"));
        QTRY_COMPARE(shown.size(), 1);

        QCOMPARE(commandFromThread("running"), 0);
        QCOMPARE(quit.size(), 0);
        QCOMPARE(commandFromThread("quit"), 0);
        QTRY_COMPARE(quit.size(), 1);
    }

    void marksLightsThatStopAnswering() {
        Home home;
        QVERIFY(home.start());
        home.white->silent = true;
        home.color->pilot["state"] = false;
        home.backend->refresh();
        QTRY_VERIFY(!home.light("aa0000000001").on);
        QTRY_VERIFY_WITH_TIMEOUT(!home.light("aa0000000002").reachable, 4000);
        QVERIFY(home.light("aa0000000001").reachable);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
#ifdef Q_OS_WIN
        QSKIP("Hyprland, and the shell script standing in for hyprctl, are Linux only");
#endif
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
#ifdef Q_OS_WIN
        QSKIP("Hyprland, and the shell script standing in for hyprctl, are Linux only");
#endif
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Home home;
        QVERIFY(home.start());
        Backend &backend = *home.backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *title = item(window->contentItem(), "lightTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("All lights"));

        // Down picks the first light; its name comes from its MAC until named.
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(window->property("selected").toInt(), 0);
        QCOMPARE(title->property("text").toString(), QString("Color light 0001"));
        QCOMPARE(item(window->contentItem(), "brightnessValue")->property("text").toString(), QString("80%"));

        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(home.light("aa0000000001").brightness, 90);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!home.light("aa0000000001").on);
        QVERIFY(!item(window->contentItem(), "power")->property("checked").toBool());
        QTRY_VERIFY(!home.color->sent.isEmpty() && !home.color->sent.last().value("state").toBool());

        // C shows the color controls; the white bulb has none, so C does nothing there.
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(window->property("shownTab").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(window->property("shownTab").toInt(), 0);
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(window->property("shownTab").toInt(), 0);

        // E names the light.
        auto *rename = window->findChild<QObject *>("renameDialog");
        QTest::keyClick(window, Qt::Key_E);
        QTRY_VERIFY(rename->property("opened").toBool());
        for (const char c : QByteArray("Desk"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!rename->property("visible").toBool());
        QCOMPARE(home.light("aa0000000002").name, QString("Desk"));
        QCOMPARE(title->property("text").toString(), QString("Desk"));

        // A goes back to all of them.
        QTest::keyClick(window, Qt::Key_A);
        QCOMPARE(window->property("selected").toInt(), -1);

        // R starts the rhythm; My hours shows the times, and + moves the
        // day's start on by a quarter of an hour.
        QTest::keyClick(window, Qt::Key_R);
        QTRY_VERIFY(backend.lights()->allCircadian());
        const auto clickOn = [&](const QString &name) {
            QQuickItem *target = item(window->contentItem(), name);
            QVERIFY2(target && target->isVisible(), qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, {},
                              target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };
        QVERIFY(!item(window->contentItem(), "dayStart")->isVisible());
        clickOn("timingHours");
        QVERIFY(backend.ownHours());
        QTRY_VERIFY(item(window->contentItem(), "dayStart")->isVisible());
        QCOMPARE(item(window->contentItem(), "dayStartTime")->property("text").toString(), backend.timeText(7 * 60));
        clickOn("dayStartLater");
        QCOMPARE(backend.dayStart(), 7 * 60 + 15);
        QCOMPARE(item(window->contentItem(), "dayStartTime")->property("text").toString(), backend.timeText(7 * 60 + 15));
        QVERIFY(!item(window->contentItem(), "weekendDayStart")->isVisible());
        backend.setWeekendHours(true);
        QTRY_VERIFY(item(window->contentItem(), "weekendDayStart")->isVisible());
        clickOn("timingSun");
        QVERIFY(!backend.ownHours());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(GlowTests)
#include "glow_tests.moc"
