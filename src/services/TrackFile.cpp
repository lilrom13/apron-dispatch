#include "TrackFile.h"
#include "domain/AviationCalc.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
constexpr auto kFormat = "apron-track";
constexpr auto kLiveFormat = "apron-live-flight";
constexpr qint64 kMaxBytes = 8 * 1024 * 1024;

double rounded(double v, double factor) { return std::round(v * factor) / factor; }

QJsonArray columns() { return {"utc", "lat", "lon", "altitudeFt", "groundSpeedKt", "windFrom", "windKt", "rain", "fuelLb"}; }

QJsonArray toArray(const QList<TrackPoint>& track) {
    QJsonArray points;
    for (const TrackPoint& p : track) {
        points.append(QJsonArray{p.epochSec, rounded(p.latitude, 1e5), rounded(p.longitude, 1e5), rounded(p.altitudeMslFt, 1),
                                 rounded(p.groundSpeedKts, 1), rounded(p.windDirDeg, 1), rounded(p.windSpeedKts, 1), rounded(p.precipRatio, 100),
                                 rounded(p.fuelLbs, 1)});
    }
    return points;
}

QList<TrackPoint> fromArray(const QJsonArray& points) {
    QList<TrackPoint> out;
    for (const QJsonValue& v : points) {
        const QJsonArray a = v.toArray();
        TrackPoint p;
        p.epochSec = a.at(0).toInteger();
        p.latitude = a.at(1).toDouble();
        p.longitude = a.at(2).toDouble();
        p.altitudeMslFt = a.at(3).toDouble();
        p.groundSpeedKts = a.at(4).toDouble();
        p.windDirDeg = a.at(5).toDouble();
        p.windSpeedKts = a.at(6).toDouble();
        p.precipRatio = a.at(7).toDouble();
        const double fuel = a.at(8).toDouble(-1.0); // not in files of older versions
        p.fuelLbs = fuel >= 0.0 && fuel < 1e6 ? fuel : -1.0;
        const bool usable = p.epochSec > 0 && p.epochSec < 32503680000LL && std::abs(p.latitude) <= 90.0 && std::abs(p.longitude) <= 180.0 &&
                            std::abs(p.altitudeMslFt) < 1e6 && p.groundSpeedKts >= 0.0 && p.groundSpeedKts < 1e5;
        if (usable) out << p;
    }
    std::stable_sort(out.begin(), out.end(), [](const TrackPoint& a, const TrackPoint& b) { return a.epochSec < b.epochSec; });
    return out;
}

QJsonObject toJson(const FlightMoment& m) {
    return {{"utc", m.epochSec}, {"simSec", rounded(m.simZuluSec, 1)}, {"iasKt", rounded(m.iasKts, 10)},
            {"groundSpeedKt", rounded(m.groundSpeedKts, 10)}, {"heading", rounded(m.headingTrueDeg, 10)},
            {"pitch", rounded(m.pitchDeg, 10)}, {"roll", rounded(m.rollDeg, 10)}, {"fuelLb", rounded(m.fuelLbs, 1)},
            {"weightLb", rounded(m.weightLbs, 1)}, {"windFrom", rounded(m.windDirDeg, 1)}, {"windKt", rounded(m.windKts, 10)}};
}

QJsonObject toJson(const FlightLog& log) {
    QJsonObject o{{"rateFpm", rounded(log.touchdown.rateFpm, 1)}, {"peakG", rounded(log.touchdown.peakG, 100)},
                  {"contacts", log.touchdown.contacts}, {"iasAt50Ft", rounded(log.iasAt50FtKts, 10)},
                  {"landingEstimated", log.landingEstimated}, {"maxBumpG", rounded(log.maxBumpG, 100)},
                  {"maxIcing", rounded(log.maxIcing, 100)}};
    const std::pair<const char*, const FlightMoment&> moments[] = {
        {"offBlock", log.offBlock}, {"takeoff", log.takeoff}, {"landing", log.landing}, {"onBlock", log.onBlock}};
    for (const auto& [name, moment] : moments) {
        if (moment.known()) o[QLatin1String(name)] = toJson(moment);
    }
    return o;
}

FlightLog logFromJson(const QJsonObject& o) {
    const auto number = [](const QJsonObject& from, const char* key, double low, double high, double missing = 0.0) {
        const double v = from.value(QLatin1String(key)).toDouble(missing);
        return v >= low && v <= high ? v : missing;
    };
    const auto moment = [&](const char* name) {
        const QJsonObject m = o.value(QLatin1String(name)).toObject();
        FlightMoment out;
        out.epochSec = static_cast<qint64>(number(m, "utc", 0, 32503680000.0));
        out.simZuluSec = number(m, "simSec", 0, 86400, -1.0);
        out.iasKts = number(m, "iasKt", 0, 1500);
        out.groundSpeedKts = number(m, "groundSpeedKt", 0, 3000);
        out.headingTrueDeg = number(m, "heading", 0, 360);
        out.pitchDeg = number(m, "pitch", -90, 90);
        out.rollDeg = number(m, "roll", -180, 180);
        out.fuelLbs = number(m, "fuelLb", 0, 1e6);
        out.weightLbs = number(m, "weightLb", 0, 1e7);
        out.windDirDeg = number(m, "windFrom", 0, 360);
        out.windKts = number(m, "windKt", 0, 400);
        return out;
    };
    FlightLog log;
    log.offBlock = moment("offBlock");
    log.takeoff = moment("takeoff");
    log.landing = moment("landing");
    log.onBlock = moment("onBlock");
    log.touchdown.rateFpm = number(o, "rateFpm", 0, 20000);
    log.touchdown.peakG = number(o, "peakG", -50, 50);
    log.touchdown.contacts = static_cast<int>(number(o, "contacts", 0, 1000));
    log.touchdown.serial = log.touchdown.contacts > 0 ? 1 : 0;
    log.iasAt50FtKts = number(o, "iasAt50Ft", 0, 1500);
    log.landingEstimated = o.value("landingEstimated").toBool();
    log.maxBumpG = number(o, "maxBumpG", 0, 50);
    log.maxIcing = number(o, "maxIcing", 0, 1);
    return log;
}

bool writeJson(const QString& path, const QJsonObject& root, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit()) return true;
    if (error) *error = f.errorString();
    return false;
}

QByteArray readLimited(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.size() <= kMaxBytes ? f.readAll() : QByteArray();
}

QJsonObject watchStateToJson(const WeatherWatchState& ws) {
    QJsonArray alerts;
    for (const WatchAlert& a : ws.alerts) {
        if (a.lifecycle == WatchAlertLifecycle::Candidate) continue;
        QJsonArray lines;
        for (const QString& l : a.lines) lines.append(l);
        alerts.append(QJsonObject{
            {"id", a.id}, {"revision", a.revision}, {"lifecycle", toString(a.lifecycle)},
            {"level", toString(a.level)}, {"confidence", toString(a.confidence)}, {"kind", toString(a.kind)},
            {"title", a.title}, {"lines", lines}, {"note", a.note}, {"distanceNm", rounded(a.distanceNm, 10)},
            {"reachedUtc", a.reachedUtc.isValid() ? a.reachedUtc.toUTC().toString(Qt::ISODate) : QString()},
            {"acknowledged", a.acknowledged}, {"repeatSent", a.repeatSent},
            {"clearCount", a.clearCount}, {"clearReason", a.clearReason},
            {"clearedUtc", a.clearedUtc.isValid() ? a.clearedUtc.toUTC().toString(Qt::ISODate) : QString()},
            {"fromNm", rounded(a.fromNm, 10)}, {"toNm", rounded(a.toNm, 10)},
            {"baseFt", a.baseFt}, {"topFt", a.topFt}, {"airportIcao", a.airportIcao}, {"peakValue", rounded(a.peakValue, 100)},
            {"announcedLengthNm", rounded(a.announcedLengthNm, 10)}, {"endNotSeen", a.endNotSeen}
        });
    }
    return QJsonObject{
        {"missionId", ws.missionId},
        {"status", toString(ws.status)},
        {"lastCheckedUtc", ws.lastCheckedUtc.isValid() ? ws.lastCheckedUtc.toUTC().toString(Qt::ISODate) : QString()},
        {"lastForecastKey", ws.lastForecastKey},
        {"nextAlertSeq", ws.nextAlertSeq},
        {"alerts", alerts}
    };
}

WeatherWatchState watchStateFromJson(const QJsonObject& obj) {
    WeatherWatchState ws;
    if (obj.isEmpty()) return ws;
    ws.missionId = obj.value("missionId").toString();
    ws.status = watchStatusFromString(obj.value("status").toString());
    ws.lastCheckedUtc = parseUtcDateTime(obj.value("lastCheckedUtc").toString());
    ws.lastForecastKey = obj.value("lastForecastKey").toString();
    ws.nextAlertSeq = std::max(1, obj.value("nextAlertSeq").toInt(1));
    for (const QJsonValue& v : obj.value("alerts").toArray()) {
        const QJsonObject o = v.toObject();
        WatchAlert a;
        a.id = o.value("id").toString();
        if (a.id.isEmpty()) continue;
        a.revision = std::max(1, o.value("revision").toInt(1));
        a.lifecycle = watchLifecycleFromString(o.value("lifecycle").toString());
        a.level = watchLevelFromString(o.value("level").toString());
        a.confidence = watchConfidenceFromString(o.value("confidence").toString());
        a.kind = watchKindFromString(o.value("kind").toString());
        a.title = o.value("title").toString();
        for (const QJsonValue& l : o.value("lines").toArray()) a.lines << l.toString();
        a.note = o.value("note").toString();
        a.distanceNm = o.value("distanceNm").toDouble();
        a.reachedUtc = parseUtcDateTime(o.value("reachedUtc").toString());
        a.acknowledged = o.value("acknowledged").toBool();
        a.repeatSent = o.value("repeatSent").toBool();
        a.clearCount = o.value("clearCount").toInt();
        a.clearReason = o.value("clearReason").toString();
        a.clearedUtc = parseUtcDateTime(o.value("clearedUtc").toString());
        a.fromNm = o.value("fromNm").toDouble();
        a.toNm = o.value("toNm").toDouble();
        a.baseFt = o.value("baseFt").toInt();
        a.topFt = o.value("topFt").toInt();
        a.airportIcao = o.value("airportIcao").toString();
        a.peakValue = o.value("peakValue").toDouble();
        a.announcedLengthNm = o.value("announcedLengthNm").toDouble(std::max(0.0, a.toNm - a.fromNm));
        a.endNotSeen = o.value("endNotSeen").toBool();
        ws.alerts << a;
    }
    return ws;
}
} // namespace

bool saveTrackFile(const QString& path, const QList<TrackPoint>& track, QString* error, const FlightLog& log) {
    QJsonObject root{{"format", kFormat}, {"version", 1}, {"columns", columns()}, {"points", toArray(track)}};
    if (log.known()) root["flight"] = toJson(log);
    return writeJson(path, root, error);
}

QList<TrackPoint> parseTrack(const QByteArray& json) {
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value("format").toString() != kFormat || root.value("version").toInt() != 1) return {};
    return fromArray(root.value("points").toArray());
}

QList<TrackPoint> loadTrackFile(const QString& path) { return parseTrack(readLimited(path)); }

FlightLog parseFlightLog(const QByteArray& json) {
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value("format").toString() != kFormat || root.value("version").toInt() != 1) return {};
    return logFromJson(root.value("flight").toObject());
}

FlightLog loadFlightLog(const QString& path) { return parseFlightLog(readLimited(path)); }

bool saveLiveRecording(const QString& path, const LiveRecording& r, QString* error) {
    const LiveFlightMilestones& ms = r.milestones;
    return writeJson(path, {{"format", kLiveFormat}, {"version", 1}, {"savedUtc", r.savedUtc.toUTC().toString(Qt::ISODate)},
                            {"missionId", ms.missionId}, {"airborneSeen", ms.airborneSeen},
                            {"offBlockUtc", ms.offBlockUtc}, {"takeoffUtc", ms.takeoffUtc},
                            {"landingUtc", ms.landingUtc}, {"onBlockUtc", ms.onBlockUtc},
                            {"fuelOutLbs", ms.fuelOutLbs}, {"fuelInLbs", ms.fuelInLbs}, {"landings", ms.landings},
                            {"columns", columns()}, {"points", toArray(r.track)},
                            {"weatherWatch", watchStateToJson(r.weatherWatch)}, {"flight", toJson(r.log)}}, error);
}

std::optional<LiveRecording> loadLiveRecording(const QString& path) {
    const QJsonObject root = QJsonDocument::fromJson(readLimited(path)).object();
    if (root.value("format").toString() != kLiveFormat || root.value("version").toInt() != 1) return std::nullopt;
    const auto time = [&root](const char* key) {
        const QString text = root.value(QLatin1String(key)).toString();
        return parseUtcDateTime(text).isValid() ? text : QString();
    };
    const auto count = [&root](const char* key, int highest) { return std::clamp(root.value(QLatin1String(key)).toInt(), 0, highest); };
    LiveRecording r;
    r.savedUtc = parseUtcDateTime(root.value("savedUtc").toString());
    r.milestones.missionId = root.value("missionId").toString();
    r.milestones.airborneSeen = root.value("airborneSeen").toBool();
    r.milestones.offBlockUtc = time("offBlockUtc");
    r.milestones.takeoffUtc = time("takeoffUtc");
    r.milestones.landingUtc = time("landingUtc");
    r.milestones.onBlockUtc = time("onBlockUtc");
    r.milestones.fuelOutLbs = count("fuelOutLbs", 1000000);
    r.milestones.fuelInLbs = count("fuelInLbs", 1000000);
    r.milestones.landings = count("landings", 1000);
    r.track = fromArray(root.value("points").toArray());
    r.weatherWatch = watchStateFromJson(root.value("weatherWatch").toObject());
    r.log = logFromJson(root.value("flight").toObject());
    if (!r.savedUtc.isValid() || r.milestones.missionId.isEmpty() ||
        (!r.milestones.hasAnyMilestone() && r.weatherWatch.alerts.isEmpty())) return std::nullopt;
    return r;
}

} // namespace apron
