#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>

// Keeps Glow to one window per user, and lets commands reach it: opening
// Glow again brings the running window forward, and `glow quit` (the bar
// widget's Quit Glow) ends it. A local socket, so it works the same on Linux
// and Windows.
class Instance : public QObject {
    Q_OBJECT

public:
    // Tests pass a name of their own.
    explicit Instance(const QString &name = {}, QObject *parent = nullptr);

    // Starts answering; false if another Glow already does.
    bool listen();
    // Sends a message ("show" or "quit") to the running Glow; false if none
    // is running.
    bool send(const QByteArray &message) const;

    static QString defaultName();

signals:
    void showRequested();
    void quitRequested();

private:
    QString m_name;
    QLocalServer m_server;
};
