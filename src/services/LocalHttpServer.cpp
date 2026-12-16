#include "LocalHttpServer.h"

#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <memory>

namespace apron {

namespace {

constexpr int kMaxRequestBytes = 16 * 1024;
constexpr int kMaxConnections = 64;
constexpr int kIdleTimeoutMs = 30 * 1000;

QByteArray reasonPhrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 421: return "Misdirected Request";
        case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 503: return "Service Unavailable";
        default:  return "Status";
    }
}

// One keep-alive connection. Requests are answered one after the other; it lives as long as its socket.
class HttpConnection : public QObject {
public:
    HttpConnection(QTcpSocket* socket, LocalHttpServer::Handler handler)
        : QObject(socket), m_socket(socket), m_handler(std::move(handler)), m_idle(new QTimer(this)) {
        m_socket->setReadBufferSize(kMaxRequestBytes);
        m_idle->setSingleShot(true);
        m_idle->setInterval(kIdleTimeoutMs);
        connect(m_idle, &QTimer::timeout, m_socket, &QTcpSocket::abort);
        connect(m_socket, &QTcpSocket::readyRead, this, &HttpConnection::processNext);
        connect(m_socket, &QTcpSocket::bytesWritten, m_idle, qOverload<>(&QTimer::start)); // a slow download is not idle
        m_idle->start();
    }

private:
    void processNext() {
        if (m_waitingForReply || m_closing) return;
        m_buffer += m_socket->read(kMaxRequestBytes + 1 - m_buffer.size());
        const qsizetype end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (m_buffer.size() > kMaxRequestBytes) fail(431);
            return;
        }
        const QList<QByteArray> lines = m_buffer.left(end).split('\n');
        m_buffer.remove(0, end + 4);

        const QList<QByteArray> first = lines.first().trimmed().split(' ');
        if (first.size() != 3 || !first[1].startsWith('/') || !first[2].startsWith("HTTP/1.")) return fail(400);
        if (first[0] != "GET" && first[0] != "HEAD") return fail(405);
        m_headOnly = first[0] == "HEAD";
        m_keepAlive = first[2] != "HTTP/1.0";
        m_etag.clear();
        QString host;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const qsizetype colon = lines[i].indexOf(':');
            const QByteArray name = lines[i].left(colon).trimmed().toLower();
            const QByteArray raw = lines[i].mid(colon + 1).trimmed();
            const QByteArray value = raw.toLower();
            if (name == "connection" && value == "close") m_keepAlive = false;
            if (name == "if-none-match") m_etag = raw;
            if (name == "host") host = QUrl("http://" + QString::fromLatin1(value)).host();
            // Requests with a body are never needed here
            if (name == "transfer-encoding" || (name == "content-length" && value != "0")) return fail(400);
        }

        const QUrl url = QUrl::fromEncoded("http://local" + first[1]);
        if (!url.isValid()) return fail(400);
        if (!host.isEmpty() && !isLocalHostName(host)) return fail(421);
        HttpRequest request;
        request.path = url.path(QUrl::FullyDecoded);
        request.query = QUrlQuery(url);
        request.host = host;
        request.peer = m_socket->peerAddress();

        m_waitingForReply = true;
        m_idle->stop();
        // The reply may come after the device has disconnected, and only the first one counts.
        auto answered = std::make_shared<bool>(false);
        m_handler(request, [self = QPointer<HttpConnection>(this), answered](const HttpResponse& response) {
            if (*answered || !self) return;
            *answered = true;
            self->send(response);
        });
    }

    void fail(int status) {
        m_keepAlive = false;
        m_headOnly = false;
        HttpResponse response;
        response.status = status;
        response.body = reasonPhrase(status);
        send(response);
    }

    void send(const HttpResponse& response) {
        m_waitingForReply = false;
        const QByteArray etag = response.etag.isEmpty() ? QByteArray() : '"' + response.etag + '"';
        const bool known = !etag.isEmpty() && m_etag == etag;
        const int status = known ? 304 : response.status;
        const QByteArray body = known ? QByteArray() : response.body;
        QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reasonPhrase(status) +
                          "\r\nContent-Type: " + response.contentType +
                          "\r\nContent-Length: " + QByteArray::number(body.size()) +
                          (etag.isEmpty() ? QByteArray() : "\r\nETag: " + etag) +
                          "\r\nX-Content-Type-Options: nosniff\r\n";
        for (const auto& [name, value] : response.headers) head += name + ": " + value + "\r\n";
        head += m_keepAlive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
        m_socket->write(head);
        if (!m_headOnly) m_socket->write(body);
        m_idle->start();
        if (!m_keepAlive) {
            m_closing = true;
            m_socket->disconnectFromHost(); // after the data is sent
            return;
        }
        // Queued: the next request may already be in the buffer
        QMetaObject::invokeMethod(this, [this]() { processNext(); }, Qt::QueuedConnection);
    }

    QTcpSocket* m_socket;
    LocalHttpServer::Handler m_handler;
    QTimer* m_idle;
    QByteArray m_buffer;
    QByteArray m_etag; // what the device has already
    bool m_waitingForReply = false;
    bool m_closing = false;
    bool m_keepAlive = true;
    bool m_headOnly = false;
};

} // namespace

bool isLocalNetworkAddress(const QHostAddress& address) {
    bool isV4 = false;
    const quint32 v4 = address.toIPv4Address(&isV4); // also unwraps ::ffff:a.b.c.d
    const QHostAddress a = isV4 ? QHostAddress(v4) : address;
    return a.isLoopback() || a.isLinkLocal() || a.isPrivateUse();
}

bool isLocalHostName(const QString& host) {
    const QString name = host.toLower();
    if (!QHostAddress(name).isNull() || !name.contains('.')) return true;
    for (const char* ending : {".local", ".lan", ".localhost", ".home.arpa", ".internal"}) {
        if (name.endsWith(QLatin1String(ending))) return true;
    }
    return false;
}

LocalHttpServer::LocalHttpServer(Handler handler, QObject* parent)
    : QObject(parent), m_handler(std::move(handler)), m_server(new QTcpServer(this)) {
    connect(m_server, &QTcpServer::newConnection, this, &LocalHttpServer::onNewConnection);
}

LocalHttpServer::~LocalHttpServer() { close(); }

bool LocalHttpServer::listen(const QHostAddress& address, quint16 port, QString* errorOut) {
    close();
    if (m_server->listen(address, port)) return true;
    if (errorOut) *errorOut = m_server->errorString();
    return false;
}

void LocalHttpServer::close() {
    m_server->close();
    const QList<QTcpSocket*> sockets = std::exchange(m_sockets, {});
    for (QTcpSocket* socket : sockets) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
}

bool LocalHttpServer::isListening() const { return m_server->isListening(); }
quint16 LocalHttpServer::port() const { return m_server->serverPort(); }

void LocalHttpServer::onNewConnection() {
    while (QTcpSocket* socket = m_server->nextPendingConnection()) {
        if (m_sockets.size() >= kMaxConnections || !isLocalNetworkAddress(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        m_sockets.append(socket);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            m_sockets.removeOne(socket);
            socket->deleteLater();
        });
        new HttpConnection(socket, m_handler);
    }
}

} // namespace apron
