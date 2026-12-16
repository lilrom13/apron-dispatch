#include "XPlaneForecastReader.h"
#include "GribDecoder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <limits>

namespace apron {

namespace {

constexpr qint64 kMaxAgeSec = 3 * 3600;

// WMO codes: discipline 0 (weather), category / parameter.
constexpr int kMoisture = 1, kPrecipitationRate = 7;
constexpr int kCloud = 6, kLowCloud = 3, kMediumCloud = 4, kHighCloud = 5;
constexpr int kMass = 3, kPressure = 0, kStandardHeight = 3;
constexpr int kStormCover = 25; // with kCloud
constexpr int kMomentum = 2, kWindEast = 2, kWindNorth = 3;
constexpr int kTemperature = 0, kAirTemperature = 0;
constexpr int kAtmosphere = 19, kVisibility = 0, kEddyDissipation = 30;
// Level types (code table 4.5 and NCEP's own for low, middle and high cloud)
constexpr int kAnyLevel = -1, kPressureLevel = 100, kHeightAboveGround = 103;
constexpr int kCloudBottoms[] = {212, 222, 232};
constexpr int kCloudTops[] = {213, 223, 233};

constexpr float kCloudMinPct = 10.0f; // less is not drawn as cloud, and has no base or top
constexpr double kSameLevelPa = 50.0; // the files round them; the closest two are 700 Pa apart
constexpr float kKtPerMs = 1.943844f;

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

struct Wanted {
    int category;
    int parameter;
    int levelType = kAnyLevel;
    double level = 0.0; // only compared for pressure levels
    bool average = false;
};

ForecastGrid readGrid(const QByteArray& file, const QDateTime& validUtc, const Wanted& w) {
    QList<GribField> fields = decodeGribFile(file, [&](const GribField& f) {
        return f.discipline == 0 && f.category == w.category && f.parameter == w.parameter && f.validUtc == validUtc &&
               f.average == w.average && (w.levelType == kAnyLevel || f.levelType == w.levelType) &&
               (w.levelType != kPressureLevel || std::abs(f.level - w.level) < kSameLevelPa);
    });
    return fields.isEmpty() ? ForecastGrid{} : std::move(fields.first().grid);
}

WeatherForecastPtr readForecast(const QString& rainPath, const QString& cloudPath, const QDateTime& validUtc) {
    auto out = QSharedPointer<WeatherForecast>::create();
    out->validUtc = validUtc;

    out->rainMmPerHour = readGrid(readFile(rainPath), validUtc, {kMoisture, kPrecipitationRate});
    if (!out->rainMmPerHour.isValid()) return {};
    for (float& v : out->rainMmPerHour.values) v = std::max(0.0f, v * 3600.0f); // kg/m2/s = mm/s

    const QByteArray cloud = readFile(cloudPath);
    out->cloudLowPct = readGrid(cloud, validUtc, {kCloud, kLowCloud});
    out->cloudMidPct = readGrid(cloud, validUtc, {kCloud, kMediumCloud});
    out->cloudHighPct = readGrid(cloud, validUtc, {kCloud, kHighCloud});
    const ForecastGrid& low = out->cloudLowPct;
    const ForecastGrid& mid = out->cloudMidPct;
    const ForecastGrid& high = out->cloudHighPct;
    if (!low.isValid() || !mid.isValid() || !high.isValid() ||
        mid.values.size() != low.values.size() || high.values.size() != low.values.size()) {
        return {};
    }
    out->cloudMaxPct = low;
    float* v = out->cloudMaxPct.values.data();
    for (qsizetype i = 0; i < low.values.size(); ++i) {
        v[i] = std::max({low.values[i], mid.values[i], high.values[i]});
    }
    return out;
}

// Highest top or lowest base of the chosen cloud layers in feet; NaN where the forecast has no cloud.
ForecastGrid readCloudAltitude(const QByteArray& file, const WeatherForecast& forecast, bool tops, int level) {
    const ForecastGrid* cover[] = {&forecast.cloudLowPct, &forecast.cloudMidPct, &forecast.cloudHighPct};
    ForecastGrid out;
    for (int i = 0; i < 3; ++i) {
        if (level != 0 && level != i + 1) continue;
        // These come only as the average of the hours before the forecast time.
        const ForecastGrid pressure = readGrid(file, forecast.validUtc,
            {kMass, kPressure, tops ? kCloudTops[i] : kCloudBottoms[i], 0.0, true});
        if (!pressure.isValid() || pressure.columns != cover[i]->columns || pressure.rows != cover[i]->rows) return {};
        if (out.values.isEmpty()) {
            out = pressure;
            out.values.fill(std::numeric_limits<float>::quiet_NaN());
        }
        float* v = out.values.data();
        for (qsizetype n = 0; n < out.values.size(); ++n) {
            if (std::isnan(pressure.values[n]) || cover[i]->values[n] < kCloudMinPct) continue;
            const auto ft = static_cast<float>(isaPressureAltitudeFt(pressure.values[n]));
            if (std::isnan(v[n]) || (tops ? ft > v[n] : ft < v[n])) v[n] = ft;
        }
    }
    return out;
}

WeatherFieldPtr readField(const QString& files, const WeatherForecast& forecast, WeatherLayer layer, int level) {
    auto out = QSharedPointer<WeatherField>::create();
    out->layer = layer;
    out->level = level;
    out->validUtc = forecast.validUtc;
    const int pressurePa = altitudeLevelPa(level);
    const int levelType = pressurePa > 0 ? kPressureLevel : kHeightAboveGround;
    switch (layer) {
        case WeatherLayer::CloudCover:
            out->values = level == 1 ? forecast.cloudLowPct : level == 2 ? forecast.cloudMidPct
                        : level == 3 ? forecast.cloudHighPct : forecast.cloudMaxPct;
            break;
        case WeatherLayer::CloudTops:
        case WeatherLayer::CloudBase:
            out->values = readCloudAltitude(readFile(files + "calt.grib"), forecast, layer == WeatherLayer::CloudTops, level);
            break;
        case WeatherLayer::Storms: {
            out->values = readGrid(readFile(files + "cbtp-v2.grib"), forecast.validUtc, {kMass, kStandardHeight});
            out->stormBaseFt = readGrid(readFile(files + "cbbs-v2.grib"), forecast.validUtc, {kMass, kStandardHeight});
            out->stormCoverPct = readGrid(readFile(files + "cbcv-v2.grib"), forecast.validUtc, {kCloud, kStormCover});
            if (out->values.values.size() != out->stormBaseFt.values.size() ||
                out->values.values.size() != out->stormCoverPct.values.size()) {
                return {};
            }
            // Negative: no storm cloud
            const auto convert = [](ForecastGrid& grid, float factor) {
                for (float& v : grid.values) v = v < 0.0f ? std::numeric_limits<float>::quiet_NaN() : v * factor;
            };
            convert(out->values, 3.28084f);
            convert(out->stormBaseFt, 3.28084f);
            convert(out->stormCoverPct, 100.0f);
            break;
        }
        case WeatherLayer::Turbulence:
            out->values = readGrid(readFile(files + "turb-v2.grib"), forecast.validUtc,
                                   {kAtmosphere, kEddyDissipation, kPressureLevel, turbulenceLevelPa(level)});
            for (float& v : out->values.values) v = std::max(0.0f, v);
            break;
        case WeatherLayer::Visibility:
            out->values = readGrid(readFile(files + "svis.grib"), forecast.validUtc, {kAtmosphere, kVisibility});
            for (float& v : out->values.values) v /= 1609.344f; // m -> SM
            break;
        case WeatherLayer::Temperature:
            out->values = readGrid(readFile(files + "temp-v2.grib"), forecast.validUtc,
                                   {kTemperature, kAirTemperature, levelType, double(pressurePa)});
            for (float& v : out->values.values) v -= 273.15f;
            break;
        case WeatherLayer::Wind: {
            const QByteArray file = readFile(files + "wind-v2.grib");
            out->windEast = readGrid(file, forecast.validUtc, {kMomentum, kWindEast, levelType, double(pressurePa)});
            out->windNorth = readGrid(file, forecast.validUtc, {kMomentum, kWindNorth, levelType, double(pressurePa)});
            if (!out->windEast.isValid() || out->windEast.values.size() != out->windNorth.values.size()) return {};
            for (float& v : out->windEast.values) v *= kKtPerMs;
            for (float& v : out->windNorth.values) v *= kKtPerMs;
            out->values = out->windEast;
            for (qsizetype i = 0; i < out->values.values.size(); ++i) {
                out->values.values[i] = std::hypot(out->windEast.values[i], out->windNorth.values[i]);
            }
            break;
        }
        default:
            return {};
    }
    return out->values.isValid() ? out : WeatherFieldPtr{};
}

} // namespace

QDateTime forecastFileTime(const QString& fileName) {
    static const QRegularExpression re("^GRIB-(\\d{4})-(\\d{1,2})-(\\d{1,2})-(\\d{1,2})\\.(\\d{2})-ZULU-");
    const auto m = re.match(fileName);
    if (!m.hasMatch()) return {};
    const QDate date(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
    const QTime time(m.captured(4).toInt(), m.captured(5).toInt());
    return date.isValid() && time.isValid() ? QDateTime(date, time, QTimeZone::utc()) : QDateTime{};
}

WeatherForecastPtr XPlaneForecastReader::load(const QString& xplaneFolder, const QDateTime& nowUtc) {
    if (xplaneFolder.trimmed().isEmpty()) return {};
    const QDir dir(QDir(xplaneFolder).filePath("Output/real weather"));

    struct Candidate {
        qint64 distanceSec;
        QDateTime validUtc;
        QFileInfo rain;
        QFileInfo cloud;
    };
    QList<Candidate> candidates;
    for (const QFileInfo& rain : dir.entryInfoList({"GRIB-*-prcp.grib"}, QDir::Files | QDir::Readable)) {
        const QDateTime valid = forecastFileTime(rain.fileName());
        if (!valid.isValid()) continue;
        const qint64 distance = std::abs(valid.secsTo(nowUtc));
        const QFileInfo cloud(dir.filePath(rain.fileName().replace("-prcp.grib", "-ccov.grib")));
        if (distance <= kMaxAgeSec && cloud.exists()) candidates.append({distance, valid, rain, cloud});
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.distanceSec < b.distanceSec; });

    // Normally the first one works; X-Plane may still be writing it, then the next closest is used.
    for (const Candidate& c : candidates) {
        const QString key = QString("%1|%2|%3").arg(c.rain.absoluteFilePath())
                                .arg(c.rain.lastModified().toMSecsSinceEpoch())
                                .arg(c.cloud.lastModified().toMSecsSinceEpoch());
        if (m_cached && key == m_cachedKey) return m_cached;
        if (WeatherForecastPtr forecast = readForecast(c.rain.absoluteFilePath(), c.cloud.absoluteFilePath(), c.validUtc)) {
            m_cached = forecast;
            m_cachedKey = key;
            m_cachedFiles = c.rain.absoluteFilePath().chopped(QStringLiteral("prcp.grib").size());
            m_fields.clear();
            return m_cached;
        }
    }
    m_cached.reset();
    m_cachedKey.clear();
    m_fields.clear();
    return {};
}

WeatherFieldPtr XPlaneForecastReader::loadField(const QString& xplaneFolder, const QDateTime& nowUtc,
                                                WeatherLayer layer, int level) {
    const WeatherForecastPtr forecast = load(xplaneFolder, nowUtc);
    if (!forecast || level < 0 || level >= std::max<qsizetype>(1, weatherLayerInfo(layer).levels.size())) return {};
    const auto key = qMakePair(static_cast<int>(layer), level);
    if (const WeatherFieldPtr* known = m_fields.object(key)) return *known;
    const WeatherFieldPtr field = readField(m_cachedFiles, *forecast, layer, level);
    if (field) m_fields.insert(key, new WeatherFieldPtr(field)); // otherwise X-Plane may still be writing the file
    return field;
}

} // namespace apron
