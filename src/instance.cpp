#include "instance.h"

#include <QCryptographicHash>
#include <QDir>
#include <QLocalSocket>

namespace {

constexpr int TimeoutMs = 1000;

} // namespace

Instance::Instance(const QString &name, QObject *parent)
    : QObject(parent), m_name(name.isEmpty() ? defaultName() : name) {
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                if (!socket->canReadLine())
                    return;
                const QByteArray message = socket->readLine().trimmed();
                // Answered before acting, so the sender knows it arrived
                // even when the message ends this process.
                socket->write("ok\n");
                socket->flush();
                if (message == "show")
                    emit showRequested();
                else if (message == "quit")
                    emit quitRequested();
            });
        }
    });
}

QString Instance::defaultName() {
    // One per user: on Linux the socket lives in a shared folder, and on
    // Windows pipe names are global.
    const QByteArray user = QDir::homePath().toUtf8();
    return "glow-" + QCryptographicHash::hash(user, QCryptographicHash::Sha1).toHex().left(12);
}

bool Instance::listen() {
    if (send("ping"))
        return false;
    // Nothing answered, so a socket left by a Glow that crashed is stale.
    QLocalServer::removeServer(m_name);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    return m_server.listen(m_name);
}

bool Instance::send(const QByteArray &message) const {
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(TimeoutMs))
        return false;
    socket.write(message + "\n");
    if (!socket.waitForBytesWritten(TimeoutMs))
        return false;
    return socket.waitForReadyRead(TimeoutMs) && socket.readLine().trimmed() == "ok";
}
