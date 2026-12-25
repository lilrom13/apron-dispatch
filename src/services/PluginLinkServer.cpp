#include "PluginLinkServer.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <cmath>

namespace apron {
namespace {

constexpr int kPingIntervalMs = 10 * 1000;
constexpr qint64 kLinkTimeoutMs = 30 * 1000;

// Ensures plain ASCII characters so X-Plane's built-in bitmap font renders cleanly.
QString toPlainAscii(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (QChar ch : text) {
        const ushort u = ch.unicode();
        if (u >= 0x20 && u <= 0x7E) out.append(ch);
        else if (u == 0x00B0) continue; // degree sign omitted ("0 to -20 C")
        else if (u == 0x2013 || u == 0x2014) out.append('-');
        else if (u == 0x2192) out.append("->");
        else if (u >= 0x80) out.append(' ');
    }
    return out.simplified();
}

// The same, with accented letters kept as their plain letter: checklists are read and spoken
QString toSpokenAscii(const QString& text) {
    QString plain = text.normalized(QString::NormalizationForm_D);
    plain.removeIf([](QChar c) { return c.category() == QChar::Mark_NonSpacing; });
    return toPlainAscii(plain);
}

QByteArray jsonLine(const QJsonObject& obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

PluginLinkServer::PluginLinkServer(const QString& appVersion, QObject* parent)
    : QObject(parent),
      m_appVersion(appVersion),
      m_server(new QTcpServer(this)),
      m_heartbeat(new QTimer(this)) {
    connect(m_server, &QTcpServer::newConnection, this, &PluginLinkServer::onNewConnection);
    m_heartbeat->setInterval(kPingIntervalMs);
    connect(m_heartbeat, &QTimer::timeout, this, &PluginLinkServer::onHeartbeatTick);
}

bool PluginLinkServer::start(quint16 port, QString* errorOut) {
    if (m_server->isListening()) return true;
    if (!m_server->listen(QHostAddress::LocalHost, port)) {
        if (errorOut) *errorOut = m_server->errorString();
        return false;
    }
    return true;
}

void PluginLinkServer::stop() {
    dropClient();
    if (m_server->isListening()) m_server->close();
}

bool PluginLinkServer::isListening() const { return m_server->isListening(); }
quint16 PluginLinkServer::port() const { return m_server->serverPort(); }
bool PluginLinkServer::isPluginConnected() const { return m_client != nullptr && m_client->state() == QAbstractSocket::ConnectedState; }

QByteArray PluginLinkServer::encodeHello(const QString& appVersion) {
    return jsonLine({
        {"type", "hello"},
        {"protocol", kProtocolVersion},
        {"program", "ApronDispatch"},
        {"version", toPlainAscii(appVersion)}
    });
}

QByteArray PluginLinkServer::encodeStatus(WeatherWatchStatus status, const QDateTime& checkedUtc, const QString& missionCode) {
    return jsonLine({
        {"type", "status"},
        {"watch", toString(status)},
        {"checkedUtc", checkedUtc.isValid() ? checkedUtc.toUTC().toString(Qt::ISODate) : QString()},
        {"mission", toPlainAscii(missionCode)}
    });
}

QByteArray PluginLinkServer::encodeMissions(const QList<PluginMissionItem>& missions, const QString& selectedId) {
    QJsonArray items;
    // Cap payload comfortably below kMaxLineBytes (16 KB) even with large mission histories.
    qsizetype estBytes = 96;
    for (const PluginMissionItem& m : missions) {
        const QString id = toPlainAscii(m.id);
        const QString label = toPlainAscii(m.label);
        if (id.isEmpty()) continue;
        estBytes += id.size() + label.size() + 32;
        if (estBytes > kMaxLineBytes - 256) break;
        items.append(QJsonObject{{"id", id}, {"label", label}});
    }
    return jsonLine({
        {"type", "missions"},
        {"selectedId", toPlainAscii(selectedId)},
        {"items", items}
    });
}

QByteArray PluginLinkServer::encodeAircraftConfig(const PluginAircraftConfig& cfg) {
    QJsonArray stations;
    for (double kg : cfg.stationsKg) {
        stations.append(std::round(std::max(0.0, kg) * 10.0) / 10.0);
    }
    return jsonLine({
        {"type", "aircraft_config"},
        {"available", cfg.available},
        {"missionId", toPlainAscii(cfg.missionId)},
        {"missionCode", toPlainAscii(cfg.missionCode)},
        {"aircraft", toPlainAscii(cfg.aircraftLabel)},
        {"departureIcao", toPlainAscii(cfg.departureIcao)},
        {"hasDeparturePos", cfg.hasDeparturePos},
        {"departureLat", std::round(cfg.departureLat * 100000.0) / 100000.0},
        {"departureLon", std::round(cfg.departureLon * 100000.0) / 100000.0},
        {"departureParking", toPlainAscii(cfg.departureParking)},
        {"hasDepartureParkingPos", cfg.hasDepartureParkingPos},
        {"departureParkingLat", std::round(cfg.departureParkingLat * 1000000.0) / 1000000.0},
        {"departureParkingLon", std::round(cfg.departureParkingLon * 1000000.0) / 1000000.0},
        {"departureParkingHdg", std::round(cfg.departureParkingHdg * 10.0) / 10.0},
        {"departureUtc", toPlainAscii(cfg.departureUtc)},
        {"arrivalIcao", toPlainAscii(cfg.arrivalIcao)},
        {"hasArrivalPos", cfg.hasArrivalPos},
        {"arrivalLat", std::round(cfg.arrivalLat * 1000000.0) / 1000000.0},
        {"arrivalLon", std::round(cfg.arrivalLon * 1000000.0) / 1000000.0},
        {"arrivalParking", toPlainAscii(cfg.arrivalParking)},
        {"hasArrivalParkingPos", cfg.hasArrivalParkingPos},
        {"arrivalParkingLat", std::round(cfg.arrivalParkingLat * 1000000.0) / 1000000.0},
        {"arrivalParkingLon", std::round(cfg.arrivalParkingLon * 1000000.0) / 1000000.0},
        {"arrivalParkingHdg", std::round(cfg.arrivalParkingHdg * 10.0) / 10.0},
        {"missionStarted", cfg.missionStarted},
        {"missionCompleted", cfg.missionCompleted},
        {"bowKg", std::round(std::max(0.0, cfg.bowKg) * 10.0) / 10.0},
        {"payloadKg", std::round(std::max(0.0, cfg.payloadKg) * 10.0) / 10.0},
        {"fuelKg", std::round(std::max(0.0, cfg.fuelKg) * 10.0) / 10.0},
        {"fuelLbs", std::max(0, cfg.fuelLbs)},
        {"paxCount", std::max(0, cfg.paxCount)},
        {"baggageKg", std::max(0, cfg.baggageKg)},
        {"cargoKg", std::max(0, cfg.cargoKg)},
        {"plannedCruiseAltFt", std::max(0, cfg.plannedCruiseAltFt)},
        {"alternateIcao", toPlainAscii(cfg.alternateIcao)},
        {"loadsInPounds", cfg.loadsInPounds},
        {"weightsInKilograms", cfg.weightsInKilograms},
        {"hasCg", cfg.hasCg},
        {"cgArmIn", std::round(cfg.cgArmIn * 100.0) / 100.0},
        {"cgEnvelopePct", std::round(cfg.cgEnvelopePct * 10.0) / 10.0},
        {"cgShiftM", std::round(cfg.cgShiftM * 10000.0) / 10000.0},
        {"stationsKg", stations}
    });
}

QByteArray PluginLinkServer::encodeChecklists(const QList<Checklist>& normal, const QList<Checklist>& emergencies) {
    QByteArray out = jsonLine({{"type", "checklists_clear"}});
    for (const bool emergency : {false, true}) {
        for (const Checklist& list : emergency ? emergencies : normal) {
            QJsonArray lines;
            for (const ChecklistItem& item : list.items) {
                lines.append(toSpokenAscii(item.text));
                lines.append(toSpokenAscii(item.answer));
            }
            const QByteArray line = jsonLine({{"type", "checklist"}, {"emergency", emergency}, {"title", toSpokenAscii(list.title)}, {"lines", lines}});
            // the plugin would drop a longer one; none is better than one with items missing
            if (line.size() <= kMaxLineBytes) out += line;
        }
    }
    return out;
}

void PluginLinkServer::setChecklists(const QList<Checklist>& normal, const QList<Checklist>& emergencies) {
    const QByteArray lines = encodeChecklists(normal, emergencies);
    if (lines == m_checklists) return;
    m_checklists = lines;
    if (isPluginConnected()) writeLine(m_checklists);
}

QByteArray PluginLinkServer::encodeFlightLines(const QString& missionId, const QStringList& lines) {
    QJsonArray texts;
    for (const QString& line : lines) texts.append(toPlainAscii(line));
    return jsonLine({{"type", "flight_info"}, {"missionId", toPlainAscii(missionId)}, {"lines", texts}});
}

QByteArray PluginLinkServer::encodeFlightPlan(const QString& missionId, bool ok, const QString& name, const QString& plan, const QString& message) {
    QJsonArray lines;
    for (const QString& line : plan.split('\n', Qt::SkipEmptyParts)) lines.append(toPlainAscii(line));
    QJsonObject o{{"type", "flight_plan"}, {"id", toPlainAscii(missionId)}, {"ok", ok}, {"name", toPlainAscii(name)},
                  {"message", toPlainAscii(message)}, {"lines", lines}};
    if (jsonLine(o).size() > kMaxLineBytes - 256) { // the plugin would drop it without a word
        o["ok"] = false;
        o["lines"] = QJsonArray();
        o["message"] = "The route has too many points.";
    }
    return jsonLine(o);
}

QByteArray PluginLinkServer::encodeMissionStarted(const QString& missionId, bool ok, const QString& message) {
    return jsonLine({
        {"type", "mission_started"},
        {"id", toPlainAscii(missionId)},
        {"ok", ok},
        {"message", toPlainAscii(message)}
    });
}

QByteArray PluginLinkServer::encodeMissionCompleted(const QString& missionId, const QString& message) {
    return jsonLine({
        {"type", "mission_completed"},
        {"id", toPlainAscii(missionId)},
        {"message", toPlainAscii(message)}
    });
}

QByteArray PluginLinkServer::encodeAlert(const WatchAlert& alert, bool forceSilent, const QDateTime& nowUtc) {
    QJsonArray lines;
    for (const QString& l : alert.lines) lines.append(toPlainAscii(l));
    return jsonLine({
        {"type", "alert"},
        {"id", toPlainAscii(alert.id)},
        {"revision", alert.revision},
        {"level", toString(alert.level)},
        {"sound", forceSilent ? false : alert.sound},
        {"voice", forceSilent ? false : alert.voiceAllowed},
        {"kind", toString(alert.kind)},
        {"title", toPlainAscii(alert.title)},
        {"lines", lines},
        {"note", toPlainAscii(alert.note)},
        {"confidence", toString(alert.confidence)},
        {"distanceNm", static_cast<int>(std::lround(std::max(0.0, alert.distanceNm)))},
        {"reachedUtc", alert.reachedUtc.isValid() ? alert.reachedUtc.toUTC().toString(Qt::ISODate) : QString()},
        {"nowUtc", nowUtc.isValid() ? nowUtc.toUTC().toString(Qt::ISODate) : QString()},
        {"acknowledged", alert.acknowledged}
    });
}

QByteArray PluginLinkServer::encodeClear(const QString& id, const QString& reason) {
    return jsonLine({
        {"type", "clear"},
        {"id", toPlainAscii(id)},
        {"reason", toPlainAscii(reason)}
    });
}

QByteArray PluginLinkServer::encodePing() {
    return jsonLine({{"type", "ping"}});
}

void PluginLinkServer::setCurrentState(WeatherWatchStatus status, const QDateTime& checkedUtc,
                                       const QString& missionCode, const QList<WatchAlert>& openAlerts) {
    const bool statusChanged = (m_status != status || m_checkedUtc != checkedUtc || m_missionCode != missionCode);
    m_status = status;
    m_checkedUtc = checkedUtc;
    m_missionCode = missionCode;
    m_openAlerts = openAlerts;
    if (statusChanged && isPluginConnected()) {
        writeLine(encodeStatus(m_status, m_checkedUtc, m_missionCode));
    }
}

void PluginLinkServer::setMissionList(const QList<PluginMissionItem>& missions, const QString& selectedId) {
    const bool sameSelection = (m_selectedMissionId == selectedId);
    bool sameItems = (m_missions.size() == missions.size());
    for (qsizetype i = 0; sameItems && i < missions.size(); ++i) {
        if (m_missions[i].id != missions[i].id || m_missions[i].label != missions[i].label) {
            sameItems = false;
        }
    }
    if (sameSelection && sameItems) return;
    m_missions = missions;
    m_selectedMissionId = selectedId;
    if (isPluginConnected()) {
        writeLine(encodeMissions(m_missions, m_selectedMissionId));
    }
}

void PluginLinkServer::setAircraftConfig(const PluginAircraftConfig& config) {
    m_aircraftConfig = config;
    if (isPluginConnected()) {
        writeLine(encodeAircraftConfig(m_aircraftConfig));
    }
}

void PluginLinkServer::sendStatus(WeatherWatchStatus status, const QDateTime& checkedUtc, const QString& missionCode) {
    m_status = status;
    m_checkedUtc = checkedUtc;
    m_missionCode = missionCode;
    writeLine(encodeStatus(status, checkedUtc, missionCode));
}

void PluginLinkServer::sendFlightLines(const QString& missionId, const QStringList& lines) {
    const QByteArray message = encodeFlightLines(missionId, lines);
    if (!isPluginConnected() || message == m_flightLines) return;
    m_flightLines = message;
    writeLine(message);
}

void PluginLinkServer::sendFlightPlan(const QString& missionId, bool ok, const QString& name, const QString& plan, const QString& message) {
    writeLine(encodeFlightPlan(missionId, ok, name, plan, message));
}

void PluginLinkServer::sendMissionStarted(const QString& missionId, bool ok, const QString& message) {
    if (ok && m_aircraftConfig.missionId == missionId) {
        m_aircraftConfig.missionStarted = true;
    }
    writeLine(encodeMissionStarted(missionId, ok, message));
}

void PluginLinkServer::sendMissionCompleted(const QString& missionId, const QString& message) {
    if (m_aircraftConfig.missionId == missionId) {
        m_aircraftConfig.missionCompleted = true;
    }
    writeLine(encodeMissionCompleted(missionId, message));
}

void PluginLinkServer::sendAlert(const WatchAlert& alert, bool forceSilent) {
    // Keep m_openAlerts synchronized for reconnect replay
    bool replaced = false;
    for (WatchAlert& existing : m_openAlerts) {
        if (existing.id == alert.id) {
            existing = alert;
            replaced = true;
            break;
        }
    }
    if (!replaced && alert.isOpen()) m_openAlerts << alert;
    writeLine(encodeAlert(alert, forceSilent, alertNowUtc()));
}

void PluginLinkServer::sendClear(const QString& id, const QString& reason) {
    m_openAlerts.erase(std::remove_if(m_openAlerts.begin(), m_openAlerts.end(),
                                      [&](const WatchAlert& a) { return a.id == id; }),
                       m_openAlerts.end());
    writeLine(encodeClear(id, reason));
}

void PluginLinkServer::onNewConnection() {
    while (QTcpSocket* sock = m_server->nextPendingConnection()) {
        if (!sock->peerAddress().isLoopback()) {
            sock->abort();
            sock->deleteLater();
            continue;
        }
        // Only one plugin connection at a time; a fresh connect replaces any previous one
        if (m_client) dropClient();

        m_client = sock;
        m_buffer.clear();
        m_pluginVersion.clear();
        m_lastRxMs = QDateTime::currentMSecsSinceEpoch();
        connect(m_client, &QTcpSocket::readyRead, this, &PluginLinkServer::onClientReadyRead);
        connect(m_client, &QTcpSocket::disconnected, this, &PluginLinkServer::onClientDisconnected);
        m_heartbeat->start();

        // Handshake + immediate replay of status, mission list, aircraft config, and open alerts (sound = false)
        m_flightLines.clear(); // this plugin has none yet
        writeLine(encodeHello(m_appVersion));
        writeLine(encodeStatus(m_status, m_checkedUtc, m_missionCode));
        writeLine(encodeMissions(m_missions, m_selectedMissionId));
        writeLine(encodeAircraftConfig(m_aircraftConfig));
        writeLine(m_checklists);
        for (const WatchAlert& a : std::as_const(m_openAlerts)) {
            if (a.isOpen()) writeLine(encodeAlert(a, true, alertNowUtc()));
        }
    }
}

void PluginLinkServer::onClientReadyRead() {
    if (!m_client) return;
    m_lastRxMs = QDateTime::currentMSecsSinceEpoch();
    m_buffer.append(m_client->read(kMaxLineBytes + 1));

    while (true) {
        const qsizetype nl = m_buffer.indexOf('\n');
        if (nl < 0) {
            if (m_buffer.size() > kMaxLineBytes) {
                dropClient();
            }
            return;
        }
        if (nl > kMaxLineBytes) {
            dropClient();
            return;
        }
        const QByteArray line = m_buffer.left(nl).trimmed();
        m_buffer.remove(0, nl + 1);
        if (!line.isEmpty()) handleLine(line);
        if (!m_client) return;
    }
}

void PluginLinkServer::handleLine(const QByteArray& line) {
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) return;
    const QJsonObject obj = doc.object();
    const QString type = obj.value("type").toString();

    if (type == "hello") {
        const int proto = obj.value("protocol").toInt(0);
        m_pluginVersion = obj.value("version").toString();
        if (m_pluginVersion.isEmpty()) m_pluginVersion = obj.value("plugin").toString();
        if (proto != kProtocolVersion) {
            emit protocolMismatch(proto);
        }
        emit pluginConnected(m_pluginVersion);
    } else if (type == "ack") {
        const QString id = obj.value("id").toString();
        const int rev = obj.value("revision").toInt(0);
        if (!id.isEmpty()) emit alertAcknowledged(id, rev);
    } else if (type == "select_mission") {
        const QString id = obj.value("id").toString();
        if (!id.isEmpty()) emit missionSelectionRequested(id);
    } else if (type == "start_mission") {
        const QString id = obj.value("id").toString();
        const bool acftCfg = obj.value("aircraftConfigured").toBool(false);
        const QString apt = obj.value("airport").toString();
        const QString simUtc = obj.value("simUtc").toString();
        if (!id.isEmpty()) emit missionStartRequested(id, acftCfg, apt, simUtc);
    } else if (type == "end_mission") {
        const QString id = obj.value("id").toString();
        if (!id.isEmpty()) emit missionEndRequested(id);
    } else if (type == "abort_mission") {
        const QString id = obj.value("id").toString();
        if (!id.isEmpty()) emit missionAbortRequested(id);
    } else if (type == "complete_mission") {
        const QString id = obj.value("id").toString();
        if (!id.isEmpty()) emit missionCompleteRequested(id);
    } else if (type == "request_flight_plan") {
        const QString id = obj.value("id").toString();
        if (!id.isEmpty()) emit flightPlanRequested(id);
    } else if (type == "ping") {
        // Silence timer already refreshed in onClientReadyRead
    }
    // Unknown types and unknown fields are silently ignored per spec.
}

void PluginLinkServer::onHeartbeatTick() {
    if (!m_client) {
        m_heartbeat->stop();
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastRxMs >= kLinkTimeoutMs) {
        dropClient();
        return;
    }
    writeLine(encodePing());
}

void PluginLinkServer::onClientDisconnected() {
    if (!m_client) return;
    m_client->deleteLater();
    m_client = nullptr;
    m_buffer.clear();
    m_pluginVersion.clear();
    m_heartbeat->stop();
    emit pluginDisconnected();
}

void PluginLinkServer::dropClient() {
    if (!m_client) return;
    QTcpSocket* old = m_client;
    m_client = nullptr;
    m_buffer.clear();
    m_pluginVersion.clear();
    m_heartbeat->stop();
    old->disconnect(this);
    old->abort();
    old->deleteLater();
    emit pluginDisconnected();
}

void PluginLinkServer::writeLine(const QByteArray& line) {
    if (!isPluginConnected()) return;
    m_client->write(line);
}

} // namespace apron
