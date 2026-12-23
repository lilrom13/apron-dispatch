#include "RunningCopy.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

namespace apron {

namespace {
constexpr int kWaitMs = 1000;
constexpr qint64 kLongestPath = 32 * 1024;
const QByteArray kDone = "ok";
} // namespace

RunningCopy::RunningCopy(const QString& dataPath, QObject* parent) : QObject(parent) {
    const QByteArray path = QFileInfo(dataPath).absoluteFilePath().toUtf8();
    m_name = "ApronDispatch-" + QString::fromLatin1(QCryptographicHash::hash(path, QCryptographicHash::Sha256).toHex().first(24));
}

bool RunningCopy::handOver(const QString& file) const {
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(kWaitMs)) return false;
    socket.write(file.toUtf8() + '\n');
    QByteArray answer;
    while (!answer.startsWith(kDone) && socket.waitForReadyRead(kWaitMs)) answer += socket.readAll();
    return answer.startsWith(kDone); // a copy that hangs does not count
}

bool RunningCopy::listen() {
    if (m_server) return true;
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &RunningCopy::onConnection);
    if (m_server->listen(m_name)) return true;
    QLocalServer::removeServer(m_name); // left behind by a crash; whoever calls this holds the data file
    return m_server->listen(m_name);
}

void RunningCopy::onConnection() {
    while (QLocalSocket* socket = m_server->nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        const auto read = [this, socket]() {
            if (!socket->canReadLine()) {
                if (socket->bytesAvailable() > kLongestPath) socket->abort();
                return;
            }
            const QString file = QString::fromUtf8(socket->readLine(kLongestPath)).chopped(1);
            socket->write(kDone);
            socket->disconnectFromServer();
            QTimer::singleShot(0, this, [this, file]() { emit opened(file); }); // a dialog must not keep the other one waiting
        };
        connect(socket, &QLocalSocket::readyRead, this, read);
        read();
    }
}

} // namespace apron
