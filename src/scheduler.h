#pragma once

#include <QEventLoopLocker>
#include <QList>
#include <QObject>
#include <QPair>
#include <memory>
#include <QStringList>

// Keeps a background job that runs `glow circadian` every five minutes while
// any light follows the rhythm, so it carries on with the window closed: a
// systemd user timer on Linux, a scheduled task on Windows.
class Scheduler : public QObject {
    Q_OBJECT

public:
    explicit Scheduler(QObject *parent = nullptr);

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
    void run(const QString &program, const QStringList &arguments);
    void startNext();

    QList<QPair<QString, QStringList>> m_queue;
    std::unique_ptr<QEventLoopLocker> m_locker;
    // Whether the job was last installed, so repeated calls do nothing.
    int m_state = -1;
};
