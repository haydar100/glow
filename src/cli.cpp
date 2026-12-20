#include "cli.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>

#include "backend.h"
#include "instance.h"
#include "scheduler.h"

namespace cli {

namespace {

const QStringList Commands{"status", "on", "off", "toggle", "circadian", "quit", "running", "help", "--help", "-h", "--version"};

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
           "  toggle [light] Turn off if any is on, otherwise on\n"
           "  circadian on|off [light]\n"
           "                 Start or stop the circadian rhythm for a light, or all\n"
           "  circadian      Move the lights that follow the rhythm to its step now\n"
           "                 (what the background job runs every five minutes)\n"
           "  running        Exit 0 if the Glow window is running, 1 if not\n"
           "  quit           Close the running Glow window\n\n"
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
            {"circadian", light.circadian},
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

int run(const QStringList &arguments, const QString &configDirectory, quint16 port, const QString &instanceName) {
    QTextStream out(stdout), err(stderr);
    QStringList args = arguments.mid(1);
    const bool json = args.removeAll("--json") > 0;
    const QString command = args.value(0);
    const QString target = args.mid(1).join(' ');

    if (command == "help" || command == "--help" || command == "-h") {
        usage(out);
        return 0;
    }
    // These talk to the running window and need nothing from the network.
    if (command == "running" || command == "quit") {
        Instance instance(instanceName);
        if (!instance.send(command == "quit" ? "quit" : "ping")) {
            if (command == "quit")
                err << "glow: Glow isn't running\n";
            return 1;
        }
        return 0;
    }
    if (command == "--version") {
        out << "glow " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }
    // `circadian` alone is the background step; `circadian on|off [light]`
    // starts or stops the rhythm.
    QString rhythm;
    QString light = target;
    if (command == "circadian" && !args.value(1).isEmpty()) {
        rhythm = args.value(1);
        light = args.mid(2).join(' ');
        if (rhythm != "on" && rhythm != "off") {
            err << "glow: circadian takes on or off\n";
            return 1;
        }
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
    // The background step has nothing to do, and asks nothing of the
    // network, when no light follows the rhythm.
    const bool step = command == "circadian" && rhythm.isEmpty();
    if (step && backend.circadianCount() == 0)
        return 0;
    // Tests run with a folder of their own and leave the system's jobs alone.
    Scheduler scheduler;
    if (configDirectory.isEmpty())
        backend.setScheduler([&scheduler](bool on) { scheduler.apply(on); });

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
        // The background step tries again in five minutes; a computer away
        // from home isn't a failure worth logging every time.
        return step ? 0 : 1;
    }

    if (command != "status") {
        int row = -1;
        if (!light.isEmpty() && !step) {
            const auto &lights = backend.lights()->lights();
            for (int i = 0; i < lights.size() && row < 0; ++i)
                if (lights[i].mac.compare(light, Qt::CaseInsensitive) == 0
                    || lights[i].name.compare(light, Qt::CaseInsensitive) == 0)
                    row = i;
            if (row < 0) {
                err << "glow: no light called " << light << "\n";
                return 1;
            }
        }
        if (step)
            backend.applyCircadian();
        else if (!rhythm.isEmpty())
            backend.setCircadian(row, rhythm == "on");
        else if (command == "toggle")
            backend.togglePower(row);
        else
            backend.setPower(row, command == "on");
        backend.flushNow();
        waitFor(backend, SettleTimeoutMs, [&] { return backend.settled(); });
        if (scheduler.busy()) {
            QEventLoop loop;
            QObject::connect(&scheduler, &Scheduler::finished, &loop, &QEventLoop::quit);
            QTimer::singleShot(10000, &loop, &QEventLoop::quit);
            loop.exec();
        }
        const auto &lights = backend.lights()->lights();
        const bool lost = row >= 0 ? !lights[row].reachable
                                   : std::any_of(lights.begin(), lights.end(), [](const Light &l) { return !l.reachable; });
        if (lost && !step) {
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
