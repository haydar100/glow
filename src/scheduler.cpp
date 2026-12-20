#include "scheduler.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

#ifdef Q_OS_LINUX
const QString Unit = "glow-circadian";
#endif
#ifdef Q_OS_WIN
const QString Task = "Glow circadian rhythm";
#endif

#ifdef Q_OS_LINUX
QString unitDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/systemd/user";
}

bool writeFile(const QString &path, const QString &contents) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents.toUtf8()) >= 0 && file.commit();
}
#endif

} // namespace

Scheduler::Scheduler(QObject *parent) : QObject(parent) {}

QString Scheduler::serviceUnit(const QString &program) {
    // systemd takes a quoted path, with its own escapes for quotes and backslashes.
    QString quoted = program;
    quoted.replace("\\", "\\\\").replace("\"", "\\\"");
    return "[Unit]\n"
           "Description=Glow: move the WiZ lights along the circadian rhythm\n\n"
           "[Service]\n"
           "Type=oneshot\n"
           "ExecStart=\"" + quoted + "\" circadian\n";
}

QString Scheduler::timerUnit() {
    return "[Unit]\n"
           "Description=Glow circadian rhythm, every five minutes\n\n"
           "[Timer]\n"
           "OnCalendar=*:0/5\n"
           "AccuracySec=20s\n\n"
           "[Install]\n"
           "WantedBy=timers.target\n";
}

void Scheduler::apply(bool on) {
    if (m_state == int(on))
        return;
    m_state = int(on);
    const QString program = QCoreApplication::applicationFilePath();
#if defined(Q_OS_WIN)
    if (on)
        run("schtasks", {"/Create", "/F", "/SC", "MINUTE", "/MO", "5", "/TN", Task,
                         "/TR", "\"" + QDir::toNativeSeparators(program) + "\" circadian"});
    else
        run("schtasks", {"/Delete", "/F", "/TN", Task});
#elif defined(Q_OS_LINUX)
    const QString directory = unitDirectory();
    if (on) {
        QDir().mkpath(directory);
        if (!writeFile(directory + "/" + Unit + ".service", serviceUnit(program))
            || !writeFile(directory + "/" + Unit + ".timer", timerUnit()))
            return;
        run("systemctl", {"--user", "daemon-reload"});
        run("systemctl", {"--user", "enable", "--now", Unit + ".timer"});
    } else {
        run("systemctl", {"--user", "disable", "--now", Unit + ".timer"});
        QFile::remove(directory + "/" + Unit + ".service");
        QFile::remove(directory + "/" + Unit + ".timer");
    }
#else
    Q_UNUSED(program)
#endif
}

void Scheduler::run(const QString &program, const QStringList &arguments) {
    // The commands run one after another, in order; the locker holds the
    // application open until the last is done.
    if (m_queue.isEmpty())
        m_locker = std::make_unique<QEventLoopLocker>();
    m_queue.append({program, arguments});
    if (m_queue.size() == 1)
        startNext();
}

void Scheduler::startNext() {
    if (m_queue.isEmpty()) {
        m_locker.reset();
        emit finished();
        return;
    }
    auto *process = new QProcess(this);
#ifdef Q_OS_WIN
    // schtasks is a console program; without this a window flashes up.
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    auto next = [this, process] {
        process->deleteLater();
        m_queue.removeFirst();
        startNext();
    };
    connect(process, &QProcess::finished, this, next);
    connect(process, &QProcess::errorOccurred, this, [next](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            next();
    });
    process->start(m_queue.first().first, m_queue.first().second);
}
