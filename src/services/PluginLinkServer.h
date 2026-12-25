#pragma once

#include "domain/Checklist.h"
#include "domain/WeatherWatch.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>
#include <utility>

class QTcpServer;
class QTcpSocket;
class QTimer;

namespace apron {

struct PluginMissionItem {
    QString id;
    QString label; // Exact same label as FlightTrackerTab's mission picker (plain ASCII)
};

// Briefing departure, weight, fuel, and CG snapshot for the currently tracked mission (no crew/pax names).
struct PluginAircraftConfig {
    bool available = false;
    QString missionId;
    QString missionCode;
    QString aircraftLabel;       // e.g. "N510VA (C510)"
    QString departureIcao;       // e.g. "LFPB"
    bool hasDeparturePos = false;
    double departureLat = 0.0;
    double departureLon = 0.0;
    QString departureParking;    // planned departure parking stand name (optional)
    bool hasDepartureParkingPos = false;
    double departureParkingLat = 0.0;
    double departureParkingLon = 0.0;
    double departureParkingHdg = 0.0;
    QString departureUtc;        // ISO-8601 UTC from briefing (empty if unset)
    QString arrivalIcao;         // e.g. "LSGG"
    bool hasArrivalPos = false;
    double arrivalLat = 0.0;
    double arrivalLon = 0.0;
    QString arrivalParking;      // planned arrival parking stand name (optional)
    bool hasArrivalParkingPos = false;
    double arrivalParkingLat = 0.0;
    double arrivalParkingLon = 0.0;
    double arrivalParkingHdg = 0.0;
    bool missionStarted = false;   // true once started via plugin & confirmed by app
    bool missionCompleted = false; // true once mission is completed (auto or manual)
    double bowKg = 0.0;          // empty aircraft with crew, 0 when unknown
    double payloadKg = 0.0;
    double fuelKg = 0.0;
    int fuelLbs = 0;
    int paxCount = 0;
    int baggageKg = 0;
    int cargoKg = 0;
    int plannedCruiseAltFt = 0;
    QString alternateIcao;       // empty without one
    bool loadsInPounds = false;  // how the window shows the load
    bool weightsInKilograms = false; // and the fuel
    bool hasCg = false;
    double cgArmIn = 0.0;
    double cgEnvelopePct = -1.0; // 0..100 between fwd & aft limits (-1 if unknown)
    double cgShiftM = 0.0;       // (cgArmIn - bowArmIn) in meters
    QList<double> stationsKg;    // forward-to-aft station loads in kg
};

/**
 * Localhost-only TCP server (127.0.0.1:8771) for the X-Plane cockpit plugin.
 * Protocol: newline-delimited UTF-8 JSON (max 16 KB/line), one plugin client at a time.
 * Sends: hello, status, missions, checklist, alert, clear, ping. Receives: hello, ack, select_mission, ping.
 * Pure QtCore + QtNetwork (zero QtGui/QtWidgets).
 */
class PluginLinkServer : public QObject {
    Q_OBJECT
public:
    static constexpr int kProtocolVersion = 1;
    static constexpr quint16 kDefaultPort = 8771;
    static constexpr qsizetype kMaxLineBytes = 16 * 1024;

    explicit PluginLinkServer(const QString& appVersion, QObject* parent = nullptr);

    bool start(quint16 port = kDefaultPort, QString* errorOut = nullptr);
    void stop();
    bool isListening() const;
    quint16 port() const;

    bool isPluginConnected() const;
    QString pluginVersion() const { return m_pluginVersion; }

    // Updates cached snapshot and sends to the connected plugin (and replays on reconnect with sound=false).
    void setCurrentState(WeatherWatchStatus status, const QDateTime& checkedUtc, const QString& missionCode,
                         const QList<WatchAlert>& openAlerts);
    void setMissionList(const QList<PluginMissionItem>& missions, const QString& selectedId);
    const QList<PluginMissionItem>& missionList() const { return m_missions; }
    void setAircraftConfig(const PluginAircraftConfig& config);
    // The checklists of the tracked mission, figures filled in; sent when they changed
    void setChecklists(const QList<Checklist>& normal, const QList<Checklist>& emergencies);
    void sendStatus(WeatherWatchStatus status, const QDateTime& checkedUtc, const QString& missionCode);
    void sendMissionStarted(const QString& missionId, bool ok, const QString& message);
    void sendMissionCompleted(const QString& missionId, const QString& message);
    // The answer to flightPlanRequested: the plan in X-Plane's format, or why there is none
    void sendFlightPlan(const QString& missionId, bool ok, const QString& name, const QString& plan, const QString& message);
    // Lines for the window during the flight; sent when they changed
    void sendFlightLines(const QString& missionId, const QStringList& lines);
    void sendAlert(const WatchAlert& alert, bool forceSilent = false);
    void sendClear(const QString& id, const QString& reason);
    // The clock that the times of the alerts are in: X-Plane's own when its weather follows it. Without one: the PC's.
    void setAlertClock(std::function<QDateTime()> nowUtc) { m_alertClock = std::move(nowUtc); }

    // Pure serialization helpers (for unit tests)
    static QByteArray encodeHello(const QString& appVersion);
    static QByteArray encodeStatus(WeatherWatchStatus status, const QDateTime& checkedUtc, const QString& missionCode);
    static QByteArray encodeMissions(const QList<PluginMissionItem>& missions, const QString& selectedId);
    static QByteArray encodeChecklists(const QList<Checklist>& normal, const QList<Checklist>& emergencies); // several lines
    static QByteArray encodeAircraftConfig(const PluginAircraftConfig& config);
    static QByteArray encodeMissionStarted(const QString& missionId, bool ok, const QString& message);
    static QByteArray encodeMissionCompleted(const QString& missionId, const QString& message);
    static QByteArray encodeFlightPlan(const QString& missionId, bool ok, const QString& name, const QString& plan, const QString& message);
    static QByteArray encodeFlightLines(const QString& missionId, const QStringList& lines);
    static QByteArray encodeAlert(const WatchAlert& alert, bool forceSilent = false, const QDateTime& nowUtc = {});
    static QByteArray encodeClear(const QString& id, const QString& reason);
    static QByteArray encodePing();

signals:
    void pluginConnected(const QString& version);
    void pluginDisconnected();
    void protocolMismatch(int pluginProtocol);
    void alertAcknowledged(const QString& id, int revision);
    void missionSelectionRequested(const QString& missionId);
    void missionStartRequested(const QString& missionId, bool aircraftConfigured,
                               const QString& airportIcao, const QString& simUtc);
    void missionEndRequested(const QString& missionId);
    void missionAbortRequested(const QString& missionId);
    void missionCompleteRequested(const QString& missionId);
    void flightPlanRequested(const QString& missionId);

private:
    void onNewConnection();
    void onClientReadyRead();
    void onClientDisconnected();
    void onHeartbeatTick();
    void handleLine(const QByteArray& line);
    void writeLine(const QByteArray& line);
    void dropClient();

    QDateTime alertNowUtc() const { return m_alertClock ? m_alertClock() : QDateTime::currentDateTimeUtc(); }

    std::function<QDateTime()> m_alertClock;
    QString m_appVersion;
    QTcpServer* m_server = nullptr;
    QTcpSocket* m_client = nullptr;
    QTimer* m_heartbeat = nullptr;
    QByteArray m_buffer;
    qint64 m_lastRxMs = 0;
    QString m_pluginVersion;

    // Last state kept so a reconnecting plugin gets status, missions, and all open alerts (sound=false).
    WeatherWatchStatus m_status = WeatherWatchStatus::OffNoMission;
    QDateTime m_checkedUtc;
    QString m_missionCode;
    QList<WatchAlert> m_openAlerts;
    QByteArray m_flightLines; // as sent last
    QByteArray m_checklists = encodeChecklists({}, {});
    QList<PluginMissionItem> m_missions;
    QString m_selectedMissionId;
    PluginAircraftConfig m_aircraftConfig;
};

} // namespace apron
