#include "TrackFile.h"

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
constexpr qint64 kMaxBytes = 8 * 1024 * 1024;

double rounded(double v, double factor) { return std::round(v * factor) / factor; }
} // namespace

bool saveTrackFile(const QString& path, const QList<TrackPoint>& track, QString* error) {
    QJsonArray points;
    for (const TrackPoint& p : track) {
        points.append(QJsonArray{p.epochSec, rounded(p.latitude, 1e5), rounded(p.longitude, 1e5), rounded(p.altitudeMslFt, 1),
                                 rounded(p.groundSpeedKts, 1), rounded(p.windDirDeg, 1), rounded(p.windSpeedKts, 1), rounded(p.precipRatio, 100)});
    }
    const QJsonObject root{{"format", kFormat}, {"version", 1},
                           {"columns", QJsonArray{"utc", "lat", "lon", "altitudeFt", "groundSpeedKt", "windFrom", "windKt", "rain"}},
                           {"points", points}};
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit()) return true;
    if (error) *error = f.errorString();
    return false;
}

QList<TrackPoint> parseTrack(const QByteArray& json) {
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value("format").toString() != kFormat || root.value("version").toInt() != 1) return {};
    QList<TrackPoint> out;
    for (const QJsonValue& v : root.value("points").toArray()) {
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

QList<TrackPoint> loadTrackFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxBytes) return {};
    return parseTrack(f.readAll());
}

} // namespace apron
