#pragma once

#include "services/LocalHttpServer.h"
#include "services/XPlaneForecastReader.h"
#include "services/XPlaneWeatherReader.h"

#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

namespace apron {

class DispatchController;

/**
 * Serves the live map and all its weather as a web page to a tablet or phone on the same network.
 * Read-only: nothing can be changed from the web page. Data is only given out with the access code.
 *
 *   /                     the web page (src/web), no data in it
 *   /api/state            JSON: aircraft, route, track, airport weather, layer versions
 *   /api/radar            live radar cells, 14 bytes each (see radarBytes)
 *   /api/forecast         rain and cloud grids, one byte per point (see forecastBytes)
 *   /api/layers           JSON: the map layers with their levels and colours
 *   /api/field            one layer for the world: ?layer=<id>&level=<n> (see serveField)
 *   /tiles/<z>/<x>/<y>    map tiles through the app's OpenStreetMap cache
 */
class WeatherWebServer : public QObject {
    Q_OBJECT
public:
    explicit WeatherWebServer(DispatchController* controller, QObject* parent = nullptr);

    // Uses the port and access code of the settings; creates the code on the first start.
    bool start(QString* errorOut = nullptr);
    bool start(const QHostAddress& address, quint16 port, QString* errorOut = nullptr);
    void stop();
    bool isRunning() const { return m_http->isListening(); }
    quint16 port() const { return m_http->port(); }
    QString accessCode() const { return m_code; }
    // Every device has to enter the new code.
    void renewAccessCode();

    // Addresses to open on the tablet, the most likely one first.
    QStringList urls() const;
    // Devices that asked for data in the last 10 seconds.
    int connectedDevices() const;

signals:
    void runningChanged(bool running);

private:
    struct Peer {
        qint64 lastSeenMs = 0;
        qint64 lastFailureMs = 0;
        int failures = 0;
    };

    void handle(const HttpRequest& request, const LocalHttpServer::Reply& reply);
    bool authorize(const HttpRequest& request, HttpResponse& denied);
    void serveTile(const QString& path, const LocalHttpServer::Reply& reply);
    void serveProfile(const HttpRequest& request, const LocalHttpServer::Reply& reply);
    void serveField(const HttpRequest& request, const LocalHttpServer::Reply& reply);
    void answerTile(const QString& key, const QByteArray& png);
    void saveAccessCode(const QString& code);
    void refreshWeather();
    // The plan (route, airports, reports) and the flown track are only sent when the device has older ones.
    QByteArray stateJson(const QString& planOfDevice, const QString& trackOfDevice);
    QJsonObject planJson(const std::optional<Mission>& mission) const;
    QByteArray kneeboardBytes() const;

    DispatchController* m_controller;
    LocalHttpServer* m_http;
    QString m_code;
    QHash<QString, Peer> m_peers;
    struct WaitingTile {
        quint64 number = 0;
        LocalHttpServer::Reply reply;
    };
    QHash<QString, QList<WaitingTile>> m_waitingTiles; // by "z/x/y"
    quint64 m_lastTileNumber = 0;

    // Weather files are read at most every few seconds, however many devices ask.
    XPlaneRouteWeatherReport m_report;
    WeatherForecastPtr m_forecast;
    QString m_forecastNote; // why there is none, or a warning about it
    QString m_weatherKey;
    qint64 m_weatherReadMs = 0;

    int m_radarVersion = 0;
    QByteArray m_radarBytes;
    int m_radarBytesVersion = -1;
    QByteArray m_forecastBytes;
    WeatherForecastPtr m_forecastOfBytes;
};

} // namespace apron
