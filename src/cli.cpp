#include "cli.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>

#include "backend.h"

namespace cli {

namespace {

const QStringList Commands{"status", "on", "off", "toggle", "help", "--help", "-h", "--version"};

// How long to wait for lights that answered last time before sweeping the
// whole network for them.
constexpr int KnownTimeoutMs = 1200;
constexpr int SettleTimeoutMs = 2500;

void usage(QTextStream &out) {
    out << "Usage: glow [command] [light] [--json]\n\n"
           "With no command, opens the window.\n\n"
           "Commands:\n"
           "  status         Show each light and whether it is on\n"
           "  on [light]     Turn a light, or all of them, on\n"
           "  off [light]    Turn a light, or all of them, off\n"
           "  toggle [light] Turn off if any is on, otherwise on\n\n"
           "A light is its name or its MAC address. --json prints the lights as JSON.\n";
}

QString kind(const Light &light) {
    return light.hasColor() ? "color" : light.hasTemperature() ? "white" : light.module.isEmpty() ? "unknown" : "dimmable";
}

QJsonObject status(LightModel *lights) {
    QJsonArray list;
    for (const Light &light : lights->lights())
        list << QJsonObject{
            {"mac", light.mac},
            {"name", light.name},
            {"ip", light.ip},
            {"kind", kind(light)},
            {"on", light.on},
            {"brightness", light.brightness},
            {"reachable", light.reachable},
        };
    return QJsonObject{{"anyOn", lights->anyOn()}, {"lights", list}};
}

// Waits until `done` holds, a signal at a time, or the time runs out.
template <typename Done> bool waitFor(Backend &backend, int timeoutMs, Done done) {
    if (done())
        return true;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    auto check = [&] {
        if (done())
            loop.quit();
    };
    QObject::connect(backend.lights(), &QAbstractItemModel::dataChanged, &loop, check);
    QObject::connect(backend.lights(), &QAbstractItemModel::rowsInserted, &loop, check);
    QObject::connect(&backend, &Backend::scanningChanged, &loop, check);
    QObject::connect(&backend, &Backend::allSettled, &loop, check);
    timeout.start(timeoutMs);
    loop.exec();
    return done();
}

} // namespace

bool isCommand(const QStringList &arguments) {
    return arguments.size() > 1 && Commands.contains(arguments.at(1));
}

int run(const QStringList &arguments, const QString &configDirectory, quint16 port) {
    QTextStream out(stdout), err(stderr);
    QStringList args = arguments.mid(1);
    const bool json = args.removeAll("--json") > 0;
    const QString command = args.value(0);
    const QString target = args.mid(1).join(' ');

    if (command == "help" || command == "--help" || command == "-h") {
        usage(out);
        return 0;
    }
    if (command == "--version") {
        out << "glow " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }
    if (command == "status" && !target.isEmpty()) {
        err << "glow: status takes no light\n";
        return 1;
    }

    Backend backend(configDirectory, port);
    if (!backend.problem().isEmpty()) {
        err << "glow: couldn't open a network socket\n";
        return 1;
    }

    // The lights found last time answer at once; the full sweep, which takes
    // a few seconds, is only for when none of them do.
    auto known = [&] {
        const auto &lights = backend.lights()->lights();
        return std::all_of(lights.begin(), lights.end(), [](const Light &l) { return !l.module.isEmpty(); });
    };
    const int saved = backend.probeKnown();
    if (saved > 0)
        waitFor(backend, KnownTimeoutMs, [&] { return backend.lights()->count() >= saved && known(); });
    if (backend.lights()->count() == 0) {
        backend.scan();
        if (!backend.problem().isEmpty()) {
            err << "glow: not connected to a network\n";
            return 1;
        }
        waitFor(backend, 10000, [&] { return !backend.scanning() && known(); });
    }
    if (backend.lights()->count() == 0) {
        err << "glow: no lights found\n";
        return 1;
    }

    if (command != "status") {
        int row = -1;
        if (!target.isEmpty()) {
            const auto &lights = backend.lights()->lights();
            for (int i = 0; i < lights.size() && row < 0; ++i)
                if (lights[i].mac.compare(target, Qt::CaseInsensitive) == 0
                    || lights[i].name.compare(target, Qt::CaseInsensitive) == 0)
                    row = i;
            if (row < 0) {
                err << "glow: no light called " << target << "\n";
                return 1;
            }
        }
        if (command == "toggle")
            backend.togglePower(row);
        else
            backend.setPower(row, command == "on");
        backend.flushNow();
        waitFor(backend, SettleTimeoutMs, [&] { return backend.settled(); });
        const auto &lights = backend.lights()->lights();
        const bool lost = row >= 0 ? !lights[row].reachable
                                   : std::any_of(lights.begin(), lights.end(), [](const Light &l) { return !l.reachable; });
        if (lost) {
            err << "glow: a light didn't confirm the change\n";
            if (json)
                out << QJsonDocument(status(backend.lights())).toJson(QJsonDocument::Compact) << "\n";
            return 1;
        }
    }

    if (json) {
        out << QJsonDocument(status(backend.lights())).toJson(QJsonDocument::Compact) << "\n";
    } else {
        for (const Light &light : backend.lights()->lights()) {
            const QString name = light.name.isEmpty() ? light.mac : light.name;
            out << name.leftJustified(24) << " " << light.ip.leftJustified(16) << " "
                << (!light.reachable ? QString("not responding") : light.on ? QString("on %1%").arg(light.brightness) : QString("off"))
                << "\n";
        }
    }
    return 0;
}

} // namespace cli
