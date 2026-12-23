#pragma once

#include "domain/FlightTracking.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <array>
#include <optional>

class QTimer;
class QUdpSocket;

namespace apron {

enum class XPlaneLinkState {
    Disconnected,
    WaitingForSim,
    Live
};

QString toString(XPlaneLinkState state);

struct XPlaneBeaconInfo {
    QString host;
    quint16 port = 49000;
    QString computerName;
    int xplaneVersion = 0; // e.g. 121400 for X-Plane 12.1.4
};

// ---- Pure binary packet builders & parsers (unit-tested without sockets) -------------------

// Builds X-Plane's 413-byte RREF subscription/unsubscription datagram ("RREF\0" + int32 freq + int32 id + char[400]).
QByteArray buildRrefRequestPacket(qint32 frequencyHz, qint32 index, const QByteArray& datarefPath);

// Builds X-Plane's RADR weather radar stream request ("RADR\0" + ASCII points-per-frame + '\0').
QByteArray buildRadrRequestPacket(int pointsPerFrame);

// Parses an incoming "RREF" datagram into (index, float value) pairs.
bool parseRrefPacket(const QByteArray& datagram, QList<QPair<qint32, float>>& outValues);

// Parses an incoming "RADR" datagram (supports both X-Plane 12 24-byte cells and X-Plane 11 13/16-byte cells).
bool parseRadrPacket(const QByteArray& datagram, QList<XPlaneRadarCell>& outCells, qint64 nowEpochSec = 0);

// Parses X-Plane's multicast "BECN\0" discovery packet (239.255.1.1:49707).
std::optional<XPlaneBeaconInfo> parseBecnPacket(const QByteArray& datagram, const QString& senderHost);

/**
 * Native UDP client for X-Plane 12 / 11 (default 127.0.0.1:49000, zero X-Plane plugin required).
 * Streams aircraft telemetry, local/regional X-Plane weather datarefs (RREF),
 * and surrounding volumetric cloud & precipitation radar scan cells (RADR).
 */
class XPlaneClient : public QObject {
    Q_OBJECT
public:
    explicit XPlaneClient(QObject* parent = nullptr);
    ~XPlaneClient() override;

    void connectToSim(const QString& host = "127.0.0.1", quint16 port = 49000);
    void disconnectFromSim();

    bool isActive() const { return m_linkState != XPlaneLinkState::Disconnected; }
    XPlaneLinkState linkState() const { return m_linkState; }
    QString targetHost() const { return m_host; }
    quint16 targetPort() const { return m_port; }

    const XPlaneAircraftState& aircraftState() const { return m_state; }
    // Cells with cloud or precipitation; refreshed about once per second.
    const QList<XPlaneRadarCell>& radarCells() const { return m_radarSnapshot; }
    void clearRadarCells();

signals:
    void linkStateChanged(apron::XPlaneLinkState state, const QString& summary);
    void aircraftStateUpdated(const apron::XPlaneAircraftState& state);
    void radarCellsUpdated(int cellCount);
    void beaconDiscovered(const apron::XPlaneBeaconInfo& beacon);

private:
    void sendSubscriptions(bool subscribe);
    void onReadyRead();
    void onBeaconReadyRead();
    void onWatchdogTick();
    void applyDatarefValue(qint32 id, float value);
    void mergeRadarCells(const QList<XPlaneRadarCell>& incoming);
    void publishRadarCells();
    void setLinkState(XPlaneLinkState next, const QString& summary);

    QUdpSocket* m_socket = nullptr;
    QUdpSocket* m_beaconSocket = nullptr;
    QTimer* m_watchdogTimer = nullptr;
    QTimer* m_emitTimer = nullptr;

    QString m_host = "127.0.0.1";
    QHostAddress m_resolvedAddr = QHostAddress::LocalHost;
    quint16 m_port = 49000;
    XPlaneLinkState m_linkState = XPlaneLinkState::Disconnected;

    XPlaneAircraftState m_state;
    BumpMeter m_bumps;
    LandingProbe m_probe;
    std::array<bool, 4> m_engRunning{false, false, false, false};
    std::array<char, 4> m_type{}; // the letters of the aircraft type
    bool m_hasXp12Temp = false;
    bool m_hasXp12Wind = false;
    bool m_hasXp12Qnh = false;
    bool m_stateDirty = false;
    bool m_radarDirty = false;
    qint64 m_lastPacketMs = 0;
    qint64 m_lastResubscribeMs = 0;

    // Spatial hash of the recent X-Plane RADR weather cells, and the list published from it.
    QHash<quint64, XPlaneRadarCell> m_radarGrid;
    QList<XPlaneRadarCell> m_radarSnapshot;
    qint64 m_lastRadarEmitMs = 0;
};

} // namespace apron
