#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QUrlQuery>
#include <functional>

class QTcpServer;
class QTcpSocket;

namespace apron {

struct HttpRequest {
    QString path; // decoded, without the query
    QUrlQuery query;
    QString host; // as the device wrote it, without the port
    QHostAddress peer;
};

struct HttpResponse {
    int status = 200;
    QByteArray contentType = "text/plain; charset=utf-8";
    QByteArray body;
    QByteArray etag; // names this body; a device that has it already gets a short "304 Not Modified"
    QList<QPair<QByteArray, QByteArray>> headers;
};

// Loopback, private (192.168.x.x, 10.x.x.x, ...) and link-local addresses.
bool isLocalNetworkAddress(const QHostAddress& address);

// An IP address or a name that only exists on a local network ("my-pc", "my-pc.local"). Any other name may
// belong to a website that points it at this PC, to read the pages through the visitor's browser.
bool isLocalHostName(const QString& host);

/**
 * Small read-only HTTP/1.1 server for devices on the local network: GET and HEAD, keep-alive, replies
 * now or later. Connections from public internet addresses are dropped, and request size, connection
 * count and idle time are limited.
 */
class LocalHttpServer : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(const HttpResponse&)>;
    using Handler = std::function<void(const HttpRequest&, const Reply&)>;

    explicit LocalHttpServer(Handler handler, QObject* parent = nullptr);
    ~LocalHttpServer() override;

    bool listen(const QHostAddress& address, quint16 port, QString* errorOut = nullptr);
    void close(); // also ends open connections
    bool isListening() const;
    quint16 port() const;

private:
    void onNewConnection();

    Handler m_handler;
    QTcpServer* m_server = nullptr;
    QList<QTcpSocket*> m_sockets;
};

} // namespace apron
