#include "backend.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSaveFile>
#include <QStandardPaths>

#include "wiz.h"

namespace {

// Scans ask this many addresses at a time, so a /24 is swept in well under a
// second without overrunning the socket's send buffer.
constexpr int SweepBatch = 32;
constexpr int SweepIntervalMs = 15;
// How long after the last request a scan keeps listening for answers.
constexpr int ScanListenMs = 2500;
constexpr int RefreshTimeoutMs = 2000;
constexpr int FlushDelayMs = 60;

} // namespace

Backend::Backend(const QString &configDirectory, quint16 port, QObject *parent)
    : QObject(parent), m_port(port ? port : wiz::Port) {
    const QString folder = configDirectory.isEmpty()
                               ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/glow"
                               : configDirectory;
    m_configFile = folder + "/lights.json";

    // Answers come back to whatever port we send from. Replies to a broadcast
    // are often dropped by a firewall (ufw on Omarchy), as they don't come from
    // the address that was asked; replies to a direct request get through, so
    // a scan asks every address on the network directly as well.
    //
    // The sweep has a socket of its own: most addresses it asks have nothing
    // behind them, and Linux reports each failed delivery as an error on the
    // socket's next send, which would swallow requests to the real lights.
    if (!m_socket.bind(QHostAddress::AnyIPv4, 0) || !m_sweepSocket.bind(QHostAddress::AnyIPv4, 0))
        m_problem = "socket";
    connect(&m_socket, &QUdpSocket::readyRead, this, [this] { read(&m_socket); });
    connect(&m_sweepSocket, &QUdpSocket::readyRead, this, [this] { read(&m_sweepSocket); });

    m_sweepTimer.setInterval(SweepIntervalMs);
    connect(&m_sweepTimer, &QTimer::timeout, this, &Backend::sendNextBatch);
    m_scanEnd.setSingleShot(true);
    connect(&m_scanEnd, &QTimer::timeout, this, [this] { setScanning(false); });

    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(FlushDelayMs);
    connect(&m_flushTimer, &QTimer::timeout, this, &Backend::flush);

    // UDP can lose a datagram; a change the light hasn't confirmed goes once
    // more, then is given up on.
    m_resendTimer.setSingleShot(true);
    m_resendTimer.setInterval(400);
    connect(&m_resendTimer, &QTimer::timeout, this, [this] {
        for (auto it = m_unconfirmed.begin(); it != m_unconfirmed.end(); ++it)
            send(it.key(), it.value());
        QTimer::singleShot(600, this, [this] {
            if (!m_unconfirmed.isEmpty()) {
                for (auto it = m_unconfirmed.begin(); it != m_unconfirmed.end(); ++it)
                    m_lights.update(m_lights.indexOfIp(it.key()), [](Light &l) { l.reachable = false; });
                m_unconfirmed.clear();
                emit allSettled();
            }
        });
    });

    m_refreshEnd.setSingleShot(true);
    connect(&m_refreshEnd, &QTimer::timeout, this, [this] {
        for (const QString &mac : std::as_const(m_awaiting))
            m_lights.update(m_lights.indexOfMac(mac), [](Light &l) { l.reachable = false; });
        m_awaiting.clear();
    });

    // While the window is open it moves the lights itself, a minute at a
    // time; the background job does it every five minutes otherwise.
    m_location = circadian::systemLocation();
    m_circadianTimer.setInterval(60 * 1000);
    // Each step asks the lights how they are first, so a change made from a
    // phone meanwhile is seen and respected.
    connect(&m_circadianTimer, &QTimer::timeout, this, [this] {
        refresh();
        QTimer::singleShot(RefreshTimeoutMs, this, [this] {
            applyCircadian();
            emit circadianChanged();
        });
    });

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::save);

    loadSaved();
    if (!m_circadian.isEmpty())
        m_circadianTimer.start();
}

QVariantList Backend::whiteScenes() const {
    QVariantList scenes;
    for (int scene = 1; scene <= 32; ++scene)
        if (wiz::isWhiteScene(scene))
            scenes << scene;
    return scenes;
}

int Backend::probeKnown() {
    const QByteArray ask = wiz::request("getPilot");
    for (const QString &ip : std::as_const(m_savedIps))
        send(ip, ask);
    return int(m_savedIps.size());
}

void Backend::scan() {
    if (m_problem == "socket")
        return;
    QList<QHostAddress> targets = sweepTargets();
    if (targets.isEmpty()) {
        setProblem("network");
        return;
    }
    setProblem({});
    // The addresses lights had last time go first, so they show at once.
    QList<QHostAddress> first;
    for (const QString &ip : std::as_const(m_savedIps))
        first << QHostAddress(ip);
    for (const Light &light : m_lights.lights())
        first << QHostAddress(light.ip);
    m_pendingSweep = first + targets;
    setScanning(true);
    m_scanEnd.stop();
    sendNextBatch();
    m_sweepTimer.start();
}

QList<QHostAddress> Backend::sweepTargets() const {
    if (!m_scanTargets.isEmpty())
        return m_scanTargets;
    QList<QHostAddress> targets;
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        const auto flags = interface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack) || interface.type() == QNetworkInterface::Virtual)
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            const QHostAddress own = entry.ip();
            const int prefix = entry.prefixLength();
            // Larger networks than a /22 would take too long to sweep; the
            // broadcast still reaches them where the firewall allows.
            if (own.protocol() != QAbstractSocket::IPv4Protocol || prefix < 22 || prefix > 30)
                continue;
            if (!entry.broadcast().isNull())
                targets << entry.broadcast();
            const quint32 mask = prefix == 0 ? 0 : ~quint32(0) << (32 - prefix);
            const quint32 network = own.toIPv4Address() & mask;
            const quint32 last = network | ~mask;
            for (quint32 address = network + 1; address < last; ++address)
                if (address != own.toIPv4Address())
                    targets << QHostAddress(address);
        }
    }
    return targets;
}

void Backend::sendNextBatch() {
    const QByteArray ask = wiz::request("getPilot");
    for (int i = 0; i < SweepBatch && !m_pendingSweep.isEmpty(); ++i) {
        const QHostAddress target = m_pendingSweep.takeFirst();
        m_sweepSocket.writeDatagram(ask, target, m_port);
    }
    if (m_pendingSweep.isEmpty()) {
        m_sweepTimer.stop();
        m_scanEnd.start(ScanListenMs);
    }
}

void Backend::refresh() {
    if (m_problem == "socket")
        return;
    const QByteArray ask = wiz::request("getPilot");
    for (const Light &light : m_lights.lights()) {
        m_awaiting.insert(light.mac);
        send(light.ip, ask);
    }
    m_refreshEnd.start(RefreshTimeoutMs);
}

void Backend::read(QUdpSocket *socket) {
    while (socket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = socket->receiveDatagram();
        const QJsonDocument document = QJsonDocument::fromJson(datagram.data());
        if (document.isObject())
            handle(datagram.senderAddress(), document.object());
    }
}

void Backend::handle(const QHostAddress &from, const QJsonObject &message) {
    const QString method = message.value("method").toString();
    const QJsonObject result = message.value("result").toObject();
    // An IPv4 address can arrive mapped into IPv6 (::ffff:192.168.1.5).
    bool ok = false;
    const QString ip = QHostAddress(from.toIPv4Address(&ok)).toString();
    if (!ok)
        return;

    if (method == "getPilot") {
        const wiz::Pilot pilot = wiz::parsePilot(result);
        if (!pilot.valid || pilot.mac.isEmpty())
            return;
        m_awaiting.remove(pilot.mac);
        int row = m_lights.indexOfMac(pilot.mac);
        const bool isNew = row < 0;
        if (isNew) {
            Light light;
            light.mac = pilot.mac;
            light.ip = ip;
            light.name = m_savedNames.value(pilot.mac);
            light.circadian = m_circadian.contains(pilot.mac);
            row = m_lights.add(light);
        }
        // Changes the user has queued but not yet sent are what the bulb is
        // about to show, so they win over what it reports now.
        if (!m_outgoing.contains(ip)) m_lights.update(row, [&](Light &l) {
            l.ip = ip;
            l.on = pilot.on;
            l.brightness = pilot.brightness;
            l.color = pilot.color;
            if (pilot.temperature > 0)
                l.temperature = pilot.temperature;
            l.scene = pilot.scene;
            l.reachable = true;
        });
        // Until the light says what it is, every answer asks again.
        if (m_lights.lights().at(row).module.isEmpty())
            send(ip, wiz::request("getSystemConfig"));
        emit lightAnswered();
        if (isNew) {
            if (m_savedIps.value(pilot.mac) != ip) {
                m_savedIps[pilot.mac] = ip;
                save();
            }
        }
    } else if (method == "setPilot") {
        if (m_unconfirmed.remove(ip) && m_unconfirmed.isEmpty()) {
            m_resendTimer.stop();
            emit allSettled();
        }
    } else if (method == "getSystemConfig") {
        const int row = m_lights.indexOfMac(result.value("mac").toString());
        const QString module = result.value("moduleName").toString();
        const bool first = row >= 0 && m_lights.lights().at(row).module.isEmpty();
        m_lights.update(row, [&](Light &l) { l.module = module; });
        // A light that follows the rhythm catches up as soon as it is found
        // (once its kind is known, for the range of whites it has), rather
        // than at the next step.
        if (first && !module.isEmpty()) {
            if (stepCircadian(row))
                circadianSetChanged();
            else if (std::exchange(m_circadianDirty, false))
                save();
        }
    }
}

void Backend::send(const QString &ip, const QByteArray &datagram) {
    m_socket.writeDatagram(datagram, QHostAddress(ip), m_port);
}

QList<int> Backend::rows(int row) const {
    QList<int> all;
    if (row >= 0) {
        if (row < m_lights.count())
            all << row;
        return all;
    }
    for (int i = 0; i < m_lights.count(); ++i)
        all << i;
    return all;
}

void Backend::queue(int row, const QJsonObject &params) {
    QJsonObject &pending = m_outgoing[m_lights.lights().at(row).ip];
    // A color, a white and a scene replace one another.
    if (params.contains("r") || params.contains("temp") || params.contains("sceneId"))
        for (const char *key : {"r", "g", "b", "temp", "sceneId"})
            pending.remove(key);
    for (auto it = params.begin(); it != params.end(); ++it)
        pending.insert(it.key(), it.value());
    if (!m_flushTimer.isActive())
        m_flushTimer.start();
}

void Backend::flush() {
    for (auto it = m_outgoing.begin(); it != m_outgoing.end(); ++it) {
        const QByteArray datagram = wiz::request("setPilot", it.value());
        send(it.key(), datagram);
        m_unconfirmed[it.key()] = datagram;
    }
    m_outgoing.clear();
    if (!m_unconfirmed.isEmpty())
        m_resendTimer.start();
}

void Backend::setPower(int row, bool on) {
    for (int r : rows(row)) {
        m_lights.update(r, [&](Light &l) { l.on = on; });
        queue(r, {{"state", on}});
        // A light that follows the rhythm comes on at the step it is at now.
        if (on && m_lights.lights().at(r).circadian)
            applyCircadianTo(r);
    }
    if (std::exchange(m_circadianDirty, false))
        save();
}

void Backend::togglePower(int row) {
    setPower(row, row < 0 ? !m_lights.anyOn() : row < m_lights.count() && !m_lights.lights().at(row).on);
}

void Backend::setBrightness(int row, int brightness) {
    brightness = qBound(10, brightness, 100);
    for (int r : rows(row)) {
        stopCircadian(r);
        // Dimming a light that is off turns it on, as the WiZ app does.
        m_lights.update(r, [&](Light &l) {
            l.brightness = brightness;
            l.on = true;
        });
        queue(r, {{"state", true}, {"dimming", brightness}});
    }
}

void Backend::stepBrightness(int row, int step) {
    const int now = row < 0 ? m_lights.brightness() : row < m_lights.count() ? m_lights.lights().at(row).brightness : 100;
    setBrightness(row, now + step);
}

void Backend::setTemperature(int row, int kelvin) {
    for (int r : rows(row)) {
        const Light &light = m_lights.lights().at(r);
        if (!light.hasTemperature() && !light.module.isEmpty())
            continue;
        stopCircadian(r);
        // White-only bulbs start at 2700 K, color bulbs at 2200 K.
        const int k = qBound(light.hasColor() ? 2200 : 2700, kelvin, 6500);
        m_lights.update(r, [&](Light &l) {
            l.temperature = k;
            l.color = QColor();
            l.scene = 0;
            l.on = true;
        });
        queue(r, {{"state", true}, {"temp", k}});
    }
}

void Backend::setColor(int row, const QColor &color) {
    const QColor rgb = color.toRgb();
    for (int r : rows(row)) {
        if (!m_lights.lights().at(r).hasColor())
            continue;
        stopCircadian(r);
        m_lights.update(r, [&](Light &l) {
            l.color = rgb;
            l.scene = 0;
            l.on = true;
        });
        queue(r, {{"state", true}, {"r", rgb.red()}, {"g", rgb.green()}, {"b", rgb.blue()}});
    }
}

void Backend::setScene(int row, int scene) {
    for (int r : rows(row)) {
        const Light &light = m_lights.lights().at(r);
        if (!light.hasColor() && !wiz::isWhiteScene(scene))
            continue;
        stopCircadian(r);
        m_lights.update(r, [&](Light &l) {
            l.scene = scene;
            l.color = QColor();
            l.on = true;
        });
        queue(r, {{"state", true}, {"sceneId", scene}});
    }
}

circadian::Sun Backend::sunToday() const {
    const QDateTime now = m_now();
    return circadian::sunOn(now.date(), m_location, now.timeZone());
}

circadian::Step Backend::currentStep() const {
    return circadian::stepOn(m_now(), m_schedule, sunToday(), m_range);
}

QString Backend::sunrise() const {
    return QLocale().toString(sunToday().sunrise, QLocale::ShortFormat);
}

QString Backend::sunset() const {
    return QLocale().toString(sunToday().sunset, QLocale::ShortFormat);
}

QVariantList Backend::circadianDay() const {
    QVariantList colors;
    const circadian::Sun sun = sunToday();
    const QDateTime now = m_now();
    for (int half = 0; half < 48; ++half) {
        const QDateTime when(now.date(), QTime(half / 2, half % 2 * 30).addSecs(15 * 60), now.timeZone());
        const circadian::Step step = circadian::stepOn(when, m_schedule, sun, m_range);
        // Dimmer steps show darker, so the strip reads as the day's light.
        QColor color = wiz::kelvinToColor(step.kelvin);
        color.setHsvF(color.hsvHueF(), color.hsvSaturationF(), 0.35 + 0.65 * step.brightness / 100.0);
        colors << color;
    }
    return colors;
}

double Backend::dayProgress() const {
    return m_now().time().msecsSinceStartOfDay() / 86400000.0;
}

void Backend::setNightKelvin(int kelvin) {
    kelvin = qBound(2200, kelvin, 6500);
    if (kelvin == m_range.night)
        return;
    m_range.night = kelvin;
    rhythmChanged();
}

void Backend::setDayKelvin(int kelvin) {
    kelvin = qBound(2200, kelvin, 6500);
    if (kelvin == m_range.day)
        return;
    m_range.day = kelvin;
    rhythmChanged();
}

void Backend::rhythmChanged() {
    // The lights that follow take the new step now; the light's own last
    // step moves with it, so this isn't mistaken for a change made elsewhere.
    applyCircadian();
    m_saveTimer.start();
    emit circadianChanged();
}

void Backend::setOwnHours(bool own) {
    if (own == m_schedule.ownHours)
        return;
    m_schedule.ownHours = own;
    rhythmChanged();
}

void Backend::setWeekendHours(bool own) {
    if (own == m_schedule.weekendHours)
        return;
    m_schedule.weekendHours = own;
    rhythmChanged();
}

bool Backend::validHours(int dayStart, int nightStart) const {
    const int length = ((nightStart - dayStart) % 1440 + 1440) % 1440;
    return length >= circadian::ShortestDay && length <= circadian::LongestDay;
}

bool Backend::setHours(bool weekend, int dayStart, int nightStart) {
    if (!validHours(dayStart, nightStart))
        return false;
    const auto timeOf = [](int minutes) {
        minutes = (minutes % 1440 + 1440) % 1440;
        return QTime(minutes / 60, minutes % 60);
    };
    circadian::Hours &hours = weekend ? m_schedule.weekend : m_schedule.week;
    const circadian::Hours next{timeOf(dayStart), timeOf(nightStart)};
    if (next.dayStart == hours.dayStart && next.nightStart == hours.nightStart)
        return true;
    hours = next;
    rhythmChanged();
    return true;
}

QString Backend::timeText(int minutes, const QString &) const {
    minutes = (minutes % 1440 + 1440) % 1440;
    return QLocale().toString(QTime(minutes / 60, minutes % 60), QLocale::ShortFormat);
}

void Backend::setCircadian(int row, bool on) {
    for (int r : rows(row)) {
        const QString mac = m_lights.lights().at(r).mac;
        if (on) {
            m_circadian.insert(mac, {});
            m_lights.update(r, [](Light &l) { l.circadian = true; });
            if (m_lights.lights().at(r).on && m_lights.lights().at(r).reachable)
                applyCircadianTo(r);
        } else {
            m_circadian.remove(mac);
            m_lights.update(r, [](Light &l) { l.circadian = false; });
        }
    }
    circadianSetChanged();
}

void Backend::applyCircadianTo(int row) {
    const Light &light = m_lights.lights().at(row);
    const circadian::Step step = currentStep();
    const int kelvin = qBound(light.hasColor() ? 2200 : 2700, step.kelvin, 6500);
    // Already there: nothing to send, which is most minutes of the night.
    const CircadianState sent = m_circadian.value(light.mac);
    if (sent.brightness == step.brightness && sent.kelvin == (light.hasTemperature() ? kelvin : 1)
        && light.brightness == step.brightness
        && (!light.hasTemperature() || (light.mode() == "white" && light.temperature == kelvin)))
        return;
    QJsonObject params{{"dimming", step.brightness}};
    if (light.hasTemperature())
        params["temp"] = kelvin;
    m_lights.update(row, [&](Light &l) {
        l.brightness = step.brightness;
        if (l.hasTemperature()) {
            l.temperature = kelvin;
            l.color = QColor();
            l.scene = 0;
        }
    });
    const CircadianState now{light.hasTemperature() ? kelvin : 1, step.brightness};
    const CircadianState before = m_circadian.value(light.mac);
    m_circadian[light.mac] = now;
    queue(row, params);
    // What was sent last is saved, so the next step, perhaps from the
    // background job, can tell whether anyone has changed the light since.
    if (before.kelvin != now.kelvin || before.brightness != now.brightness)
        m_circadianDirty = true;
}

void Backend::applyCircadian() {
    bool stopped = false;
    for (int r = 0; r < m_lights.count(); ++r)
        stopped |= stepCircadian(r);
    if (stopped)
        circadianSetChanged();
    else if (std::exchange(m_circadianDirty, false))
        save();
}

bool Backend::stepCircadian(int row) {
    const Light &light = m_lights.lights().at(row);
    if (!light.circadian || !light.on || !light.reachable || m_outgoing.contains(light.ip))
        return false;
    // What the light shows should be what was last sent; if it isn't,
    // someone changed it, and the rhythm gives way, as the WiZ app's does.
    const CircadianState last = m_circadian.value(light.mac);
    const bool changedElsewhere =
        last.kelvin > 0
        && (qAbs(light.brightness - last.brightness) > 3
            || (light.hasTemperature() && (light.mode() != "white" || qAbs(light.temperature - last.kelvin) > 100)));
    if (changedElsewhere) {
        m_circadian.remove(light.mac);
        m_lights.update(row, [](Light &l) { l.circadian = false; });
        return true;
    }
    applyCircadianTo(row);
    return false;
}

void Backend::stopCircadian(int row) {
    if (row < 0 || row >= m_lights.count() || !m_lights.lights().at(row).circadian)
        return;
    m_circadian.remove(m_lights.lights().at(row).mac);
    m_lights.update(row, [](Light &l) { l.circadian = false; });
    // Saved once the change that stopped it is queued, not once per light.
    QTimer::singleShot(0, this, &Backend::circadianSetChanged);
}

void Backend::circadianSetChanged() {
    m_circadianDirty = false;
    save();
    if (m_circadian.isEmpty())
        m_circadianTimer.stop();
    else if (!m_circadianTimer.isActive())
        m_circadianTimer.start();
    if (m_scheduler)
        m_scheduler(!m_circadian.isEmpty());
    emit circadianChanged();
}

void Backend::rename(int row, const QString &name) {
    if (row < 0 || row >= m_lights.count())
        return;
    const QString trimmed = name.trimmed();
    m_lights.update(row, [&](Light &l) { l.name = trimmed; });
    const QString mac = m_lights.lights().at(row).mac;
    if (trimmed.isEmpty())
        m_savedNames.remove(mac);
    else
        m_savedNames[mac] = trimmed;
    save();
}

void Backend::setScanning(bool scanning) {
    if (m_scanning == scanning)
        return;
    m_scanning = scanning;
    emit scanningChanged();
}

void Backend::setProblem(const QString &problem) {
    if (m_problem == problem)
        return;
    m_problem = problem;
    emit problemChanged();
}

void Backend::loadSaved() {
    QFile file(m_configFile);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject rhythm = saved.value("rhythm").toObject();
    m_range.night = qBound(2200, rhythm.value("night").toInt(m_range.night), 6500);
    m_range.day = qBound(2200, rhythm.value("day").toInt(m_range.day), 6500);
    // Hours that don't make a day Glow allows keep their defaults.
    const auto hoursFrom = [&](const QString &day, const QString &night, circadian::Hours &hours) {
        const QTime d = QTime::fromString(rhythm.value(day).toString(), "HH:mm");
        const QTime n = QTime::fromString(rhythm.value(night).toString(), "HH:mm");
        if (d.isValid() && n.isValid() && validHours(minutes(d), minutes(n)))
            hours = {d, n};
    };
    m_schedule.ownHours = rhythm.value("ownHours").toBool();
    m_schedule.weekendHours = rhythm.value("weekendHours").toBool();
    hoursFrom("dayStart", "nightStart", m_schedule.week);
    hoursFrom("weekendDayStart", "weekendNightStart", m_schedule.weekend);
    const QJsonObject lights = saved.value("lights").toObject();
    for (auto it = lights.begin(); it != lights.end(); ++it) {
        const QJsonObject light = it.value().toObject();
        if (const QString name = light.value("name").toString(); !name.isEmpty())
            m_savedNames[it.key()] = name;
        if (const QString ip = light.value("ip").toString(); !ip.isEmpty())
            m_savedIps[it.key()] = ip;
        if (const QJsonValue rhythm = light.value("circadian"); rhythm.isObject())
            m_circadian[it.key()] = {rhythm["kelvin"].toInt(), rhythm["brightness"].toInt()};
    }
}

void Backend::save() const {
    QJsonObject lights;
    for (auto it = m_savedIps.begin(); it != m_savedIps.end(); ++it)
        lights[it.key()] = QJsonObject{{"ip", it.value()}};
    for (auto it = m_savedNames.begin(); it != m_savedNames.end(); ++it) {
        QJsonObject light = lights.value(it.key()).toObject();
        light["name"] = it.value();
        lights[it.key()] = light;
    }
    for (auto it = m_circadian.begin(); it != m_circadian.end(); ++it) {
        QJsonObject light = lights.value(it.key()).toObject();
        light["circadian"] = QJsonObject{{"kelvin", it.value().kelvin}, {"brightness", it.value().brightness}};
        lights[it.key()] = light;
    }
    QDir().mkpath(QFileInfo(m_configFile).absolutePath());
    QSaveFile file(m_configFile);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    const QJsonObject rhythm{
        {"night", m_range.night},
        {"day", m_range.day},
        {"ownHours", m_schedule.ownHours},
        {"dayStart", m_schedule.week.dayStart.toString("HH:mm")},
        {"nightStart", m_schedule.week.nightStart.toString("HH:mm")},
        {"weekendHours", m_schedule.weekendHours},
        {"weekendDayStart", m_schedule.weekend.dayStart.toString("HH:mm")},
        {"weekendNightStart", m_schedule.weekend.nightStart.toString("HH:mm")},
    };
    file.write(QJsonDocument(QJsonObject{{"lights", lights}, {"rhythm", rhythm}}).toJson());
    file.commit();
}
