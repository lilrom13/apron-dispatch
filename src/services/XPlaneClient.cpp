#include "XPlaneClient.h"
#include "domain/Geo.h"
#include "domain/Units.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QHostInfo>
#include <QNetworkInterface>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace apron {

namespace {

constexpr double kMetersToFeet = 3.280839895;
constexpr double kMpsToKnots = 1.943844492;
constexpr int kDefaultRadrPointsPerFrame = 75;
// X-Plane scans a regular grid around the aircraft: one cell per NM (1/60 deg of latitude, and
// 1/60 deg / cos(latitude) of longitude), about 63,000 points, refreshed every 15 to 40 seconds.
constexpr double kRadarCellDeg = 1.0 / 60.0;
constexpr qint64 kRadarCellTtlSec = 180; // cells the scan no longer covers disappear after this
constexpr qint64 kRadarEmitIntervalMs = 1000;

enum DatarefId : qint32 {
    DrefLat = 1,
    DrefLon,
    DrefElevM,
    DrefAglM,
    DrefGsMps,
    DrefIasKts,
    DrefTasMps,
    DrefTruePsi,
    DrefHpath,
    DrefPitch,
    DrefRoll,
    DrefVsFpm,
    DrefFuelTotalKg,
    DrefGrossWtKg,
    DrefOnGround,
    DrefParkBrake,
    DrefEngRunning0,
    DrefEngRunning1,
    DrefEngRunning2,
    DrefEngRunning3,
    DrefPaused,
    DrefZuluSec,
    DrefLocalSec,
    DrefLocalDay,
    DrefLoadFactor,
    DrefReplay,
    DrefEmptyKg,
    DrefMaxKg,
    DrefType0, // one id per letter
    DrefType3 = DrefType0 + 3,

    // X-Plane 12 aircraft & regional weather
    DrefXp12TempC = 100,
    DrefXp12WindDir,
    DrefXp12WindMps,
    DrefXp12PrecipAcft,
    DrefFrameIce,
    DrefXp12QnhPa,
    DrefXp12VisSm,
    DrefXp12RainPct,
    DrefXp12WxSource,
    DrefXp12WxTimeSource,
    DrefCloudBase0,
    DrefCloudBase1,
    DrefCloudBase2,
    DrefCloudTop0,
    DrefCloudTop1,
    DrefCloudTop2,
    DrefCloudCov0,
    DrefCloudCov1,
    DrefCloudCov2,
    DrefSeaLevelTempC,
    DrefLocalVyMps,

    // One id per layer
    DrefLowWindAlt0 = 150,
    DrefLowWindSpeed0 = 160,
    DrefLowWindDir0 = 170,

    // X-Plane 11 legacy fallbacks (used only if XP12 datarefs haven't fired)
    DrefXp11TempC = 200,
    DrefXp11WindDir,
    DrefXp11WindKts,
    DrefXp11BaroInHg,
    DrefXp11VisM
};

struct SubscriptionSpec {
    qint32 id;
    qint32 freqHz;
    const char* path;
};

constexpr SubscriptionSpec kSubscriptions[] = {
    // As often as the fastest ones, so that it is known before the first position of a replay
    {DrefReplay,     20, "sim/time/is_in_replay"},
    {DrefLat,         5, "sim/flightmodel/position/latitude"},
    {DrefLon,         5, "sim/flightmodel/position/longitude"},
    {DrefElevM,       5, "sim/flightmodel/position/elevation"},
    {DrefAglM,        5, "sim/flightmodel/position/y_agl"},
    {DrefGsMps,       5, "sim/flightmodel/position/groundspeed"},
    {DrefIasKts,      5, "sim/flightmodel/position/indicated_airspeed"},
    {DrefTasMps,      5, "sim/flightmodel/position/true_airspeed"},
    {DrefTruePsi,     5, "sim/flightmodel/position/true_psi"},
    {DrefHpath,       5, "sim/flightmodel/position/hpath"},
    {DrefPitch,       2, "sim/flightmodel/position/theta"},
    {DrefRoll,        2, "sim/flightmodel/position/phi"},
    {DrefVsFpm,       5, "sim/flightmodel/position/vh_ind_fpm"},
    {DrefFuelTotalKg, 2, "sim/flightmodel/weight/m_fuel_total"},
    {DrefGrossWtKg,   1, "sim/flightmodel/weight/m_total"},
    {DrefOnGround,   20, "sim/flightmodel/failures/onground_any"},
    {DrefParkBrake,   2, "sim/cockpit2/controls/parking_brake_ratio"},
    {DrefEngRunning0, 1, "sim/flightmodel/engine/ENGN_running[0]"},
    {DrefEngRunning1, 1, "sim/flightmodel/engine/ENGN_running[1]"},
    {DrefEngRunning2, 1, "sim/flightmodel/engine/ENGN_running[2]"},
    {DrefEngRunning3, 1, "sim/flightmodel/engine/ENGN_running[3]"},
    {DrefPaused,      1, "sim/time/paused"},
    {DrefZuluSec,     1, "sim/time/zulu_time_sec"},
    {DrefLocalSec,    1, "sim/time/local_time_sec"},
    {DrefLocalDay,    1, "sim/time/local_date_days"},
    {DrefLocalVyMps, 20, "sim/flightmodel/position/local_vy"},
    {DrefLoadFactor, 20, "sim/flightmodel/forces/g_nrml"},
    {DrefEmptyKg,     1, "sim/aircraft/weight/acf_m_empty"},
    {DrefMaxKg,       1, "sim/aircraft/weight/acf_m_max"},
    {DrefType0 + 0,   1, "sim/aircraft/view/acf_ICAO[0]"},
    {DrefType0 + 1,   1, "sim/aircraft/view/acf_ICAO[1]"},
    {DrefType0 + 2,   1, "sim/aircraft/view/acf_ICAO[2]"},
    {DrefType0 + 3,   1, "sim/aircraft/view/acf_ICAO[3]"},

    // X-Plane 12 weather datarefs
    {DrefXp12TempC,      1, "sim/weather/aircraft/temperature_ambient_deg_c"},
    {DrefXp12WindDir,    2, "sim/weather/aircraft/wind_now_direction_degt"},
    {DrefXp12WindMps,    2, "sim/weather/aircraft/wind_now_speed_msc"},
    {DrefXp12PrecipAcft, 1, "sim/weather/aircraft/precipitation_on_aircraft_ratio"},
    {DrefFrameIce,       1, "sim/flightmodel/failures/frm_ice"},
    {DrefXp12QnhPa,      1, "sim/weather/region/sealevel_pressure_pas"},
    {DrefXp12VisSm,      1, "sim/weather/region/visibility_reported_sm"},
    {DrefXp12RainPct,    1, "sim/weather/region/rain_percent"},
    {DrefXp12WxSource,     1, "sim/weather/region/weather_source"},
    {DrefXp12WxTimeSource, 1, "sim/weather/region/rwx_time_source"},
    {DrefCloudBase0,     1, "sim/weather/region/cloud_base_msl_m[0]"},
    {DrefCloudBase1,     1, "sim/weather/region/cloud_base_msl_m[1]"},
    {DrefCloudBase2,     1, "sim/weather/region/cloud_base_msl_m[2]"},
    {DrefCloudTop0,      1, "sim/weather/region/cloud_tops_msl_m[0]"},
    {DrefCloudTop1,      1, "sim/weather/region/cloud_tops_msl_m[1]"},
    {DrefCloudTop2,      1, "sim/weather/region/cloud_tops_msl_m[2]"},
    {DrefCloudCov0,      1, "sim/weather/region/cloud_coverage_percent[0]"},
    {DrefCloudCov1,      1, "sim/weather/region/cloud_coverage_percent[1]"},
    {DrefCloudCov2,      1, "sim/weather/region/cloud_coverage_percent[2]"},
    {DrefSeaLevelTempC,  1, "sim/weather/region/sealevel_temperature_c"},
    {DrefLowWindAlt0 + 0, 1, "sim/weather/region/wind_altitude_msl_m[0]"},
    {DrefLowWindAlt0 + 1, 1, "sim/weather/region/wind_altitude_msl_m[1]"},
    {DrefLowWindAlt0 + 2, 1, "sim/weather/region/wind_altitude_msl_m[2]"},
    {DrefLowWindAlt0 + 3, 1, "sim/weather/region/wind_altitude_msl_m[3]"},
    {DrefLowWindSpeed0 + 0, 1, "sim/weather/region/wind_speed_msc[0]"},
    {DrefLowWindSpeed0 + 1, 1, "sim/weather/region/wind_speed_msc[1]"},
    {DrefLowWindSpeed0 + 2, 1, "sim/weather/region/wind_speed_msc[2]"},
    {DrefLowWindSpeed0 + 3, 1, "sim/weather/region/wind_speed_msc[3]"},
    {DrefLowWindDir0 + 0, 1, "sim/weather/region/wind_direction_degt[0]"},
    {DrefLowWindDir0 + 1, 1, "sim/weather/region/wind_direction_degt[1]"},
    {DrefLowWindDir0 + 2, 1, "sim/weather/region/wind_direction_degt[2]"},
    {DrefLowWindDir0 + 3, 1, "sim/weather/region/wind_direction_degt[3]"},

    // X-Plane 11 compatibility fallbacks
    {DrefXp11TempC,    1, "sim/weather/temperature_ambient_c"},
    {DrefXp11WindDir,  1, "sim/weather/wind_direction_degt"},
    {DrefXp11WindKts,  1, "sim/weather/wind_speed_kt"},
    {DrefXp11BaroInHg, 1, "sim/weather/barometer_sealevel_inhg"},
    {DrefXp11VisM,     1, "sim/weather/visibility_reported_m"}
};

float readLeFloat(const char* ptr) {
    quint32 raw = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(ptr));
    float val = 0.0f;
    std::memcpy(&val, &raw, sizeof(float));
    return val;
}

qint32 readLeInt32(const char* ptr) {
    return qFromLittleEndian<qint32>(reinterpret_cast<const uchar*>(ptr));
}

quint16 readLeUint16(const char* ptr) {
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(ptr));
}

void writeLeInt32(char* ptr, qint32 val) {
    qToLittleEndian<qint32>(val, reinterpret_cast<uchar*>(ptr));
}

bool validLatLon(double lat, double lon) {
    if (!std::isfinite(lat) || !std::isfinite(lon)) return false;
    if (std::abs(lat) > 90.0 || std::abs(lon) > 180.0) return false;
    if (std::abs(lat) < 1e-4 && std::abs(lon) < 1e-4) return false;
    return true;
}

// Hash buckets are finer than the scan grid, so neighbouring cells never share one.
constexpr double kRadarBucketsPerDeg = 90.0;

quint64 radarCellKey(int latBucket, int lonBucket) {
    return (static_cast<quint64>(static_cast<quint32>(latBucket)) << 32) | static_cast<quint32>(lonBucket);
}

int radarBucket(double deg) { return static_cast<int>(std::lround(deg * kRadarBucketsPerDeg)); }

} // namespace

QString toString(XPlaneLinkState state) {
    switch (state) {
        case XPlaneLinkState::Disconnected:  return tl("DISCONNECTED");
        case XPlaneLinkState::WaitingForSim: return tl("WAITING FOR X-PLANE");
        case XPlaneLinkState::Live:          return tl("LIVE");
    }
    return tl("DISCONNECTED");
}

QByteArray buildRrefRequestPacket(qint32 frequencyHz, qint32 index, const QByteArray& datarefPath) {
    QByteArray pkt(413, '\0');
    std::memcpy(pkt.data(), "RREF", 4);
    pkt[4] = '\0';
    writeLeInt32(pkt.data() + 5, frequencyHz);
    writeLeInt32(pkt.data() + 9, index);
    const int copyLen = std::min<int>(datarefPath.size(), 399);
    if (copyLen > 0) {
        std::memcpy(pkt.data() + 13, datarefPath.constData(), static_cast<size_t>(copyLen));
    }
    return pkt;
}

QByteArray buildRadrRequestPacket(int pointsPerFrame) {
    QByteArray pkt(15, '\0');
    std::memcpy(pkt.data(), "RADR", 4);
    pkt[4] = '\0';
    const QByteArray numStr = QByteArray::number(std::max(0, pointsPerFrame));
    const int copyLen = std::min<int>(numStr.size(), 9);
    std::memcpy(pkt.data() + 5, numStr.constData(), static_cast<size_t>(copyLen));
    return pkt;
}

bool parseRrefPacket(const QByteArray& datagram, QList<QPair<qint32, float>>& outValues) {
    outValues.clear();
    if (datagram.size() < 5 + 8 || std::memcmp(datagram.constData(), "RREF", 4) != 0) {
        return false;
    }
    const int payloadBytes = datagram.size() - 5;
    const int count = payloadBytes / 8;
    outValues.reserve(count);
    const char* p = datagram.constData() + 5;
    for (int i = 0; i < count; ++i) {
        const qint32 idx = readLeInt32(p + i * 8);
        const float val = readLeFloat(p + i * 8 + 4);
        if (std::isfinite(val)) {
            outValues.append({idx, val});
        }
    }
    return !outValues.isEmpty();
}

bool parseRadrPacket(const QByteArray& datagram, QList<XPlaneRadarCell>& outCells, qint64 nowEpochSec) {
    outCells.clear();
    if (datagram.size() < 5 + 13 || std::memcmp(datagram.constData(), "RADR", 4) != 0) {
        return false;
    }
    const int payload = datagram.size() - 5;
    const char* p = datagram.constData() + 5;
    const qint64 stamp = nowEpochSec > 0 ? nowEpochSec : QDateTime::currentSecsSinceEpoch();

    // Prefer X-Plane 12 24-byte layout: (float lon, float lat, float bases_m, float tops_m, float clouds_ratio, float precip_ratio)
    // Note: if payload is divisible by both 24 and 13/16, validate coordinate & ratio bounds on the first record.
    bool useXp12 = false;
    if (payload % 24 == 0) {
        const float lon0 = readLeFloat(p + 0);
        const float lat0 = readLeFloat(p + 4);
        const float clouds0 = readLeFloat(p + 16);
        const float precip0 = readLeFloat(p + 20);
        if (std::isfinite(lon0) && std::isfinite(lat0) &&
            std::abs(lat0) <= 90.0f && std::abs(lon0) <= 180.0f &&
            clouds0 >= -0.1f && clouds0 <= 2.0f &&
            precip0 >= -0.1f && precip0 <= 2.0f) {
            useXp12 = true;
        }
    }

    if (useXp12) {
        const int count = payload / 24;
        outCells.reserve(count);
        for (int i = 0; i < count; ++i) {
            const char* rec = p + i * 24;
            const double lon = readLeFloat(rec + 0);
            const double lat = readLeFloat(rec + 4);
            if (!validLatLon(lat, lon)) continue;
            const double basesM = std::max(0.0f, readLeFloat(rec + 8));
            const double topsM = std::max(0.0f, readLeFloat(rec + 12));
            const double clouds = std::clamp<double>(readLeFloat(rec + 16), 0.0, 1.0);
            const double precip = std::clamp<double>(readLeFloat(rec + 20), 0.0, 1.0);
            XPlaneRadarCell cell;
            cell.latitude = lat;
            cell.longitude = lon;
            cell.cloudBaseFt = basesM * kMetersToFeet;
            cell.cloudTopFt = topsM * kMetersToFeet;
            cell.cloudRatio = clouds;
            cell.precipRatio = precip;
            cell.updatedEpochSec = stamp;
            outCells.append(cell);
        }
        return true;
    }

    // X-Plane 11 13-byte layout: (float lon, float lat, uint8 storm_0_100, float storm_top_m)
    if (payload % 13 == 0) {
        const int count = payload / 13;
        outCells.reserve(count);
        for (int i = 0; i < count; ++i) {
            const char* rec = p + i * 13;
            const double lon = readLeFloat(rec + 0);
            const double lat = readLeFloat(rec + 4);
            if (!validLatLon(lat, lon)) continue;
            const auto stormPct = static_cast<quint8>(rec[8]);
            const double topM = std::max(0.0f, readLeFloat(rec + 9));
            XPlaneRadarCell cell;
            cell.latitude = lat;
            cell.longitude = lon;
            cell.precipRatio = std::clamp(stormPct / 100.0, 0.0, 1.0);
            cell.cloudRatio = cell.precipRatio > 0.02 ? std::min(1.0, cell.precipRatio * 1.25) : 0.0;
            cell.cloudTopFt = topM * kMetersToFeet;
            cell.updatedEpochSec = stamp;
            outCells.append(cell);
        }
        return true;
    }

    // Legacy 16-byte float layout: (float lon, float lat, float storm_0_100, float storm_top_m)
    if (payload % 16 == 0) {
        const int count = payload / 16;
        outCells.reserve(count);
        for (int i = 0; i < count; ++i) {
            const char* rec = p + i * 16;
            const double lon = readLeFloat(rec + 0);
            const double lat = readLeFloat(rec + 4);
            if (!validLatLon(lat, lon)) continue;
            const double stormPct = std::max(0.0f, readLeFloat(rec + 8));
            const double topM = std::max(0.0f, readLeFloat(rec + 12));
            XPlaneRadarCell cell;
            cell.latitude = lat;
            cell.longitude = lon;
            cell.precipRatio = std::clamp(stormPct > 1.0 ? stormPct / 100.0 : stormPct, 0.0, 1.0);
            cell.cloudRatio = cell.precipRatio > 0.02 ? std::min(1.0, cell.precipRatio * 1.25) : 0.0;
            cell.cloudTopFt = topM * kMetersToFeet;
            cell.updatedEpochSec = stamp;
            outCells.append(cell);
        }
        return true;
    }

    return false;
}

std::optional<XPlaneBeaconInfo> parseBecnPacket(const QByteArray& datagram, const QString& senderHost) {
    // BECN\0 (5) + uchar major (1) + uchar minor (1) + int32 host_id (4) + int32 version (4) + uint32 role (4) + uint16 port (2) + char name[]
    if (datagram.size() < 22 || std::memcmp(datagram.constData(), "BECN", 4) != 0) {
        return std::nullopt;
    }
    const char* p = datagram.constData();
    XPlaneBeaconInfo info;
    info.host = senderHost.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : senderHost.trimmed();
    info.xplaneVersion = readLeInt32(p + 11);
    info.port = readLeUint16(p + 19);
    if (info.port == 0) info.port = 49000;
    const int maxNameLen = std::min<int>(datagram.size() - 21, 500);
    info.computerName = QString::fromUtf8(p + 21, qstrnlen(p + 21, static_cast<size_t>(maxNameLen))).trimmed();
    return info;
}

// ---- XPlaneClient --------------------------------------------------------------------------

XPlaneClient::XPlaneClient(QObject* parent) : QObject(parent) {
    m_socket = new QUdpSocket(this);
    connect(m_socket, &QUdpSocket::readyRead, this, &XPlaneClient::onReadyRead);

    m_beaconSocket = new QUdpSocket(this);
    connect(m_beaconSocket, &QUdpSocket::readyRead, this, &XPlaneClient::onBeaconReadyRead);

    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setInterval(1000);
    connect(m_watchdogTimer, &QTimer::timeout, this, &XPlaneClient::onWatchdogTick);

    m_emitTimer = new QTimer(this);
    m_emitTimer->setInterval(200); // Smooth 5 Hz UI updates without flooding repaint
    connect(m_emitTimer, &QTimer::timeout, this, [this]() {
        if (m_stateDirty && m_state.valid) {
            m_stateDirty = false;
            emit aircraftStateUpdated(m_state);
        }
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (m_radarDirty && nowMs - m_lastRadarEmitMs >= kRadarEmitIntervalMs) {
            m_lastRadarEmitMs = nowMs;
            publishRadarCells();
        }
    });
}

XPlaneClient::~XPlaneClient() {
    disconnectFromSim();
}

void XPlaneClient::connectToSim(const QString& host, quint16 port) {
    if (m_linkState != XPlaneLinkState::Disconnected) {
        sendSubscriptions(false);
        m_socket->close();
    }

    m_host = host.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : host.trimmed();
    m_port = port > 0 ? port : 49000;

    QHostAddress parsed;
    if (parsed.setAddress(m_host)) {
        m_resolvedAddr = parsed;
    } else if (m_host.compare("localhost", Qt::CaseInsensitive) == 0) {
        m_resolvedAddr = QHostAddress::LocalHost;
    } else {
        const QHostInfo info = QHostInfo::fromName(m_host);
        m_resolvedAddr = !info.addresses().isEmpty() ? info.addresses().first() : QHostAddress::LocalHost;
    }

    m_socket->bind(QHostAddress::AnyIPv4, 0);
    if (m_beaconSocket && m_beaconSocket->state() != QAbstractSocket::BoundState) {
        if (m_beaconSocket->bind(QHostAddress::AnyIPv4, 49707,
                                 QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            m_beaconSocket->joinMulticastGroup(QHostAddress("239.255.1.1"));
        }
    }
    m_bumps.clear();
    m_probe.forgetPlace();
    m_state.bumpG.reset();
    m_engRunning.fill(false);
    m_type.fill('\0');
    m_state.simAircraft = {};
    m_state.engineRunning = false;
    m_hasXp12Temp = false;
    m_hasXp12Wind = false;
    m_hasXp12Qnh = false;
    // The clock and the weather setting of an earlier connection may have changed since
    m_state.weatherSource = -1;
    m_state.weatherFollowsSimTime = false;
    m_state.weatherTimeSourceKnown = false;
    m_state.simZuluSec = -1.0;
    m_state.simLocalSec = -1.0;
    m_state.simLocalDayOfYear = -1;
    m_lastPacketMs = 0;
    m_lastResubscribeMs = QDateTime::currentMSecsSinceEpoch();

    sendSubscriptions(true);
    m_watchdogTimer->start();
    m_emitTimer->start();
    setLinkState(XPlaneLinkState::WaitingForSim,
                 tl("WAITING FOR X-PLANE (%1:%2)...").arg(m_host).arg(m_port));
}

void XPlaneClient::disconnectFromSim() {
    m_watchdogTimer->stop();
    m_emitTimer->stop();
    if (m_linkState != XPlaneLinkState::Disconnected && m_socket->state() == QAbstractSocket::BoundState) {
        sendSubscriptions(false);
    }
    m_socket->close();
    if (m_beaconSocket) m_beaconSocket->close();
    m_engRunning.fill(false);
    m_state.engineRunning = false;
    m_stateDirty = false;
    m_radarDirty = false;
    setLinkState(XPlaneLinkState::Disconnected, tl("DISCONNECTED"));
}

void XPlaneClient::publishRadarCells() {
    const qint64 oldest = QDateTime::currentSecsSinceEpoch() - kRadarCellTtlSec;
    m_radarGrid.removeIf([oldest](QHash<quint64, XPlaneRadarCell>::iterator it) {
        return it.value().updatedEpochSec < oldest;
    });
    m_radarSnapshot = m_radarGrid.values();
    m_radarDirty = false;
    emit radarCellsUpdated(static_cast<int>(m_radarSnapshot.size()));
}

void XPlaneClient::clearRadarCells() {
    m_radarGrid.clear();
    publishRadarCells();
}

void XPlaneClient::sendSubscriptions(bool subscribe) {
    if (m_socket->state() != QAbstractSocket::BoundState) return;

    for (const auto& sub : kSubscriptions) {
        const QByteArray pkt = buildRrefRequestPacket(subscribe ? sub.freqHz : 0, sub.id, QByteArray(sub.path));
        m_socket->writeDatagram(pkt, m_resolvedAddr, m_port);
    }
    const QByteArray radrPkt = buildRadrRequestPacket(subscribe ? kDefaultRadrPointsPerFrame : 0);
    m_socket->writeDatagram(radrPkt, m_resolvedAddr, m_port);
}

void XPlaneClient::onReadyRead() {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 nowSec = nowMs / 1000;
    bool gotAnyValid = false;

    while (m_socket->hasPendingDatagrams()) {
        QByteArray dgram;
        dgram.resize(static_cast<int>(m_socket->pendingDatagramSize()));
        m_socket->readDatagram(dgram.data(), dgram.size());

        if (dgram.size() >= 5 && std::memcmp(dgram.constData(), "RREF", 4) == 0) {
            QList<QPair<qint32, float>> vals;
            if (parseRrefPacket(dgram, vals)) {
                for (const auto& kv : vals) {
                    applyDatarefValue(kv.first, kv.second);
                }
                if (validLatLon(m_state.latitude, m_state.longitude)) {
                    m_state.valid = true;
                    m_state.receivedAtUtc = QDateTime::currentDateTimeUtc();
                    m_stateDirty = true;
                }
                gotAnyValid = true;
            }
        } else if (dgram.size() >= 5 && std::memcmp(dgram.constData(), "RADR", 4) == 0) {
            QList<XPlaneRadarCell> cells;
            if (parseRadrPacket(dgram, cells, nowSec)) {
                if (!cells.isEmpty()) {
                    mergeRadarCells(cells);
                }
                gotAnyValid = true;
            }
        }
    }

    if (gotAnyValid) {
        m_lastPacketMs = nowMs;
        if (m_linkState != XPlaneLinkState::Live) {
            setLinkState(XPlaneLinkState::Live,
                         tl("LIVE - X-PLANE (%1:%2)").arg(m_host).arg(m_port));
        }
    }
}

void XPlaneClient::onBeaconReadyRead() {
    while (m_beaconSocket && m_beaconSocket->hasPendingDatagrams()) {
        QByteArray dgram;
        dgram.resize(static_cast<int>(m_beaconSocket->pendingDatagramSize()));
        QHostAddress sender;
        m_beaconSocket->readDatagram(dgram.data(), dgram.size(), &sender);
        QString senderIp = sender.toString();
        if (senderIp.startsWith("::ffff:")) senderIp = senderIp.mid(7);
        if (const auto info = parseBecnPacket(dgram, senderIp)) {
            emit beaconDiscovered(*info);
            // If currently waiting for localhost on default port and X-Plane advertises a custom port locally, adopt it.
            if (m_linkState == XPlaneLinkState::WaitingForSim &&
                (m_host == "127.0.0.1" || m_host.compare("localhost", Qt::CaseInsensitive) == 0) &&
                (sender.isLoopback() || senderIp == "127.0.0.1") && info->port != m_port) {
                m_port = info->port;
                sendSubscriptions(true);
            }
        }
    }
}

void XPlaneClient::onWatchdogTick() {
    if (m_linkState == XPlaneLinkState::Disconnected) return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    if (m_linkState == XPlaneLinkState::Live && m_lastPacketMs > 0 && (nowMs - m_lastPacketMs) > 4500) {
        m_probe.forgetPlace();
        setLinkState(XPlaneLinkState::WaitingForSim,
                     tl("SIGNAL LOST - RETRYING X-PLANE (%1:%2)...").arg(m_host).arg(m_port));
    }

    // Periodically refresh RREF + RADR subscriptions so starting/restarting X-Plane locks on seamlessly
    const qint64 resubIntervalMs = (m_linkState == XPlaneLinkState::Live) ? 15000 : 3500;
    if ((nowMs - m_lastResubscribeMs) >= resubIntervalMs) {
        m_lastResubscribeMs = nowMs;
        sendSubscriptions(true);
    }
}

void XPlaneClient::applyDatarefValue(qint32 id, float v) {
    switch (id) {
        case DrefLat:         m_state.latitude = v; break;
        case DrefLon:         m_state.longitude = v; break;
        case DrefElevM:       m_state.altitudeMslFt = v * kMetersToFeet; break;
        case DrefAglM:        m_state.altitudeAglFt = std::max(0.0, v * kMetersToFeet); break;
        case DrefGsMps:       m_state.groundSpeedKts = std::max(0.0, v * kMpsToKnots); break;
        case DrefIasKts:      m_state.iasKts = std::max(0.0, static_cast<double>(v)); break;
        case DrefTasMps:      m_state.tasKts = std::max(0.0, v * kMpsToKnots); break;
        case DrefTruePsi:     m_state.headingTrueDeg = geo::normalizeDeg(v); break;
        case DrefHpath:       m_state.trackTrueDeg = geo::normalizeDeg(v); break;
        case DrefPitch:       m_state.pitchDeg = v; break;
        case DrefRoll:        m_state.rollDeg = v; break;
        case DrefVsFpm:       m_state.verticalSpeedFpm = v; break;
        case DrefFuelTotalKg: m_state.fuelTotalLbs = std::max(0.0, v * kLbsPerKg); break;
        case DrefGrossWtKg:   m_state.grossWeightLbs = std::max(0.0, v * kLbsPerKg); break;
        case DrefEmptyKg:     m_state.simAircraft.emptyLbs = std::max(0, static_cast<int>(std::lround(v * kLbsPerKg))); break;
        case DrefMaxKg:       m_state.simAircraft.maxLbs = std::max(0, static_cast<int>(std::lround(v * kLbsPerKg))); break;
        case DrefType0: case DrefType0 + 1: case DrefType0 + 2: case DrefType3: {
            m_type[static_cast<size_t>(id - DrefType0)] = v > 32.0f && v < 127.0f ? static_cast<char>(v) : '\0';
            m_state.simAircraft.type = QString::fromLatin1(m_type.data(), qstrnlen(m_type.data(), m_type.size())).toUpper();
            break;
        }
        case DrefOnGround:
            m_state.onGround = (v > 0.5f);
            if (!m_state.simReplay) m_probe.ground(QDateTime::currentMSecsSinceEpoch(), m_state.onGround);
            m_state.touchdown = m_probe.reading();
            break;
        case DrefLocalVyMps:
            if (!m_state.simReplay) m_probe.verticalSpeed(v * kMetersToFeet * 60.0);
            break;
        case DrefParkBrake:   m_state.parkingBrakeSet = (v > 0.25f); break;
        case DrefEngRunning0:
        case DrefEngRunning1:
        case DrefEngRunning2:
        case DrefEngRunning3:
            m_engRunning[static_cast<size_t>(id - DrefEngRunning0)] = (v > 0.5f);
            m_state.engineRunning = m_engRunning[0] || m_engRunning[1] || m_engRunning[2] || m_engRunning[3];
            break;
        case DrefReplay:
            if (m_state.simReplay != (v > 0.5f)) m_probe.forgetPlace();
            m_state.simReplay = (v > 0.5f);
            break;
        case DrefPaused:      m_state.simPaused = (v > 0.5f); break;
        case DrefZuluSec:     m_state.simZuluSec = v; break;
        case DrefLocalSec:    m_state.simLocalSec = v; break;
        case DrefLocalDay:    m_state.simLocalDayOfYear = static_cast<int>(std::lround(v)); break;
        case DrefLoadFactor:
            if (m_state.onGround || m_state.simReplay) m_bumps.clear();
            else if (!m_state.simPaused) m_bumps.add(QDateTime::currentMSecsSinceEpoch(), v);
            m_state.bumpG = m_bumps.peakG();
            if (!m_state.simReplay) m_probe.loadFactor(QDateTime::currentMSecsSinceEpoch(), v);
            m_state.touchdown = m_probe.reading();
            break;
        case DrefXp12WxSource:     m_state.weatherSource = static_cast<int>(std::lround(v)); break;
        case DrefXp12WxTimeSource:
            m_state.weatherFollowsSimTime = (v > 0.5f);
            m_state.weatherTimeSourceKnown = true;
            break;
        case DrefSeaLevelTempC: m_state.seaLevelTempC = v; break;
        case DrefLowWindAlt0: case DrefLowWindAlt0 + 1: case DrefLowWindAlt0 + 2: case DrefLowWindAlt0 + 3:
            m_state.lowWindAltitudeMslFt[id - DrefLowWindAlt0] = v * kMetersToFeet;
            break;
        case DrefLowWindSpeed0: case DrefLowWindSpeed0 + 1: case DrefLowWindSpeed0 + 2: case DrefLowWindSpeed0 + 3:
            m_state.lowWindSpeedKts[id - DrefLowWindSpeed0] = std::max(0.0, v * kMpsToKnots);
            m_state.lowWindsKnown = true;
            break;
        case DrefLowWindDir0: case DrefLowWindDir0 + 1: case DrefLowWindDir0 + 2: case DrefLowWindDir0 + 3:
            m_state.lowWindDirTrueDeg[id - DrefLowWindDir0] = geo::normalizeDeg(v);
            break;

        // X-Plane 12 weather
        case DrefXp12TempC:
            m_hasXp12Temp = true;
            m_state.ambientTempC = v;
            break;
        case DrefXp12WindDir:
            m_hasXp12Wind = true;
            m_state.windDirTrueDeg = geo::normalizeDeg(v);
            break;
        case DrefXp12WindMps:
            m_hasXp12Wind = true;
            m_state.windSpeedKts = std::max(0.0, v * kMpsToKnots);
            break;
        case DrefXp12PrecipAcft:
            m_state.precipOnAircraftRatio = std::clamp<double>(v, 0.0, 1.0);
            break;
        case DrefFrameIce:
            m_state.icingRatio = std::clamp<double>(v, 0.0, 1.0);
            break;
        case DrefXp12QnhPa:
            if (v > 50000.0f) {
                m_hasXp12Qnh = true;
                m_state.qnhHpa = v / 100.0;
            }
            break;
        case DrefXp12VisSm:
            if (v >= 0.0f) m_state.visibilitySm = v;
            break;
        case DrefXp12RainPct:
            m_state.regionRainRatio = std::clamp<double>(v > 1.0f ? v / 100.0f : v, 0.0, 1.0);
            break;
        case DrefCloudBase0: m_state.cloudBaseMslFt[0] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudBase1: m_state.cloudBaseMslFt[1] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudBase2: m_state.cloudBaseMslFt[2] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudTop0:  m_state.cloudTopMslFt[0] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudTop1:  m_state.cloudTopMslFt[1] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudTop2:  m_state.cloudTopMslFt[2] = std::max(0.0, v * kMetersToFeet); break;
        case DrefCloudCov0:  m_state.cloudCoverageRatio[0] = std::clamp<double>(v > 1.0f ? v / 100.0f : v, 0.0, 1.0); break;
        case DrefCloudCov1:  m_state.cloudCoverageRatio[1] = std::clamp<double>(v > 1.0f ? v / 100.0f : v, 0.0, 1.0); break;
        case DrefCloudCov2:  m_state.cloudCoverageRatio[2] = std::clamp<double>(v > 1.0f ? v / 100.0f : v, 0.0, 1.0); break;

        // X-Plane 11 compatibility fallbacks
        case DrefXp11TempC:
            if (!m_hasXp12Temp) m_state.ambientTempC = v;
            break;
        case DrefXp11WindDir:
            if (!m_hasXp12Wind) m_state.windDirTrueDeg = geo::normalizeDeg(v);
            break;
        case DrefXp11WindKts:
            if (!m_hasXp12Wind) m_state.windSpeedKts = std::max(0.0, static_cast<double>(v));
            break;
        case DrefXp11BaroInHg:
            if (!m_hasXp12Qnh && v > 20.0f) m_state.qnhHpa = v * 33.8638866667;
            break;
        case DrefXp11VisM:
            if (v > 0.0f && m_state.visibilitySm <= 0.01) m_state.visibilitySm = v / 1609.344;
            break;
        default:
            break;
    }
}

void XPlaneClient::mergeRadarCells(const QList<XPlaneRadarCell>& incoming) {
    for (const auto& cell : incoming) {
        // The grid shifts as the aircraft moves: a new sample replaces every older one within half a cell.
        const double halfLat = kRadarCellDeg * 0.5;
        const double halfLon = halfLat / std::max(0.05, std::cos(geo::toRad(cell.latitude)));
        const int latB = radarBucket(cell.latitude);
        const int lonB = radarBucket(cell.longitude);
        const int lonReach = static_cast<int>(std::ceil(halfLon * kRadarBucketsPerDeg));
        for (int y = latB - 1; y <= latB + 1; ++y) {
            for (int x = lonB - lonReach; x <= lonB + lonReach; ++x) {
                const auto it = m_radarGrid.constFind(radarCellKey(y, x));
                if (it != m_radarGrid.constEnd() &&
                    std::abs(it->latitude - cell.latitude) < halfLat &&
                    std::abs(it->longitude - cell.longitude) < halfLon) {
                    m_radarGrid.erase(it);
                }
            }
        }
        // Clear sky is not stored.
        if (cell.cloudRatio >= 0.03 || cell.precipRatio >= 0.02) {
            m_radarGrid.insert(radarCellKey(latB, lonB), cell);
        }
    }
    m_radarDirty = true;
}

void XPlaneClient::setLinkState(XPlaneLinkState next, const QString& summary) {
    m_linkState = next;
    emit linkStateChanged(next, summary);
}

} // namespace apron
