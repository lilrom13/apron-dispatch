#include "WeatherWatch.h"
#include "AviationCalc.h"
#include "Geo.h"
#include "RunwayPlanning.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace apron {

QString toString(WeatherWatchStatus s) {
    switch (s) {
        case WeatherWatchStatus::On: return "on";
        case WeatherWatchStatus::OffNoMission: return "off_no_mission";
        case WeatherWatchStatus::OffNotRealWeather: return "off_not_real_weather";
        case WeatherWatchStatus::OffNoForecast: return "off_no_forecast";
        case WeatherWatchStatus::OffOnGround: return "off_on_ground";
        case WeatherWatchStatus::OffOffRoute: return "off_off_route";
        case WeatherWatchStatus::OffPaused: return "off_paused";
    }
    return "off_no_mission";
}

QString toString(WatchAlertLevel l) {
    switch (l) {
        case WatchAlertLevel::None: return "none";
        case WatchAlertLevel::Caution: return "caution";
        case WatchAlertLevel::Warning: return "warning";
    }
    return "none";
}

QString toString(WatchConfidence c) {
    switch (c) {
        case WatchConfidence::Low: return "low";
        case WatchConfidence::Medium: return "medium";
        case WatchConfidence::High: return "high";
    }
    return "low";
}

QString toString(WatchAlertLifecycle s) {
    switch (s) {
        case WatchAlertLifecycle::Candidate: return "candidate";
        case WatchAlertLifecycle::Active: return "active";
        case WatchAlertLifecycle::Acknowledged: return "acknowledged";
        case WatchAlertLifecycle::Cleared: return "cleared";
    }
    return "candidate";
}

QString toString(WatchHazardKind k) {
    switch (k) {
        case WatchHazardKind::Storm: return "storm";
        case WatchHazardKind::Turbulence: return "turbulence";
        case WatchHazardKind::Icing: return "icing";
        case WatchHazardKind::AirportCeilingVis: return "airport";
        case WatchHazardKind::Crosswind: return "crosswind";
        case WatchHazardKind::LandingFuel: return "fuel";
    }
    return "storm";
}

WeatherWatchStatus watchStatusFromString(const QString& s) {
    if (s == "on") return WeatherWatchStatus::On;
    if (s == "off_not_real_weather") return WeatherWatchStatus::OffNotRealWeather;
    if (s == "off_no_forecast") return WeatherWatchStatus::OffNoForecast;
    if (s == "off_on_ground") return WeatherWatchStatus::OffOnGround;
    if (s == "off_off_route") return WeatherWatchStatus::OffOffRoute;
    if (s == "off_paused") return WeatherWatchStatus::OffPaused;
    return WeatherWatchStatus::OffNoMission;
}

WatchAlertLevel watchLevelFromString(const QString& s) {
    if (s == "warning") return WatchAlertLevel::Warning;
    if (s == "caution") return WatchAlertLevel::Caution;
    return WatchAlertLevel::None;
}

WatchConfidence watchConfidenceFromString(const QString& s) {
    if (s == "high") return WatchConfidence::High;
    if (s == "medium") return WatchConfidence::Medium;
    return WatchConfidence::Low;
}

WatchAlertLifecycle watchLifecycleFromString(const QString& s) {
    if (s == "active") return WatchAlertLifecycle::Active;
    if (s == "acknowledged") return WatchAlertLifecycle::Acknowledged;
    if (s == "cleared") return WatchAlertLifecycle::Cleared;
    return WatchAlertLifecycle::Candidate;
}

WatchHazardKind watchKindFromString(const QString& s) {
    if (s == "turbulence") return WatchHazardKind::Turbulence;
    if (s == "icing") return WatchHazardKind::Icing;
    if (s == "airport") return WatchHazardKind::AirportCeilingVis;
    if (s == "crosswind") return WatchHazardKind::Crosswind;
    if (s == "fuel") return WatchHazardKind::LandingFuel;
    return WatchHazardKind::Storm;
}

namespace {

constexpr int kRealWeatherSource = 1;
constexpr int kTurbulenceLowestFt = 10000;
constexpr double kNanD = std::numeric_limits<double>::quiet_NaN();

struct Vec2 {
    double east = 0.0;  // kt or NM
    double north = 0.0; // kt or NM
    double speed() const { return std::hypot(east, north); }
};

struct MovementEstimate {
    Vec2 v; // kt
    bool hasWind = false;
    bool hasMatch = false;
    Vec2 windV;
    Vec2 matchV;
    bool disagree = false;
};

void offsetLatLon(double latDeg, double lonDeg, double eastNm, double northNm, double& outLat, double& outLon) {
    outLat = std::clamp(latDeg + northNm / 60.0, -89.5, 89.5);
    const double cosLat = std::max(0.05, std::cos(geo::toRad(latDeg)));
    double lon = lonDeg + eastNm / (60.0 * cosLat);
    lon = std::fmod(lon + 540.0, 360.0);
    if (lon < 0.0) lon += 360.0;
    outLon = lon - 180.0;
}

void lateralOffset(double latDeg, double lonDeg, double trackTrueDeg, double rightNm, double& outLat, double& outLon) {
    const double rad = geo::toRad(trackTrueDeg + 90.0);
    offsetLatLon(latDeg, lonDeg, std::sin(rad) * rightNm, std::cos(rad) * rightNm, outLat, outLon);
}

double sampleGridLinear(const ForecastGrid& grid, double lat, double lon) {
    return grid.isValid() ? grid.sample(lat, lon) : kNanD;
}

double sampleGridNearest(const ForecastGrid& grid, double lat, double lon) {
    return grid.isValid() ? grid.nearest(grid.row(lat), grid.column(lon)) : kNanD;
}

// Bilinear sample treating NaN cells as 0 (for sparse fields like X-Plane storm cover where "no storm" is NaN).
double sampleZeroFillLinear(const ForecastGrid& grid, double lat, double lon) {
    if (!grid.isValid()) return 0.0;
    const auto r = grid.row(lat);
    const auto c = grid.column(lon);
    const float* top = grid.values.constData() + static_cast<qsizetype>(r.a) * grid.columns;
    const float* bot = grid.values.constData() + static_cast<qsizetype>(r.b) * grid.columns;
    const auto z = [](float v) { return (std::isfinite(v) && v > 0.0f) ? static_cast<double>(v) : 0.0; };
    const double t = z(top[c.a]) * (1.0 - c.f) + z(top[c.b]) * c.f;
    const double b = z(bot[c.a]) * (1.0 - c.f) + z(bot[c.b]) * c.f;
    return t * (1.0 - r.f) + b * r.f;
}

// Maximum (or minimum) finite non-negative value across the 4 surrounding grid corners.
double sampleCornerExtremum(const ForecastGrid& grid, double lat, double lon, bool wantMax) {
    if (!grid.isValid()) return kNanD;
    const auto r = grid.row(lat);
    const auto c = grid.column(lon);
    const float* top = grid.values.constData() + static_cast<qsizetype>(r.a) * grid.columns;
    const float* bot = grid.values.constData() + static_cast<qsizetype>(r.b) * grid.columns;
    const float vals[4] = {top[c.a], top[c.b], bot[c.a], bot[c.b]};
    bool any = false;
    double best = 0.0;
    for (float v : vals) {
        if (!std::isfinite(v) || v < 0.0f) continue;
        if (!any) {
            best = v;
            any = true;
        } else {
            best = wantMax ? std::max(best, static_cast<double>(v)) : std::min(best, static_cast<double>(v));
        }
    }
    return any ? best : kNanD;
}

// Average forecast wind from FL100 to FL180 (levels 4, 5, 6 in WeatherLayers::kAltitudes).
std::optional<Vec2> steeringWindAt(const ForecastSnapshot& f0, const ForecastSnapshot& f1, double lat, double lon) {
    double sumE = 0.0, sumN = 0.0;
    int count = 0;
    for (const ForecastSnapshot* f : {&f0, &f1}) {
        if (!f->isValid()) continue;
        for (int level : {4, 5, 6}) { // FL100, FL140, FL180
            const WeatherFieldPtr w = f->source(WeatherLayer::Wind, level);
            if (!w || !w->windEast.isValid() || !w->windNorth.isValid()) continue;
            const double e = sampleGridLinear(w->windEast, lat, lon);
            const double n = sampleGridLinear(w->windNorth, lat, lon);
            if (std::isfinite(e) && std::isfinite(n)) {
                sumE += e;
                sumN += n;
                ++count;
            }
        }
    }
    if (count == 0) return std::nullopt;
    return Vec2{sumE / count, sumN / count};
}

// Normalized cross-correlation of F0 storm cover within ±90 NM vs shifted F1 storm cover.
std::optional<Vec2> matchStormMovement(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                                       double lat, double lon, const Vec2& windGuess,
                                       const WeatherWatchSettings& cfg) {
    if (!f0.isValid() || !f1.isValid()) return std::nullopt;
    const double dtHours = f0.validUtc.secsTo(f1.validUtc) / 3600.0;
    if (dtHours <= 0.1) return std::nullopt;

    const WeatherFieldPtr s0 = f0.source(WeatherLayer::Storms, 0);
    const WeatherFieldPtr s1 = f1.source(WeatherLayer::Storms, 0);
    if (!s0 || !s1 || !s0->stormCoverPct.isValid() || !s1->stormCoverPct.isValid()) return std::nullopt;

    const double step = std::max(5.0, cfg.matchSearchStepNm);
    const int half = std::max(1, static_cast<int>(std::lround(cfg.matchWindowNm / step)));

    QList<double> patch0;
    QList<QPair<double, double>> offsets;
    patch0.reserve((2 * half + 1) * (2 * half + 1));
    offsets.reserve((2 * half + 1) * (2 * half + 1));

    double norm0 = 0.0;
    double max0 = 0.0;
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            const double eNm = dx * step, nNm = dy * step;
            if (std::hypot(eNm, nNm) > cfg.matchWindowNm + 1e-3) continue;
            double pLat = 0.0, pLon = 0.0;
            offsetLatLon(lat, lon, eNm, nNm, pLat, pLon);
            const double val = sampleZeroFillLinear(s0->stormCoverPct, pLat, pLon);
            patch0 << val;
            offsets << qMakePair(eNm, nNm);
            norm0 += val * val;
            max0 = std::max(max0, val);
        }
    }
    if (max0 < 5.0 || norm0 < 1e-3) return std::nullopt;

    const double predEastNm = windGuess.east * dtHours;
    const double predNorthNm = windGuess.north * dtHours;
    const int searchHalf = std::max(1, static_cast<int>(std::lround(cfg.matchSearchRadiusNm / step)));

    double bestCorr = -1.0;
    double bestEastNm = predEastNm;
    double bestNorthNm = predNorthNm;
    bool found = false;

    for (int sy = -searchHalf; sy <= searchHalf; ++sy) {
        for (int sx = -searchHalf; sx <= searchHalf; ++sx) {
            const double candE = predEastNm + sx * step;
            const double candN = predNorthNm + sy * step;
            if (std::hypot(sx * step, sy * step) > cfg.matchSearchRadiusNm + 1e-3) continue;

            double dot = 0.0, norm1 = 0.0, max1 = 0.0;
            for (qsizetype i = 0; i < patch0.size(); ++i) {
                double pLat = 0.0, pLon = 0.0;
                offsetLatLon(lat, lon, offsets[i].first + candE, offsets[i].second + candN, pLat, pLon);
                const double val = sampleZeroFillLinear(s1->stormCoverPct, pLat, pLon);
                dot += patch0[i] * val;
                norm1 += val * val;
                max1 = std::max(max1, val);
            }
            if (max1 < 5.0 || norm1 < 1e-3) continue;
            const double corr = dot / std::sqrt(norm0 * norm1);
            if (corr > bestCorr) {
                bestCorr = corr;
                bestEastNm = candE;
                bestNorthNm = candN;
                found = true;
            }
        }
    }
    if (!found || bestCorr < cfg.matchMinCorrelation) return std::nullopt;
    return Vec2{bestEastNm / dtHours, bestNorthNm / dtHours};
}

MovementEstimate estimateMovement(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                                  double lat, double lon, const WeatherWatchSettings& cfg) {
    MovementEstimate m;
    if (!cfg.useMovement || !f0.isValid() || !f1.isValid()) return m;

    if (const auto w = steeringWindAt(f0, f1, lat, lon)) {
        m.hasWind = true;
        m.windV = *w;
    }
    if (const auto match = matchStormMovement(f0, f1, lat, lon, m.windV, cfg)) {
        m.hasMatch = true;
        m.matchV = *match;
    }
    if (m.hasMatch) {
        m.v = m.matchV;
        if (m.hasWind) {
            const double diff = std::hypot(m.matchV.east - m.windV.east, m.matchV.north - m.windV.north);
            m.disagree = (diff > cfg.confidenceDisagreeKts) && (diff > cfg.confidenceDisagreeRatio * std::max(1.0, m.windV.speed()));
        }
    } else if (m.hasWind) {
        m.v = m.windV;
    }
    return m;
}

struct StormSample {
    double coverPct = 0.0;
    double baseFt = 0.0;
    double topFt = 0.0;
    bool present() const { return coverPct > 0.0 && topFt > 0.0; }
};

StormSample readStormFrom(const ForecastSnapshot& f, double lat, double lon) {
    StormSample out;
    if (!f.isValid()) return out;
    const WeatherFieldPtr field = f.source(WeatherLayer::Storms, 0);
    if (!field || !field->stormCoverPct.isValid()) return out;
    const double cov = sampleZeroFillLinear(field->stormCoverPct, lat, lon);
    const double top = sampleCornerExtremum(field->values, lat, lon, true);
    const double base = sampleCornerExtremum(field->stormBaseFt, lat, lon, false);
    if (std::isfinite(cov) && cov > 0.0 && std::isfinite(top) && top > 0.0) {
        out.coverPct = cov;
        out.topFt = top;
        out.baseFt = (std::isfinite(base) && base >= 0.0) ? base : 0.0;
    }
    return out;
}

// Step 3: Semi-Lagrangian advected storm lookup at (lat, lon) at arrival time t.
StormSample stormAtArrival(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                           double lat, double lon, const QDateTime& t, const Vec2& v, bool useMovement) {
    const Vec2 vel = useMovement ? v : Vec2{};
    if (f0.isValid() && f1.isValid()) {
        const double spanSec = static_cast<double>(f0.validUtc.secsTo(f1.validUtc));
        const double fromT0Sec = static_cast<double>(f0.validUtc.secsTo(t));
        if (spanSec > 0.0 && fromT0Sec <= spanSec) {
            const double a = std::clamp(fromT0Sec / spanSec, 0.0, 1.0);
            const double dt0Hr = std::max(0.0, fromT0Sec) / 3600.0;
            const double dt1Hr = std::max(0.0, spanSec - fromT0Sec) / 3600.0;
            double lat0 = lat, lon0 = lon, lat1 = lat, lon1 = lon;
            offsetLatLon(lat, lon, -vel.east * dt0Hr, -vel.north * dt0Hr, lat0, lon0);
            offsetLatLon(lat, lon, +vel.east * dt1Hr, +vel.north * dt1Hr, lat1, lon1);
            const StormSample s0 = readStormFrom(f0, lat0, lon0);
            const StormSample s1 = readStormFrom(f1, lat1, lon1);
            StormSample mixed;
            mixed.coverPct = (1.0 - a) * s0.coverPct + a * s1.coverPct;
            if (s0.present() && s1.present()) {
                mixed.baseFt = std::min(s0.baseFt, s1.baseFt);
                mixed.topFt = std::max(s0.topFt, s1.topFt);
            } else if (s0.present()) {
                mixed.baseFt = s0.baseFt;
                mixed.topFt = s0.topFt;
            } else if (s1.present()) {
                mixed.baseFt = s1.baseFt;
                mixed.topFt = s1.topFt;
            }
            return mixed;
        }
        // t > T1: advect F1 forward
        const double dt1Hr = std::max(0.0, static_cast<double>(f1.validUtc.secsTo(t))) / 3600.0;
        double lat1 = lat, lon1 = lon;
        offsetLatLon(lat, lon, -vel.east * dt1Hr, -vel.north * dt1Hr, lat1, lon1);
        return readStormFrom(f1, lat1, lon1);
    }
    // Single forecast only: no movement
    if (f0.isValid()) return readStormFrom(f0, lat, lon);
    return readStormFrom(f1, lat, lon);
}

double timeMix(const ForecastSnapshot& f0, const ForecastSnapshot& f1, const QDateTime& t,
               double v0, double v1) {
    const bool ok0 = std::isfinite(v0), ok1 = std::isfinite(v1);
    if (!ok0 && !ok1) return kNanD;
    if (f0.isValid() && f1.isValid()) {
        const double spanSec = static_cast<double>(f0.validUtc.secsTo(f1.validUtc));
        const double dt0 = static_cast<double>(f0.validUtc.secsTo(t));
        if (spanSec > 0.0 && dt0 <= spanSec) {
            const double a = std::clamp(dt0 / spanSec, 0.0, 1.0);
            if (ok0 && ok1) return (1.0 - a) * v0 + a * v1;
            return ok0 ? v0 : v1;
        }
        return ok1 ? v1 : v0;
    }
    return ok0 ? v0 : v1;
}

double turbulenceAtArrival(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                           double lat, double lon, double altFt, const QDateTime& t, double marginFt) {
    const int nLevels = static_cast<int>(weatherLayerInfo(WeatherLayer::Turbulence).levels.size());
    const int loFt = static_cast<int>(std::floor((altFt - marginFt) / 1000.0)) * 1000;
    const int hiFt = static_cast<int>(std::ceil((altFt + marginFt) / 1000.0)) * 1000;
    double best = 0.0;
    for (int ft = std::max(kTurbulenceLowestFt, loFt); ft <= hiFt; ft += 1000) {
        const int lvl = (ft - kTurbulenceLowestFt) / 1000;
        if (lvl < 0 || lvl >= nLevels) continue;
        const WeatherFieldPtr w0 = f0.isValid() ? f0.source(WeatherLayer::Turbulence, lvl) : nullptr;
        const WeatherFieldPtr w1 = f1.isValid() ? f1.source(WeatherLayer::Turbulence, lvl) : nullptr;
        const double v0 = w0 ? sampleGridLinear(w0->values, lat, lon) : kNanD;
        const double v1 = w1 ? sampleGridLinear(w1->values, lat, lon) : kNanD;
        const double m = timeMix(f0, f1, t, v0, v1);
        if (std::isfinite(m)) best = std::max(best, m);
    }
    return best;
}

double temperatureAtArrival(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                            double lat, double lon, double altFt, const QDateTime& t) {
    const int lvl = nearestAltitudeLevel(static_cast<int>(std::lround(altFt)));
    const WeatherFieldPtr t0 = f0.isValid() ? f0.source(WeatherLayer::Temperature, lvl) : nullptr;
    const WeatherFieldPtr t1 = f1.isValid() ? f1.source(WeatherLayer::Temperature, lvl) : nullptr;
    const double v0 = t0 ? sampleGridLinear(t0->values, lat, lon) : kNanD;
    const double v1 = t1 ? sampleGridLinear(t1->values, lat, lon) : kNanD;
    return timeMix(f0, f1, t, v0, v1);
}

bool icingAtArrival(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                    double lat, double lon, double altFt, const QDateTime& t, const WeatherWatchSettings& cfg) {
    const double tempC = temperatureAtArrival(f0, f1, lat, lon, altFt, t);
    if (!std::isfinite(tempC) || tempC > cfg.icingWarmC || tempC < cfg.icingColdC) return false;

    for (int layer = 1; layer <= 3; ++layer) {
        const auto checkSnap = [&](const ForecastSnapshot& f) -> bool {
            if (!f.isValid()) return false;
            const WeatherFieldPtr cov = f.source(WeatherLayer::CloudCover, layer);
            const WeatherFieldPtr base = f.source(WeatherLayer::CloudBase, layer);
            const WeatherFieldPtr tops = f.source(WeatherLayer::CloudTops, layer);
            if (!cov || !base || !tops) return false;
            const double c = sampleGridLinear(cov->values, lat, lon);
            const double b = sampleGridNearest(base->values, lat, lon);
            const double tp = sampleGridNearest(tops->values, lat, lon);
            return std::isfinite(c) && c >= cfg.icingCloudCoverPct &&
                   std::isfinite(b) && std::isfinite(tp) && altFt >= b - 500.0 && altFt <= tp + 500.0;
        };
        if (checkSnap(f0) || checkSnap(f1)) return true;
    }
    return false;
}

double headwindAt(const ForecastSnapshot& f0, const ForecastSnapshot& f1,
                  double lat, double lon, double trackTrueDeg, double altFt, const QDateTime& t) {
    const int lvl = nearestAltitudeLevel(static_cast<int>(std::lround(altFt)));
    const WeatherFieldPtr w0 = f0.isValid() ? f0.source(WeatherLayer::Wind, lvl) : nullptr;
    const WeatherFieldPtr w1 = f1.isValid() ? f1.source(WeatherLayer::Wind, lvl) : nullptr;
    const double e = timeMix(f0, f1, t,
                             w0 ? sampleGridLinear(w0->windEast, lat, lon) : kNanD,
                             w1 ? sampleGridLinear(w1->windEast, lat, lon) : kNanD);
    const double n = timeMix(f0, f1, t,
                             w0 ? sampleGridLinear(w0->windNorth, lat, lon) : kNanD,
                             w1 ? sampleGridLinear(w1->windNorth, lat, lon) : kNanD);
    if (!std::isfinite(e) || !std::isfinite(n)) return 0.0;
    const double tr = geo::toRad(trackTrueDeg);
    return -(e * std::sin(tr) + n * std::cos(tr));
}

bool radarConfirmsStormNow(const QList<XPlaneRadarCell>& cells, double latNow, double lonNow,
                           double pathAltFt, const WeatherWatchSettings& cfg) {
    for (const XPlaneRadarCell& c : cells) {
        if (c.precipRatio < 0.25 && !(c.cloudRatio >= 0.5 && c.cloudTopFt >= pathAltFt - cfg.stormTopMarginFt)) continue;
        if (geo::greatCircleNm(latNow, lonNow, c.latitude, c.longitude) <= cfg.radarConfirmRadiusNm) return true;
    }
    return false;
}

QString formatMovementLine(const Vec2& v, double trackTrueDeg) {
    const double spd = v.speed();
    if (spd < 5.0) return "Nearly stationary";
    const double tr = geo::toRad(trackTrueDeg);
    // Cross-track component pointing right of track
    const double crossRight = v.east * std::cos(tr) - v.north * std::sin(tr);
    const int kt = static_cast<int>(std::lround(spd));
    if (std::abs(crossRight) >= spd * 0.35) {
        return QString("Moving onto the route from the %1 at %2 kt").arg(crossRight > 0.0 ? "left" : "right").arg(kt);
    }
    return QString("Moving along the route at %1 kt").arg(kt);
}

QString plainFl(int ft) {
    if (ft <= 0) return "SFC";
    const int rounded = static_cast<int>(std::lround(ft / 100.0)) * 100;
    if (rounded >= 10000) return QString("FL%1").arg(rounded / 100);
    return QString("%1 ft").arg(rounded);
}

bool altitudesOverlap(int baseA, int topA, int baseB, int topB) {
    if (topA <= 0 || topB <= 0) return true;
    return baseA <= topB + 2000 && baseB <= topA + 2000;
}

bool sameHazard(WatchHazardKind kindA, double fromA, double toA, int baseA, int topA, const QString& aptA,
                WatchHazardKind kindB, double fromB, double toB, int baseB, int topB, const QString& aptB,
                double mergeNm) {
    if (kindA != kindB) return false;
    if (kindA == WatchHazardKind::AirportCeilingVis || kindA == WatchHazardKind::Crosswind) {
        return !aptA.isEmpty() && aptA.compare(aptB, Qt::CaseInsensitive) == 0;
    }
    if (kindA == WatchHazardKind::LandingFuel) return true;
    const bool routeClose = (fromA <= toB + mergeNm) && (fromB <= toA + mergeNm);
    return routeClose && altitudesOverlap(baseA, topA, baseB, topB);
}

// Checks whether a detected hazard is already known from the released briefing (and whether it got significantly worse).
struct BriefingMatch {
    bool known = false;
    bool significantChange = true;
    QString note = "Not in the briefing";
};

std::optional<double> parseVisibilitySm(const QString& raw) {
    const QString s = raw.trimmed().toUpper();
    if (s.isEmpty()) return std::nullopt;
    if (s == "CAVOK" || s.contains("10+") || s.contains(">10") || s.contains("P6SM")) return 10.0;
    if (s.contains("9999")) return 6.2;

    // Mixed fraction e.g. "1 1/2 SM"
    static const QRegularExpression reMixed(R"((\d+)\s+(\d+)/(\d+)\s*SM)");
    if (const auto m = reMixed.match(s); m.hasMatch()) {
        const double den = m.captured(3).toDouble();
        if (den > 0.0) return m.captured(1).toDouble() + m.captured(2).toDouble() / den;
    }
    // Simple fraction e.g. "1/2 SM" or "M1/4SM"
    static const QRegularExpression reFrac(R"((\d+)/(\d+)\s*SM)");
    if (const auto m = reFrac.match(s); m.hasMatch()) {
        const double den = m.captured(2).toDouble();
        if (den > 0.0) return m.captured(1).toDouble() / den;
    }
    // Statute miles e.g. "3 SM" or "2.5SM"
    static const QRegularExpression reSm(R"((\d+(?:\.\d+)?)\s*SM)");
    if (const auto m = reSm.match(s); m.hasMatch()) {
        return m.captured(1).toDouble();
    }
    // Metric meters e.g. "4000M" or "800 M"
    static const QRegularExpression reMeters(R"((\d+(?:\.\d+)?)\s*M\b)");
    if (const auto m = reMeters.match(s); m.hasMatch()) {
        return m.captured(1).toDouble() / 1609.344;
    }
    // Bare 4-digit metric e.g. "0800"
    static const QRegularExpression reFourDigit(R"(^(\d{4})$)");
    if (const auto m = reFourDigit.match(s); m.hasMatch()) {
        return m.captured(1).toDouble() / 1609.344;
    }
    bool ok = false;
    const double val = s.toDouble(&ok);
    if (ok) return val;
    return std::nullopt;
}

BriefingMatch compareWithBriefing(const WatchHazard& h, const WeatherWatchInput& in, const WeatherWatchSettings& cfg) {
    BriefingMatch out;
    const bool routeMatches = !in.missionRouteKey.isEmpty() &&
                              (!in.releasedBriefing.route.hazards.isEmpty() || in.releasedBriefing.route.isValid()) &&
                              in.releasedBriefing.route.routeKey == in.missionRouteKey;

    if (h.kind == WatchHazardKind::Storm || h.kind == WatchHazardKind::Turbulence) {
        if (!routeMatches) return out;
        const QString wantKind = h.kind == WatchHazardKind::Storm ? RouteHazard::kStorm : RouteHazard::kTurbulence;
        for (const RouteHazard& bh : in.releasedBriefing.route.hazards) {
            if (bh.kind != wantKind) continue;
            if (!sameHazard(h.kind, h.fromNm, h.toNm, h.baseFt, h.topFt, {},
                            h.kind, bh.fromNm, bh.toNm, bh.baseFt, bh.topFt, {}, cfg.sameHazardDistanceNm)) {
                continue;
            }
            // Turbulence is briefed for each level apart: known is what one of them covers
            const WatchAlertLevel briefedLevel =
                h.kind == WatchHazardKind::Storm
                    ? (bh.value >= cfg.stormWarningCoverPct ? WatchAlertLevel::Warning : WatchAlertLevel::Caution)
                    : (bh.severe || bh.value >= cfg.turbWarningEdr ? WatchAlertLevel::Warning : WatchAlertLevel::Caution);
            const double briefedLen = std::max(0.0, static_cast<double>(bh.toNm - bh.fromNm));
            const double newLen = std::max(0.0, h.toNm - h.fromNm);
            const bool escalated = static_cast<int>(h.level) > static_cast<int>(briefedLevel);
            const bool grew = (newLen - briefedLen) >= cfg.growthMinDeltaNm &&
                              (briefedLen <= 0.0 || newLen >= briefedLen * (1.0 + cfg.growthRatioThreshold));
            const bool topsReached = h.kind == WatchHazardKind::Storm && bh.topFt < h.baseFt && h.topFt >= h.baseFt;
            out.known = true;
            out.significantChange = escalated || grew || topsReached;
            out.note = out.significantChange ? "Worse than briefed" : "In the briefing";
            if (!out.significantChange) return out;
        }
        return out;
    }

    if (h.kind == WatchHazardKind::AirportCeilingVis || h.kind == WatchHazardKind::Crosswind) {
        const StationWeather* bwx = in.releasedBriefing.find(h.airportIcao);
        if (!bwx || bwx->metarRaw.isEmpty()) return out;
        WatchAlertLevel briefedLevel = WatchAlertLevel::None;
        if (h.kind == WatchHazardKind::AirportCeilingVis) {
            const auto bVis = parseVisibilitySm(bwx->visibility);
            const bool warn = (bwx->ceilingFt && *bwx->ceilingFt < cfg.airportWarningCeilingFt) ||
                              (bVis && *bVis < cfg.airportWarningVisSm);
            const bool caut = (bwx->ceilingFt && *bwx->ceilingFt < cfg.airportCautionCeilingFt) ||
                              (bVis && *bVis < cfg.airportCautionVisSm);
            briefedLevel = warn ? WatchAlertLevel::Warning : caut ? WatchAlertLevel::Caution : WatchAlertLevel::None;
        } else if (in.arrivalRunway && in.maxCrosswindKts > 0 && bwx->windDirDegTrue) {
            const int spd = std::max(bwx->windSpeedKts, bwx->windGustKts.value_or(0));
            const double xw = std::abs(windComponents(in.arrivalRunway->headingTrue, *bwx->windDirDegTrue, spd).crosswindKts);
            if (xw > in.maxCrosswindKts) briefedLevel = WatchAlertLevel::Warning;
            else if (xw >= in.maxCrosswindKts * cfg.crosswindCautionFactor) briefedLevel = WatchAlertLevel::Caution;
        }
        if (briefedLevel != WatchAlertLevel::None) {
            out.known = true;
            if (static_cast<int>(h.level) > static_cast<int>(briefedLevel)) {
                out.significantChange = true;
                out.note = "Worse than briefed";
            } else {
                out.significantChange = false;
                out.note = "In the briefing";
            }
        }
        return out;
    }

    return out;
}

} // namespace

bool acknowledgeWatchAlert(WeatherWatchState& state, const QString& id, int revision) {
    for (WatchAlert& a : state.alerts) {
        if (a.id != id) continue;
        if (revision > 0 && a.revision != revision) return false;
        if (a.lifecycle == WatchAlertLifecycle::Active) {
            a.lifecycle = WatchAlertLifecycle::Acknowledged;
            a.acknowledged = true;
            a.sound = false;
            return true;
        }
    }
    return false;
}

void dropWatchCandidates(WeatherWatchState& state) {
    state.alerts.erase(std::remove_if(state.alerts.begin(), state.alerts.end(),
                                      [](const WatchAlert& a) { return a.lifecycle == WatchAlertLifecycle::Candidate; }),
                       state.alerts.end());
}

WeatherWatchOutput evaluateWeatherWatch(const WeatherWatchInput& in,
                                        const WeatherWatchState& previous,
                                        const WeatherWatchSettings& cfg) {
    WeatherWatchOutput out;
    WeatherWatchState& st = out.state;
    st = previous;
    st.nearbyHazards.clear();
    st.clearedBriefedNotes.clear();

    // Reset state if tracked mission changed
    if (st.missionId != in.missionId) {
        for (const WatchAlert& old : previous.alerts) {
            if (old.isOpen()) out.toClear << qMakePair(old.id, QString("mission_ended"));
        }
        st = WeatherWatchState{};
        st.missionId = in.missionId;
    }

    // Prune cleared alerts older than clearedKeepMin
    if (in.nowUtc.isValid()) {
        st.alerts.erase(std::remove_if(st.alerts.begin(), st.alerts.end(), [&](const WatchAlert& a) {
            return a.lifecycle == WatchAlertLifecycle::Cleared && a.clearedUtc.isValid() &&
                   a.clearedUtc.secsTo(in.nowUtc) >= cfg.clearedKeepMin * 60;
        }), st.alerts.end());
    }

    // Status guards
    if (!in.missionActive || in.missionId.isEmpty() || in.route.size() < 2) {
        st.status = WeatherWatchStatus::OffNoMission;
        return out;
    }
    if (!in.connected || !in.aircraft.valid) {
        st.status = WeatherWatchStatus::OffNoMission;
        return out;
    }
    const QDateTime prevCheckedUtc = st.lastCheckedUtc;
    if (in.aircraft.simPaused || in.aircraft.simReplay) {
        st.lastCheckedUtc = in.nowUtc;
        st.status = WeatherWatchStatus::OffPaused;
        return out;
    }
    if (in.aircraft.weatherSource != kRealWeatherSource) {
        st.lastCheckedUtc = in.nowUtc;
        st.status = WeatherWatchStatus::OffNotRealWeather;
        dropWatchCandidates(st);
        return out;
    }
    if (in.aircraft.onGround && in.aircraft.groundSpeedKts < 2.0 && in.aircraft.parkingBrakeSet && !in.aircraft.engineRunning) {
        st.lastCheckedUtc = in.nowUtc;
        st.status = WeatherWatchStatus::OffOnGround;
        return out;
    }

    // Detect clock/weather jump -> drop candidates, keep acknowledged alerts
    if (!st.lastForecastKey.isEmpty() && !in.forecastKey.isEmpty() && st.lastForecastKey != in.forecastKey) {
        if (prevCheckedUtc.isValid() && std::abs(prevCheckedUtc.secsTo(in.nowUtc)) > 1800) {
            dropWatchCandidates(st);
        }
    }
    st.lastForecastKey = in.forecastKey;
    st.lastCheckedUtc = in.nowUtc;

    const bool hasAnyForecast = in.forecastBefore.isValid() || in.forecastAfter.isValid();
    if (!hasAnyForecast) {
        st.status = WeatherWatchStatus::OffNoForecast;
        dropWatchCandidates(st);
        return out;
    }

    // Compute current position along the route
    double totalNm = in.route.last().cumulativeNm;
    if (totalNm <= 0.0) {
        // Compute cumulative distances if caller did not prefill them
        totalNm = 0.0;
        for (int i = 0; i + 1 < in.route.size(); ++i) {
            totalNm += geo::greatCircleNm(in.route[i].latitude, in.route[i].longitude,
                                          in.route[i + 1].latitude, in.route[i + 1].longitude);
        }
    }

    // Project aircraft onto route segments
    double aircraftNm = 0.0;
    double bestDistNm = 1e9;
    double cumNm = 0.0;
    for (int i = 0; i + 1 < in.route.size(); ++i) {
        const double segLen = geo::greatCircleNm(in.route[i].latitude, in.route[i].longitude,
                                                 in.route[i + 1].latitude, in.route[i + 1].longitude);
        if (segLen <= 0.1) continue;
        const double dStart = geo::greatCircleNm(in.route[i].latitude, in.route[i].longitude,
                                                 in.aircraft.latitude, in.aircraft.longitude);
        const double legTrack = geo::initialBearingDeg(in.route[i].latitude, in.route[i].longitude,
                                                       in.route[i + 1].latitude, in.route[i + 1].longitude);
        const double brg = geo::initialBearingDeg(in.route[i].latitude, in.route[i].longitude,
                                                  in.aircraft.latitude, in.aircraft.longitude);
        const double ang = geo::toRad(geo::angleDiffDeg(brg, legTrack));
        const double along = std::clamp(dStart * std::cos(ang), 0.0, segLen);
        double projLat = 0.0, projLon = 0.0;
        geo::greatCirclePoint(in.route[i].latitude, in.route[i].longitude,
                              in.route[i + 1].latitude, in.route[i + 1].longitude, along / segLen, projLat, projLon);
        const double dist = geo::greatCircleNm(projLat, projLon, in.aircraft.latitude, in.aircraft.longitude);
        if (dist < bestDistNm) {
            bestDistNm = dist;
            aircraftNm = cumNm + along;
        }
        cumNm += segLen;
    }
    if (bestDistNm > cfg.offRoutePauseNm) {
        st.status = WeatherWatchStatus::OffOffRoute;
        return out;
    }

    st.status = WeatherWatchStatus::On;
    const double remainingNm = std::max(0.0, totalNm - aircraftNm);

    // Step 1: Ground speed & arrival times for ahead route points within lookaheadMin (+ destination)
    const qint64 nowSec = in.nowUtc.toSecsSinceEpoch();
    const bool inCruise = !in.aircraft.onGround && std::abs(in.aircraft.verticalSpeedFpm) < 350.0 &&
                          in.aircraft.altitudeMslFt >= std::max(3000.0, in.flightPath.cruiseFt * 0.7);
    if (inCruise && in.aircraft.groundSpeedKts >= 30.0) {
        st.speedSamples << SpeedSample{nowSec, in.aircraft.groundSpeedKts};
        st.speedSamples.erase(std::remove_if(st.speedSamples.begin(), st.speedSamples.end(), [&](const SpeedSample& s) {
            return (nowSec - s.epochSec) > cfg.speedAverageWindowSec || s.epochSec > nowSec;
        }), st.speedSamples.end());
    }

    double avgCruiseGs = in.aircraft.groundSpeedKts;
    if (!st.speedSamples.isEmpty()) {
        double sum = 0.0;
        for (const SpeedSample& s : st.speedSamples) sum += s.groundSpeedKts;
        avgCruiseGs = sum / st.speedSamples.size();
    }

    // Build route samples every 10 NM
    QList<RouteNode> normalizedRoute = in.route;
    double acc = 0.0;
    normalizedRoute[0].cumulativeNm = 0.0;
    for (int i = 1; i < normalizedRoute.size(); ++i) {
        acc += geo::greatCircleNm(normalizedRoute[i - 1].latitude, normalizedRoute[i - 1].longitude,
                                  normalizedRoute[i].latitude, normalizedRoute[i].longitude);
        normalizedRoute[i].cumulativeNm = acc;
    }
    const QList<RouteSample> allSamples = sampleRoute(normalizedRoute, cfg.sampleStepNm, 400);

    struct AheadPoint {
        RouteSample sample;
        double aheadNm = 0.0;
        double altFt = 0.0;
        QDateTime arrivalUtc;
        double minutesAhead = 0.0;
    };

    QList<AheadPoint> ahead;
    double elapsedMin = 0.0;
    double destElapsedMin = 0.0;
    double prevNm = aircraftNm;
    const bool useActualCruiseAlt = inCruise && std::abs(in.aircraft.altitudeMslFt - in.flightPath.cruiseFt) > cfg.cruiseAltDeviationFt;

    for (const RouteSample& rs : allSamples) {
        if (rs.nm < aircraftNm) continue;
        const double segNm = std::max(0.0, rs.nm - prevNm);
        double alt = in.flightPath.cruiseFt > 0 ? in.flightPath.altitudeAt(rs.nm) : in.aircraft.altitudeMslFt;
        if (useActualCruiseAlt && rs.nm >= in.flightPath.climbNm && rs.nm <= totalNm - in.flightPath.descentNm) {
            alt = in.aircraft.altitudeMslFt;
        }
        double gs = avgCruiseGs;
        if (!inCruise || gs < 40.0) {
            const double hw = headwindAt(in.forecastBefore, in.forecastAfter, rs.latitude, rs.longitude,
                                         rs.trackTrue, alt, in.nowUtc.addSecs(static_cast<qint64>(elapsedMin * 60.0)));
            gs = std::max(80.0, static_cast<double>(in.plannedCruiseKts) - hw);
        }
        elapsedMin += (segNm / std::max(40.0, gs)) * 60.0;
        prevNm = rs.nm;

        const bool isDest = (rs.nm >= totalNm - 0.5);
        if (elapsedMin <= cfg.lookaheadMin || isDest) {
            ahead << AheadPoint{rs, rs.nm - aircraftNm, alt, in.nowUtc.addSecs(static_cast<qint64>(std::lround(elapsedMin * 60.0))), elapsedMin};
        }
        if (isDest) destElapsedMin = elapsedMin;
    }
    if (destElapsedMin <= 0.0 && elapsedMin > 0.0) destElapsedMin = elapsedMin;

    // Step 2: Movement vector V per 60 NM segment
    QList<MovementEstimate> segMovements;
    const int nSegs = std::max(1, static_cast<int>(std::ceil(totalNm / cfg.movementSegmentNm)));
    segMovements.resize(nSegs);
    QList<bool> segComputed(nSegs, false);
    auto movementFor = [&](const AheadPoint& ap) -> const MovementEstimate& {
        const int seg = std::clamp(static_cast<int>(ap.sample.nm / cfg.movementSegmentNm), 0, nSegs - 1);
        if (!segComputed[seg]) {
            segMovements[seg] = estimateMovement(in.forecastBefore, in.forecastAfter, ap.sample.latitude, ap.sample.longitude, cfg);
            segComputed[seg] = true;
        }
        return segMovements[seg];
    };

    const bool hasBothForecasts = in.forecastBefore.isValid() && in.forecastAfter.isValid();
    const QDateTime t1 = in.forecastAfter.isValid() ? in.forecastAfter.validUtc : QDateTime{};

    // Step 3 & 4: Evaluate en-route hazards across on-path (0, ±10 NM) and nearby (±20 NM)
    struct PointEval {
        double stormCover = 0.0, stormBase = 0.0, stormTop = 0.0;
        bool stormOnPath = false, stormNearby = false;
        WatchConfidence stormConf = WatchConfidence::Low;
        Vec2 stormV;

        double turbEdr = 0.0;
        bool turbOnPath = false, turbNearby = false;

        bool icingOnPath = false, icingNearby = false;
    };

    QList<PointEval> evals(ahead.size());
    for (qsizetype i = 0; i < ahead.size(); ++i) {
        const AheadPoint& ap = ahead[i];
        if (ap.minutesAhead > cfg.lookaheadMin + 1e-3) continue; // destination beyond 60 min handled by airport/fuel checks
        const MovementEstimate& mv = movementFor(ap);
        PointEval& pe = evals[i];
        pe.stormV = mv.v;

        auto evalStormAtOffset = [&](double rightNm, bool isOnPath) {
            double lat = 0.0, lon = 0.0;
            lateralOffset(ap.sample.latitude, ap.sample.longitude, ap.sample.trackTrue, rightNm, lat, lon);
            const StormSample ss = stormAtArrival(in.forecastBefore, in.forecastAfter, lat, lon, ap.arrivalUtc, mv.v, cfg.useMovement);
            if (!ss.present() || ss.topFt < ap.altFt - cfg.stormTopMarginFt) return;
            if (isOnPath) {
                if (ss.coverPct >= cfg.stormClearCoverPct && ss.coverPct >= pe.stormCover) {
                    pe.stormCover = ss.coverPct;
                    pe.stormBase = ss.baseFt;
                    pe.stormTop = ss.topFt;
                    pe.stormOnPath = true;
                }
            } else if (!pe.stormOnPath && ss.coverPct >= cfg.stormCautionCoverPct) {
                if (ss.coverPct > pe.stormCover) {
                    pe.stormCover = ss.coverPct;
                    pe.stormBase = ss.baseFt;
                    pe.stormTop = ss.topFt;
                    pe.stormNearby = true;
                }
            }
        };

        const double midNearby = 0.5 * (cfg.corridorOnPathNm + cfg.corridorNearbyNm);
        for (double off : {0.0, -cfg.corridorOnPathNm, cfg.corridorOnPathNm}) evalStormAtOffset(off, true);
        for (double off : {-midNearby, midNearby, -cfg.corridorNearbyNm, cfg.corridorNearbyNm}) evalStormAtOffset(off, false);

        if (pe.stormOnPath || pe.stormNearby) {
            // Step 5: Storm confidence
            const double dtNowHr = std::max(0.0, static_cast<double>(in.nowUtc.secsTo(ap.arrivalUtc))) / 3600.0;
            double nowLat = ap.sample.latitude, nowLon = ap.sample.longitude;
            if (cfg.useMovement) offsetLatLon(nowLat, nowLon, -mv.v.east * dtNowHr, -mv.v.north * dtNowHr, nowLat, nowLon);
            const bool radarHit = radarConfirmsStormNow(in.radarCells, nowLat, nowLon, ap.altFt, cfg);
            const bool farAfterT1 = hasBothForecasts && t1.isValid() && ap.arrivalUtc > t1.addSecs(3600);
            const bool nearAfterT1 = hasBothForecasts && t1.isValid() && ap.arrivalUtc > t1 && !farAfterT1;

            if (radarHit) {
                pe.stormConf = WatchConfidence::High;
            } else if (!hasBothForecasts || mv.disagree || farAfterT1) {
                pe.stormConf = WatchConfidence::Low;
            } else if (mv.hasMatch && !nearAfterT1) {
                pe.stormConf = WatchConfidence::High;
            } else {
                pe.stormConf = WatchConfidence::Medium;
            }
        }

        // Turbulence (V = 0)
        for (double off : {0.0, -cfg.corridorOnPathNm, cfg.corridorOnPathNm}) {
            double lat = 0.0, lon = 0.0;
            lateralOffset(ap.sample.latitude, ap.sample.longitude, ap.sample.trackTrue, off, lat, lon);
            const double edr = turbulenceAtArrival(in.forecastBefore, in.forecastAfter, lat, lon, ap.altFt, ap.arrivalUtc, cfg.turbAltMarginFt);
            if (edr > pe.turbEdr) {
                pe.turbEdr = edr;
                if (edr >= cfg.turbClearEdr) pe.turbOnPath = true;
            }
        }
        if (!pe.turbOnPath) {
            for (double off : {-cfg.corridorNearbyNm, cfg.corridorNearbyNm}) {
                double lat = 0.0, lon = 0.0;
                lateralOffset(ap.sample.latitude, ap.sample.longitude, ap.sample.trackTrue, off, lat, lon);
                const double edr = turbulenceAtArrival(in.forecastBefore, in.forecastAfter, lat, lon, ap.altFt, ap.arrivalUtc, cfg.turbAltMarginFt);
                if (edr >= cfg.turbCautionEdr) {
                    pe.turbEdr = std::max(pe.turbEdr, edr);
                    pe.turbNearby = true;
                }
            }
        }

        // Icing (V = 0)
        for (double off : {0.0, -cfg.corridorOnPathNm, cfg.corridorOnPathNm}) {
            double lat = 0.0, lon = 0.0;
            lateralOffset(ap.sample.latitude, ap.sample.longitude, ap.sample.trackTrue, off, lat, lon);
            if (icingAtArrival(in.forecastBefore, in.forecastAfter, lat, lon, ap.altFt, ap.arrivalUtc, cfg)) {
                pe.icingOnPath = true;
                break;
            }
        }
        if (!pe.icingOnPath) {
            for (double off : {-cfg.corridorNearbyNm, cfg.corridorNearbyNm}) {
                double lat = 0.0, lon = 0.0;
                lateralOffset(ap.sample.latitude, ap.sample.longitude, ap.sample.trackTrue, off, lat, lon);
                if (icingAtArrival(in.forecastBefore, in.forecastAfter, lat, lon, ap.altFt, ap.arrivalUtc, cfg)) {
                    pe.icingNearby = true;
                    break;
                }
            }
        }
    }

    QList<WatchHazard> detected;
    QList<WatchHazard> clearablePresence; // includes items still above "ends below" hysteresis threshold

    // Helper: join contiguous stretches
    auto collectStretches = [&](auto predicate, auto onStretch) {
        qsizetype start = -1;
        for (qsizetype i = 0; i <= evals.size(); ++i) {
            const bool active = i < evals.size() && predicate(i);
            if (active && start < 0) start = i;
            if (!active && start >= 0) {
                onStretch(start, i - 1);
                start = -1;
            }
        }
    };

    // 4a. Storm stretches (on-path above clear threshold for hysteresis, and nearby)
    collectStretches([&](qsizetype i) { return evals[i].stormOnPath && evals[i].stormCover >= cfg.stormClearCoverPct; },
                     [&](qsizetype a, qsizetype b) {
                         double peakCov = 0.0, maxTop = 0.0, minBase = 1e9;
                         WatchConfidence bestConf = WatchConfidence::Low;
                         for (qsizetype i = a; i <= b; ++i) {
                             peakCov = std::max(peakCov, evals[i].stormCover);
                             maxTop = std::max(maxTop, evals[i].stormTop);
                             minBase = std::min(minBase, evals[i].stormBase);
                             if (static_cast<int>(evals[i].stormConf) > static_cast<int>(bestConf)) bestConf = evals[i].stormConf;
                         }
                         WatchHazard h;
                         h.kind = WatchHazardKind::Storm;
                         h.onPath = true;
                         h.confidence = bestConf;
                         h.fromNm = ahead[a].sample.nm;
                         h.toNm = ahead[b].sample.nm;
                         h.baseFt = minBase < 1e8 ? static_cast<int>(std::lround(minBase / 100.0)) * 100 : 0;
                         h.topFt = static_cast<int>(std::lround(maxTop / 100.0)) * 100;
                         h.value = peakCov;
                         h.distanceAheadNm = std::max(0.0, ahead[a].aheadNm);
                         h.reachedUtc = ahead[a].arrivalUtc;
                         h.movementLine = formatMovementLine(evals[a].stormV, ahead[a].sample.trackTrue);
                         h.title = "Storm on route";
                         const int fromAhead = static_cast<int>(std::lround(ahead[a].aheadNm));
                         const int toAhead = static_cast<int>(std::lround(ahead[b].aheadNm));
                         h.lines << QString("%1 to %2 NM ahead, tops %3, %4 % cover")
                                        .arg(fromAhead).arg(std::max(fromAhead, toAhead)).arg(plainFl(h.topFt)).arg(std::lround(peakCov));
                         if (cfg.useMovement) h.lines << h.movementLine;

                         if (peakCov >= cfg.stormWarningCoverPct) h.level = WatchAlertLevel::Warning;
                         else if (peakCov >= cfg.stormCautionCoverPct) h.level = WatchAlertLevel::Caution;
                         else h.level = WatchAlertLevel::None;

                         clearablePresence << h;
                         if (h.level != WatchAlertLevel::None) detected << h;
                     });

    // Nearby storms (10..20 NM away -> app-only)
    collectStretches([&](qsizetype i) { return evals[i].stormNearby && !evals[i].stormOnPath; },
                     [&](qsizetype a, qsizetype b) {
                         WatchHazard h;
                         h.kind = WatchHazardKind::Storm;
                         h.onPath = false;
                         h.level = WatchAlertLevel::Caution;
                         h.confidence = evals[a].stormConf;
                         h.fromNm = ahead[a].sample.nm;
                         h.toNm = ahead[b].sample.nm;
                         h.distanceAheadNm = std::max(0.0, ahead[a].aheadNm);
                         h.reachedUtc = ahead[a].arrivalUtc;
                         h.title = "Storm passing near route (10-20 NM)";
                         st.nearbyHazards << h;
                     });

    // 4b. Turbulence stretches (V = 0)
    auto nonAdvectedConfidence = [&](const QDateTime& t) {
        if (!hasBothForecasts) return WatchConfidence::Low;
        return (t1.isValid() && t <= t1) ? WatchConfidence::High : WatchConfidence::Medium;
    };

    collectStretches([&](qsizetype i) { return evals[i].turbOnPath && evals[i].turbEdr >= cfg.turbClearEdr; },
                     [&](qsizetype a, qsizetype b) {
                         double peakEdr = 0.0, minAlt = 1e9, maxAlt = 0.0;
                         for (qsizetype i = a; i <= b; ++i) {
                             peakEdr = std::max(peakEdr, evals[i].turbEdr);
                             minAlt = std::min(minAlt, ahead[i].altFt);
                             maxAlt = std::max(maxAlt, ahead[i].altFt);
                         }
                         WatchHazard h;
                         h.kind = WatchHazardKind::Turbulence;
                         h.onPath = true;
                         h.confidence = nonAdvectedConfidence(ahead[a].arrivalUtc);
                         h.fromNm = ahead[a].sample.nm;
                         h.toNm = ahead[b].sample.nm;
                         h.baseFt = std::max(0, static_cast<int>(std::lround((minAlt - cfg.turbAltMarginFt) / 1000.0)) * 1000);
                         h.topFt = static_cast<int>(std::lround((maxAlt + cfg.turbAltMarginFt) / 1000.0)) * 1000;
                         h.value = peakEdr;
                         h.distanceAheadNm = std::max(0.0, ahead[a].aheadNm);
                         h.reachedUtc = ahead[a].arrivalUtc;
                         h.title = peakEdr >= cfg.turbWarningEdr ? "Severe turbulence on route" : "Moderate turbulence on route";
                         const int fromAhead = static_cast<int>(std::lround(ahead[a].aheadNm));
                         const int toAhead = static_cast<int>(std::lround(ahead[b].aheadNm));
                         h.lines << QString("%1 to %2 NM ahead, near %3, EDR %4")
                                        .arg(fromAhead).arg(std::max(fromAhead, toAhead))
                                        .arg(plainFl(static_cast<int>(ahead[a].altFt))).arg(peakEdr, 0, 'f', 2);
                         if (peakEdr >= cfg.turbWarningEdr) h.level = WatchAlertLevel::Warning;
                         else if (peakEdr >= cfg.turbCautionEdr) h.level = WatchAlertLevel::Caution;
                         else h.level = WatchAlertLevel::None;

                         clearablePresence << h;
                         if (h.level != WatchAlertLevel::None) detected << h;
                     });

    // 4c. Icing stretches (>= 20 NM caution, ends below 10 NM)
    collectStretches([&](qsizetype i) { return evals[i].icingOnPath; },
                     [&](qsizetype a, qsizetype b) {
                         const double lengthNm = (ahead[b].sample.nm - ahead[a].sample.nm) + cfg.sampleStepNm;
                         if (lengthNm < cfg.icingClearLengthNm) return;
                         WatchHazard h;
                         h.kind = WatchHazardKind::Icing;
                         h.onPath = true;
                         h.confidence = nonAdvectedConfidence(ahead[a].arrivalUtc);
                         h.fromNm = ahead[a].sample.nm;
                         h.toNm = ahead[b].sample.nm;
                         h.baseFt = static_cast<int>(std::min(ahead[a].altFt, ahead[b].altFt));
                         h.topFt = static_cast<int>(std::max(ahead[a].altFt, ahead[b].altFt));
                         h.value = lengthNm;
                         h.distanceAheadNm = std::max(0.0, ahead[a].aheadNm);
                         h.reachedUtc = ahead[a].arrivalUtc;
                         h.title = "Icing conditions on route";
                         const int fromAhead = static_cast<int>(std::lround(ahead[a].aheadNm));
                         const int toAhead = static_cast<int>(std::lround(ahead[b].aheadNm));
                         h.lines << QString("%1 to %2 NM ahead (%3 NM stretch), cloud 0 to -20 C")
                                        .arg(fromAhead).arg(std::max(fromAhead, toAhead)).arg(std::lround(lengthNm));
                         h.level = lengthNm >= cfg.icingCautionLengthNm ? WatchAlertLevel::Caution : WatchAlertLevel::None;

                         clearablePresence << h;
                         if (h.level != WatchAlertLevel::None) detected << h;
                     });

    // 4d. Destination & alternate airport reports (ceiling/visibility, crosswind with gusts)
    const double destEtaMin = destElapsedMin > 0.0
        ? destElapsedMin
        : (remainingNm / std::max(80.0, avgCruiseGs)) * 60.0;
    const QDateTime destEtaUtc = in.nowUtc.addSecs(static_cast<qint64>(std::lround(destEtaMin * 60.0)));
    const bool withinAirportWindow = destEtaMin <= cfg.airportLookaheadMin;

    for (const RouteWeatherStation& stn : in.airportReports) {
        const bool isArr = !in.arrivalIcao.isEmpty() && stn.icao.compare(in.arrivalIcao, Qt::CaseInsensitive) == 0;
        const bool isAlt = !in.alternateIcao.isEmpty() && stn.icao.compare(in.alternateIcao, Qt::CaseInsensitive) == 0;
        if (!isArr && !isAlt) continue;
        const StationWeather& wx = stn.weather;
        if (wx.metarRaw.isEmpty()) continue;

        // Ceiling / visibility
        const auto visSm = parseVisibilitySm(wx.visibility);
        const bool warnCeil = wx.ceilingFt && *wx.ceilingFt < cfg.airportWarningCeilingFt;
        const bool warnVis = visSm && *visSm < cfg.airportWarningVisSm;
        const bool cautCeil = wx.ceilingFt && *wx.ceilingFt < cfg.airportCautionCeilingFt;
        const bool cautVis = visSm && *visSm < cfg.airportCautionVisSm;
        const bool stillBelowClear =
            (wx.ceilingFt && *wx.ceilingFt < cfg.airportCautionCeilingFt * cfg.airportClearFactor) ||
            (visSm && *visSm < cfg.airportCautionVisSm * cfg.airportClearFactor);

        if (stillBelowClear) {
            WatchHazard h;
            h.kind = WatchHazardKind::AirportCeilingVis;
            h.airportIcao = stn.icao.toUpper();
            h.onPath = withinAirportWindow;
            h.confidence = WatchConfidence::High;
            h.distanceAheadNm = remainingNm;
            h.reachedUtc = destEtaUtc;
            h.level = (warnCeil || warnVis) ? WatchAlertLevel::Warning
                    : (cautCeil || cautVis) ? WatchAlertLevel::Caution : WatchAlertLevel::None;
            h.title = QString("%1 %2 below limits").arg(isArr ? "Destination" : "Alternate", h.airportIcao);
            QStringList bits;
            if (wx.ceilingFt) bits << QString("ceiling %1 ft").arg(*wx.ceilingFt);
            if (visSm) bits << QString("vis %1 SM").arg(*visSm, 0, 'f', 1);
            if (!wx.flightCategory.isEmpty()) bits << wx.flightCategory;
            h.lines << bits.join(", ");
            clearablePresence << h;
            if (h.level != WatchAlertLevel::None) {
                if (withinAirportWindow) detected << h;
                else st.nearbyHazards << h;
            }
        }

        // Crosswind with gusts on planned arrival runway
        if (isArr && in.arrivalRunway && in.maxCrosswindKts > 0 && wx.windDirDegTrue) {
            const int spd = std::max(wx.windSpeedKts, wx.windGustKts.value_or(0));
            const double xw = std::abs(windComponents(in.arrivalRunway->headingTrue, *wx.windDirDegTrue, spd).crosswindKts);
            if (xw >= in.maxCrosswindKts * cfg.crosswindClearFactor) {
                WatchHazard h;
                h.kind = WatchHazardKind::Crosswind;
                h.airportIcao = stn.icao.toUpper();
                h.onPath = withinAirportWindow;
                h.confidence = WatchConfidence::High;
                h.distanceAheadNm = remainingNm;
                h.reachedUtc = destEtaUtc;
                h.value = xw;
                h.level = xw > in.maxCrosswindKts ? WatchAlertLevel::Warning
                        : xw >= in.maxCrosswindKts * cfg.crosswindCautionFactor ? WatchAlertLevel::Caution
                        : WatchAlertLevel::None;
                h.title = QString("Crosswind on %1 RWY %2").arg(h.airportIcao, in.arrivalRunway->ident);
                h.lines << QString("Crosswind %1 kt (limit %2 kt), wind %3")
                               .arg(std::lround(xw)).arg(in.maxCrosswindKts).arg(formatWind(wx));
                clearablePresence << h;
                if (h.level != WatchAlertLevel::None) {
                    if (withinAirportWindow) detected << h;
                    else st.nearbyHazards << h;
                }
            }
        }
    }

    // 4e. Landing fuel with current wind
    if (in.reserveFuelLbs > 0 && in.cruiseFuelFlowLph > 0.0 && in.aircraft.fuelTotalLbs > 0.0 && remainingNm > 1.0) {
        const double hoursRem = destEtaMin / 60.0;
        const double estLandingFuel = in.aircraft.fuelTotalLbs - hoursRem * in.cruiseFuelFlowLph;
        const double cautionLimit = in.reserveFuelLbs + in.contingencyFuelLbs;
        if (estLandingFuel < cautionLimit * cfg.fuelClearFactor) {
            WatchHazard h;
            h.kind = WatchHazardKind::LandingFuel;
            h.onPath = true;
            h.confidence = WatchConfidence::High;
            h.distanceAheadNm = remainingNm;
            h.reachedUtc = destEtaUtc;
            h.value = estLandingFuel;
            h.level = estLandingFuel < in.reserveFuelLbs ? WatchAlertLevel::Warning
                    : estLandingFuel < cautionLimit ? WatchAlertLevel::Caution : WatchAlertLevel::None;
            h.title = "Low estimated landing fuel";
            h.lines << QString("Estimated %1 lb at landing (reserve %2 lb)")
                           .arg(std::lround(std::max(0.0, estLandingFuel))).arg(in.reserveFuelLbs);
            clearablePresence << h;
            if (h.level != WatchAlertLevel::None) detected << h;
        }
    }

    // The route was searched up to here: beyond it a hazard is neither there nor gone.
    double searchedToNm = aircraftNm;
    for (const AheadPoint& ap : std::as_const(ahead)) {
        if (ap.minutesAhead <= cfg.lookaheadMin + 1e-3) searchedToNm = std::max(searchedToNm, ap.sample.nm);
    }

    const auto goesOnBeyond = [&](const WatchHazard& h) {
        return searchedToNm < totalNm - 0.5 && h.toNm >= searchedToNm - 0.5;
    };

    // Check which briefed hazards are now cleared (no alert, app shows "cleared")
    if (in.releasedBriefing.route.isValid() && in.releasedBriefing.route.routeKey == in.missionRouteKey) {
        for (const RouteHazard& bh : in.releasedBriefing.route.hazards) {
            if (bh.toNm <= aircraftNm || bh.toNm > searchedToNm + 0.5) continue; // already passed, or not reached yet
            const WatchHazardKind k = bh.kind == RouteHazard::kStorm ? WatchHazardKind::Storm : WatchHazardKind::Turbulence;
            const bool stillThere = std::any_of(clearablePresence.cbegin(), clearablePresence.cend(), [&](const WatchHazard& c) {
                return sameHazard(k, bh.fromNm, bh.toNm, bh.baseFt, bh.topFt, {},
                                  c.kind, c.fromNm, c.toNm, c.baseFt, c.topFt, {}, cfg.sameHazardDistanceNm);
            });
            if (!stillThere) {
                st.clearedBriefedNotes << QString("Briefed %1 (%2-%3 NM) cleared").arg(bh.kind).arg(bh.fromNm).arg(bh.toNm);
            }
        }
    }

    // Compare each detected hazard against crew knowledge (briefing + existing alerts) and drive lifecycle
    const bool nearGround = in.aircraft.altitudeAglFt < cfg.quietBelowAglFt;
    QList<bool> existingMatched(st.alerts.size(), false);
    // The worst first, then the nearest: that one speaks for all hazards that share an alert
    std::stable_sort(detected.begin(), detected.end(), [](const WatchHazard& a, const WatchHazard& b) {
        return a.level != b.level ? static_cast<int>(a.level) > static_cast<int>(b.level) : a.distanceAheadNm < b.distanceAheadNm;
    });

    for (WatchHazard& h : detected) {
        // Low-confidence hazards stay app-only until confidence rises
        if (h.confidence == WatchConfidence::Low) {
            st.nearbyHazards << h;
            continue;
        }

        // Match against existing non-cleared alerts first
        int idx = -1;
        for (int i = 0; i < st.alerts.size(); ++i) {
            if (st.alerts[i].lifecycle == WatchAlertLifecycle::Cleared) continue;
            if (sameHazard(h.kind, h.fromNm, h.toNm, h.baseFt, h.topFt, h.airportIcao,
                           st.alerts[i].kind, st.alerts[i].fromNm, st.alerts[i].toNm, st.alerts[i].baseFt, st.alerts[i].topFt,
                           st.alerts[i].airportIcao, cfg.sameHazardDistanceNm)) {
                idx = i;
                break;
            }
        }

        if (idx >= 0 && existingMatched[idx]) continue; // another part of what this check has told already

        const BriefingMatch bm = compareWithBriefing(h, in, cfg);
        const double minAhead = std::max(0.0, static_cast<double>(in.nowUtc.secsTo(h.reachedUtc)) / 60.0);

        if (idx < 0) {
            if (!bm.significantChange) continue; // already briefed and unchanged -> stay silent!

            WatchAlert a;
            a.id = QString("%1-%2").arg(toString(h.kind)).arg(st.nextAlertSeq++);
            a.revision = 1;
            a.level = h.level;
            a.confidence = h.confidence;
            a.kind = h.kind;
            a.title = h.title;
            a.lines = h.lines;
            a.note = bm.note;
            a.distanceNm = h.distanceAheadNm;
            a.reachedUtc = h.reachedUtc;
            a.fromNm = h.fromNm;
            a.toNm = h.toNm;
            a.baseFt = h.baseFt;
            a.topFt = h.topFt;
            a.airportIcao = h.airportIcao;
            a.peakValue = h.value;
            a.announcedLengthNm = std::max(0.0, h.toNm - h.fromNm);
            a.endNotSeen = goesOnBeyond(h);
            a.voiceAllowed = !nearGround;

            const bool urgentSkip = (a.level == WatchAlertLevel::Warning && minAhead < cfg.urgentWarningMin);
            if (urgentSkip || cfg.confirmChecks <= 1) {
                if (nearGround && a.level == WatchAlertLevel::Caution) {
                    a.lifecycle = WatchAlertLifecycle::Candidate;
                    a.confirmCount = cfg.confirmChecks;
                } else {
                    a.lifecycle = WatchAlertLifecycle::Active;
                    a.sound = true;
                    out.toSend << a;
                }
            } else {
                a.lifecycle = WatchAlertLifecycle::Candidate;
                a.confirmCount = 1;
            }
            st.alerts << a;
            existingMatched << true;
            continue;
        }

        existingMatched[idx] = true;
        WatchAlert& a = st.alerts[idx];
        a.clearCount = 0;

        const bool escalated = static_cast<int>(h.level) > static_cast<int>(a.level);
        // Against what the crew was told, so that slow growth counts too. A hazard that reaches the end of the searched
        // part only comes into view with the aircraft's own movement: that is no growth.
        const double newLen = std::max(0.0, h.toNm - h.fromNm);
        const bool endNotSeen = goesOnBeyond(h);
        if (a.lifecycle == WatchAlertLifecycle::Candidate || a.endNotSeen || endNotSeen) {
            a.announcedLengthNm = std::max(a.announcedLengthNm, newLen);
        }
        a.endNotSeen = endNotSeen;
        const double oldLen = a.announcedLengthNm;
        const bool grew = (newLen - oldLen) >= cfg.growthMinDeltaNm &&
                          (oldLen <= 0.0 || newLen >= oldLen * (1.0 + cfg.growthRatioThreshold));
        const bool movedSignificantly = std::abs(h.distanceAheadNm - a.distanceNm) >= 15.0 ||
                                        (a.reachedUtc.isValid() && h.reachedUtc.isValid() &&
                                         std::abs(a.reachedUtc.secsTo(h.reachedUtc)) >= 300);

        a.confidence = h.confidence;
        a.title = h.title;
        a.lines = h.lines;
        a.distanceNm = h.distanceAheadNm;
        a.reachedUtc = h.reachedUtc;
        a.fromNm = h.fromNm;
        a.toNm = h.toNm;
        a.baseFt = h.baseFt;
        a.topFt = h.topFt;
        a.peakValue = std::max(a.peakValue, h.value);
        a.voiceAllowed = !nearGround;

        if (a.lifecycle == WatchAlertLifecycle::Candidate) {
            ++a.confirmCount;
            if (escalated) a.level = h.level;
            const bool ready = a.confirmCount >= cfg.confirmChecks || (a.level == WatchAlertLevel::Warning && minAhead < cfg.urgentWarningMin);
            if (ready && !(nearGround && a.level == WatchAlertLevel::Caution)) {
                a.lifecycle = WatchAlertLifecycle::Active;
                a.sound = true;
                out.toSend << a;
            }
        } else if (a.lifecycle == WatchAlertLifecycle::Acknowledged) {
            if (escalated || grew) {
                a.level = std::max(a.level, h.level);
                a.announcedLengthNm = newLen;
                a.lifecycle = WatchAlertLifecycle::Active;
                a.acknowledged = false;
                a.revision++;
                a.sound = true;
                if (escalated) a.note = "Escalated";
                out.toSend << a;
            } else if (movedSignificantly) {
                a.sound = false;
                out.toSend << a; // silent position/countdown update
            }
        } else if (a.lifecycle == WatchAlertLifecycle::Active) {
            bool playSound = false;
            if (escalated || grew) {
                a.level = std::max(a.level, h.level);
                a.announcedLengthNm = newLen;
                a.revision++;
                playSound = true;
            } else if (a.level == WatchAlertLevel::Warning && !a.repeatSent && minAhead <= cfg.repeatWarningMin) {
                a.repeatSent = true;
                playSound = true;
            }
            if (playSound || movedSignificantly) {
                a.sound = playSound;
                out.toSend << a;
            }
        }
    }

    // Handle unmatched alerts: drop unconfirmed candidates, or hysteresis-clear active/acknowledged alerts
    for (int i = st.alerts.size() - 1; i >= 0; --i) {
        if (existingMatched[i]) continue;
        WatchAlert& a = st.alerts[i];
        if (a.lifecycle == WatchAlertLifecycle::Cleared) continue;

        if (a.lifecycle == WatchAlertLifecycle::Candidate) {
            st.alerts.removeAt(i);
            continue;
        }

        // Hysteresis: still above "ends below" limit -> keep open silently
        const bool stillAboveClear = std::any_of(clearablePresence.cbegin(), clearablePresence.cend(), [&](const WatchHazard& c) {
            return sameHazard(a.kind, a.fromNm, a.toNm, a.baseFt, a.topFt, a.airportIcao,
                              c.kind, c.fromNm, c.toNm, c.baseFt, c.topFt, c.airportIcao, cfg.sameHazardDistanceNm);
        });
        if (stillAboveClear) {
            a.clearCount = 0;
            continue;
        }

        ++a.clearCount;
        if (a.clearCount >= cfg.clearChecks) {
            const bool passed = (a.kind == WatchHazardKind::Storm || a.kind == WatchHazardKind::Turbulence || a.kind == WatchHazardKind::Icing) &&
                                a.toNm <= aircraftNm;
            a.lifecycle = WatchAlertLifecycle::Cleared;
            a.clearedUtc = in.nowUtc;
            a.clearReason = passed ? "passed" : "improved";
            a.sound = false;
            out.toClear << qMakePair(a.id, a.clearReason);
        }
    }

    // Single sound rule: if several alerts fire in one check, only the highest level carries sound = true
    WatchAlertLevel maxSound = WatchAlertLevel::None;
    int soundIdx = -1;
    for (int i = 0; i < out.toSend.size(); ++i) {
        if (!out.toSend[i].sound) continue;
        if (static_cast<int>(out.toSend[i].level) > static_cast<int>(maxSound)) {
            maxSound = out.toSend[i].level;
            soundIdx = i;
        }
    }
    for (int i = 0; i < out.toSend.size(); ++i) out.toSend[i].sound = (i == soundIdx);
    out.soundLevel = maxSound;

    return out;
}

} // namespace apron
