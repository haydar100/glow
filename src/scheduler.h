#pragma once

#include <QEventLoopLocker>
#include <QList>
#include <QObject>
#include <functional>
#include <memory>
#include <QStringList>

// Keeps a background job that runs `glow circadian` every five minutes while
// any light follows the rhythm, so it carries on with the window closed: a
// systemd user timer on Linux, a scheduled task on Windows.
class Scheduler : public QObject {
    Q_OBJECT

public:
    // Tests pass a stand-in for systemctl, so they never reach the real one.
    explicit Scheduler(const QString &systemctl = {}, QObject *parent = nullptr);

    // Installs or removes the job. The work runs in the background; each
    // call holds the application open until it is done.
    void apply(bool on);
    bool busy() const { return !m_queue.isEmpty(); }

    // The unit files, for the given glow binary (Linux).
    static QString serviceUnit(const QString &program);
    static QString timerUnit();

signals:
    void finished();

private:
    // A command to run, or else something to do between commands.
    struct Step {
        QString program;
        QStringList arguments;
        std::function<void()> action;
    };
    void run(const QString &program, const QStringList &arguments);
    void then(std::function<void()> action);
    void enqueue(Step step);
    void startNext();

    QString m_systemctl;
    QList<Step> m_queue;
    std::unique_ptr<QEventLoopLocker> m_locker;
    // Whether the job was last installed, so repeated calls do nothing.
    int m_state = -1;
};
