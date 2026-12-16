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

QJsonArray columns() { return {"utc", "lat", "lon", "altitudeFt", "groundSpeedKt", "windFrom", "windKt", "rain"}; }

QJsonArray toArray(const QList<TrackPoint>& track) {
    QJsonArray points;
    for (const TrackPoint& p : track) {
        points.append(QJsonArray{p.epochSec, rounded(p.latitude, 1e5), rounded(p.longitude, 1e5), rounded(p.altitudeMslFt, 1),
                                 rounded(p.groundSpeedKts, 1), rounded(p.windDirDeg, 1), rounded(p.windSpeedKts, 1), rounded(p.precipRatio, 100)});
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
        const bool usable = p.epochSec > 0 && p.epochSec < 32503680000LL && std::abs(p.latitude) <= 90.0 && std::abs(p.longitude) <= 180.0 &&
                            std::abs(p.altitudeMslFt) < 1e6 && p.groundSpeedKts >= 0.0 && p.groundSpeedKts < 1e5;
        if (usable) out << p;
    }
    std::stable_sort(out.begin(), out.end(), [](const TrackPoint& a, const TrackPoint& b) { return a.epochSec < b.epochSec; });
    return out;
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
} // namespace

bool saveTrackFile(const QString& path, const QList<TrackPoint>& track, QString* error) {
    return writeJson(path, {{"format", kFormat}, {"version", 1}, {"columns", columns()}, {"points", toArray(track)}}, error);
}

QList<TrackPoint> parseTrack(const QByteArray& json) {
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value("format").toString() != kFormat || root.value("version").toInt() != 1) return {};
    return fromArray(root.value("points").toArray());
}

QList<TrackPoint> loadTrackFile(const QString& path) { return parseTrack(readLimited(path)); }

bool saveLiveRecording(const QString& path, const LiveRecording& r, QString* error) {
    const LiveFlightMilestones& ms = r.milestones;
    return writeJson(path, {{"format", kLiveFormat}, {"version", 1}, {"savedUtc", r.savedUtc.toUTC().toString(Qt::ISODate)},
                            {"missionId", ms.missionId}, {"airborneSeen", ms.airborneSeen},
                            {"offBlockUtc", ms.offBlockUtc}, {"takeoffUtc", ms.takeoffUtc},
                            {"landingUtc", ms.landingUtc}, {"onBlockUtc", ms.onBlockUtc},
                            {"fuelOutLbs", ms.fuelOutLbs}, {"fuelInLbs", ms.fuelInLbs}, {"landings", ms.landings},
                            {"columns", columns()}, {"points", toArray(r.track)}}, error);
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
    if (!r.savedUtc.isValid() || r.milestones.missionId.isEmpty() || !r.milestones.hasAnyMilestone()) return std::nullopt;
    return r;
}

} // namespace apron
