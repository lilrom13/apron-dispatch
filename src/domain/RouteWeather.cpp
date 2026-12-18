#include "RouteWeather.h"
#include "Geo.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace apron {

namespace {

constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
constexpr int kTurbulenceReachFt = 2000;
constexpr int kTurbulenceLowestFt = 10000;

double interpolate(const ForecastGrid& grid, const RouteSample& p) {
    return grid.isValid() ? grid.sample(p.latitude, p.longitude) : std::numeric_limits<double>::quiet_NaN();
}

float nearest(const ForecastGrid& grid, const RouteSample& p) {
    return grid.isValid() ? grid.nearest(grid.row(p.latitude), grid.column(p.longitude)) : kNone;
}

void readWindAndTemperature(RouteCrossSection& s, const WeatherFieldSource& source) {
    const int levels = static_cast<int>(weatherLayerInfo(WeatherLayer::Wind).levels.size());
    for (int level = 0; level < levels; ++level) {
        const WeatherFieldPtr wind = source(WeatherLayer::Wind, level);
        if (!wind) continue;
        const WeatherFieldPtr temperature = source(WeatherLayer::Temperature, level);
        const int pressure = altitudeLevelPa(level);
        s.altitudesFt << (pressure > 0 ? static_cast<int>(std::lround(isaPressureAltitudeFt(pressure) / 100.0)) * 100 : 0);
        for (const RouteSample& p : s.points) {
            const double east = interpolate(wind->windEast, p);
            const double north = interpolate(wind->windNorth, p);
            const double track = geo::toRad(p.trackTrue);
            s.headwindKts << static_cast<float>(-(east * std::sin(track) + north * std::cos(track)));
            if (std::isfinite(east) && std::isfinite(north)) {
                s.windDirDeg << static_cast<float>(geo::normalizeDeg(geo::toDeg(std::atan2(-east, -north))));
                s.windSpeedKts << static_cast<float>(std::hypot(east, north));
            } else {
                s.windDirDeg << kNone;
                s.windSpeedKts << kNone;
            }
            s.tempC << (temperature ? static_cast<float>(interpolate(temperature->values, p)) : kNone);
        }
    }
}

void readTurbulence(RouteCrossSection& s, const WeatherFieldSource& source) {
    const int levels = static_cast<int>(weatherLayerInfo(WeatherLayer::Turbulence).levels.size());
    for (int altitude : s.altitudesFt) {
        const int level = static_cast<int>(std::lround((altitude - kTurbulenceLowestFt) / 1000.0));
        const WeatherFieldPtr field = level >= 0 && level < levels ? source(WeatherLayer::Turbulence, level) : nullptr;
        for (const RouteSample& p : s.points) {
            s.turbulenceEdr << (field ? static_cast<float>(interpolate(field->values, p)) : kNone);
        }
    }
}

void readClouds(RouteCrossSection& s, const WeatherFieldSource& source) {
    QList<CloudSpan>* layers[] = {&s.lowCloud, &s.midCloud, &s.highCloud};
    for (int i = 0; i < 3; ++i) {
        const WeatherFieldPtr cover = source(WeatherLayer::CloudCover, i + 1);
        const WeatherFieldPtr base = source(WeatherLayer::CloudBase, i + 1);
        const WeatherFieldPtr top = source(WeatherLayer::CloudTops, i + 1);
        for (const RouteSample& p : s.points) {
            CloudSpan span;
            if (cover && base && top) {
                span.baseFt = nearest(base->values, p);
                span.topFt = nearest(top->values, p);
                if (!std::isnan(span.baseFt) && !std::isnan(span.topFt)) {
                    span.baseFt = std::max(0.0f, span.baseFt);
                    span.coverPct = static_cast<float>(interpolate(cover->values, p));
                }
            }
            layers[i]->append(span.present() ? span : CloudSpan{});
        }
    }
    const WeatherFieldPtr storms = source(WeatherLayer::Storms, 0);
    for (const RouteSample& p : s.points) {
        CloudSpan span;
        if (storms) {
            span.baseFt = nearest(storms->stormBaseFt, p);
            span.topFt = nearest(storms->values, p);
            const float cover = nearest(storms->stormCoverPct, p);
            if (!std::isnan(span.topFt) && !std::isnan(cover)) {
                if (std::isnan(span.baseFt)) span.baseFt = 0.0f;
                span.coverPct = cover;
            }
        }
        s.storms << (span.present() ? span : CloudSpan{});
    }
}

// Collects neighbouring points that pass into one stretch.
template <typename Passes, typename Finish>
void forEachStretch(const RouteCrossSection& s, Passes passes, Finish finish) {
    qsizetype start = -1;
    for (qsizetype i = 0; i <= s.points.size(); ++i) {
        const bool in = i < s.points.size() && passes(i);
        if (in && start < 0) start = i;
        if (!in && start >= 0) {
            finish(start, i - 1);
            start = -1;
        }
    }
}

int roundTo(double value, int step) { return static_cast<int>(std::lround(value / step)) * step; }

} // namespace

QList<RouteSample> sampleRoute(const QList<RouteNode>& nodes, double stepNm, int maxPoints) {
    QList<RouteSample> out;
    if (nodes.size() < 2) return out;
    const double total = nodes.last().cumulativeNm;
    if (total <= 0.0) return out;
    const int count = std::clamp(static_cast<int>(std::ceil(total / std::max(0.1, stepNm))), 1, std::max(1, maxPoints - 1));
    qsizetype leg = 0;
    for (int i = 0; i <= count; ++i) {
        RouteSample p;
        p.nm = total * i / count;
        while (leg + 2 < nodes.size() && p.nm > nodes[leg + 1].cumulativeNm) ++leg;
        const RouteNode& a = nodes[leg];
        const RouteNode& b = nodes[leg + 1];
        const double length = b.cumulativeNm - a.cumulativeNm;
        const double f = length > 0.0 ? std::clamp((p.nm - a.cumulativeNm) / length, 0.0, 1.0) : 0.0;
        geo::greatCirclePoint(a.latitude, a.longitude, b.latitude, b.longitude, f, p.latitude, p.longitude);
        p.trackTrue = f < 0.999 ? geo::initialBearingDeg(p.latitude, p.longitude, b.latitude, b.longitude)
                                : geo::normalizeDeg(geo::initialBearingDeg(b.latitude, b.longitude, a.latitude, a.longitude) + 180.0);
        out << p;
    }
    return out;
}

RouteCrossSection buildRouteCrossSection(const QList<RouteNode>& nodes, const WeatherFieldSource& source) {
    RouteCrossSection s;
    s.points = sampleRoute(nodes);
    if (s.points.isEmpty()) return s;
    readWindAndTemperature(s, source);
    if (s.altitudesFt.isEmpty()) return s;
    readTurbulence(s, source);
    readClouds(s, source);
    if (const WeatherFieldPtr cover = source(WeatherLayer::CloudCover, 0)) s.validUtc = cover->validUtc;
    const WeatherFieldPtr rain = source(WeatherLayer::Rain, 0);
    for (const RouteSample& p : s.points) s.rainMmPerHour << (rain ? static_cast<float>(interpolate(rain->values, p)) : kNone);
    return s;
}

RouteForecast summarizeRoute(const RouteCrossSection& s, const QString& routeKey) {
    RouteForecast out;
    if (!s.isValid()) return out;
    out.validUtc = s.validUtc.toUTC().toString("yyyy-MM-ddTHH:mmZ");
    out.routeKey = routeKey;

    for (qsizetype a = 0; a < s.altitudesFt.size(); ++a) {
        double head = 0.0, temperature = 0.0;
        int heads = 0, temperatures = 0;
        for (qsizetype i = 0; i < s.points.size(); ++i) {
            const float h = s.headwindKts[s.index(a, i)];
            const float t = s.tempC[s.index(a, i)];
            if (!std::isnan(h)) { head += h; ++heads; }
            if (!std::isnan(t)) { temperature += t; ++temperatures; }
        }
        if (heads == 0) continue;
        RouteWind wind;
        wind.altitudeFt = s.altitudesFt[a];
        wind.headwindKts = static_cast<int>(std::lround(head / heads));
        if (temperatures > 0) wind.tempC = static_cast<int>(std::lround(temperature / temperatures));
        out.winds << wind;
    }

    forEachStretch(s, [&](qsizetype i) { return s.storms[i].coverPct >= kStormCoverPct; },
                   [&](qsizetype from, qsizetype to) {
        RouteHazard h;
        h.kind = RouteHazard::kStorm;
        h.fromNm = static_cast<int>(std::lround(s.points[from].nm));
        h.toNm = static_cast<int>(std::lround(s.points[to].nm));
        float base = s.storms[from].baseFt, top = 0.0f, cover = 0.0f;
        for (qsizetype i = from; i <= to; ++i) {
            base = std::min(base, s.storms[i].baseFt);
            top = std::max(top, s.storms[i].topFt);
            cover = std::max(cover, s.storms[i].coverPct);
        }
        h.baseFt = roundTo(base, 100);
        h.topFt = roundTo(top, 100);
        h.value = std::round(cover);
        out.hazards << h;
    });
    for (qsizetype a = 0; a < s.altitudesFt.size(); ++a) {
        forEachStretch(s, [&](qsizetype i) { return s.turbulenceEdr[s.index(a, i)] >= kModerateEdr; },
                       [&](qsizetype from, qsizetype to) {
            RouteHazard h;
            h.kind = RouteHazard::kTurbulence;
            h.fromNm = static_cast<int>(std::lround(s.points[from].nm));
            h.toNm = static_cast<int>(std::lround(s.points[to].nm));
            h.baseFt = h.topFt = s.altitudesFt[a];
            for (qsizetype i = from; i <= to; ++i) h.value = std::max<double>(h.value, s.turbulenceEdr[s.index(a, i)]);
            h.value = std::round(h.value * 100.0) / 100.0;
            h.severe = h.value >= kSevereEdr;
            out.hazards << h;
        });
    }
    return out;
}

QString routeKeyOf(const Mission& m) {
    const ProposedRoute& r = m.proposedRoute;
    return QString("%1|%2|%3").arg(m.departureAirportId, m.arrivalAirportId,
                                   r.hasRoute ? QString("%1|%2").arg(r.routeDistanceNm).arg(r.routeString) : QString());
}

std::optional<RouteWind> routeWindAt(const RouteForecast& forecast, int altitudeFt) {
    if (forecast.winds.isEmpty()) return std::nullopt;
    const RouteWind* below = &forecast.winds.first();
    const RouteWind* above = &forecast.winds.last();
    for (const RouteWind& w : forecast.winds) { // ascending
        if (w.altitudeFt <= altitudeFt) below = &w;
        if (w.altitudeFt >= altitudeFt) { above = &w; break; }
    }
    const int span = above->altitudeFt - below->altitudeFt;
    const double f = span > 0 ? std::clamp(static_cast<double>(altitudeFt - below->altitudeFt) / span, 0.0, 1.0) : 0.0;
    RouteWind out;
    out.altitudeFt = altitudeFt;
    out.headwindKts = static_cast<int>(std::lround(below->headwindKts + (above->headwindKts - below->headwindKts) * f));
    if (below->tempC && above->tempC) out.tempC = static_cast<int>(std::lround(*below->tempC + (*above->tempC - *below->tempC) * f));
    return out;
}

QList<RouteHazard> hazardsAlong(const RouteForecast& forecast, const FlightPath& path) {
    QList<RouteHazard> out;
    // The same turbulence usually shows at two levels: one entry with the higher value
    const auto add = [&out](RouteHazard h) {
        if (h.kind != RouteHazard::kStorm) {
            out.removeIf([&h](const RouteHazard& o) {
                if (o.kind != h.kind || o.fromNm > h.toNm || h.fromNm > o.toNm) return false;
                h.fromNm = std::min(o.fromNm, h.fromNm);
                h.toNm = std::max(o.toNm, h.toNm);
                h.baseFt = std::min(o.baseFt, h.baseFt);
                h.topFt = std::max(o.topFt, h.topFt);
                h.value = std::max(o.value, h.value);
                h.severe = o.severe || h.severe;
                return true;
            });
        }
        out << h;
    };
    for (const RouteHazard& h : forecast.hazards) {
        const bool storm = h.kind == RouteHazard::kStorm;
        const auto meets = [&](int nm) {
            const double altitude = path.altitudeAt(nm);
            return storm ? altitude <= h.topFt + kTurbulenceReachFt : std::abs(altitude - h.baseFt) <= kTurbulenceReachFt;
        };
        // Only the parts that are flown through: a layer below the cruise is crossed in the climb and again in the descent
        for (int nm = h.fromNm; nm <= h.toNm; ++nm) {
            if (!meets(nm)) continue;
            RouteHazard part = h;
            part.fromNm = nm;
            while (nm < h.toNm && meets(nm + 1)) ++nm;
            part.toNm = nm;
            add(part);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const RouteHazard& a, const RouteHazard& b) { return a.fromNm < b.fromNm; });
    return out;
}

QString formatLevel(int altitudeFt) {
    return altitudeFt >= 18000 ? QString("FL%1").arg(altitudeFt / 100, 3, 10, QChar('0')) : QString("%1 FT").arg(altitudeFt);
}

QString routeWindText(const RouteForecast& forecast, int altitudeFt) {
    const auto wind = routeWindAt(forecast, altitudeFt);
    if (!wind) return "No wind forecast";
    QString text = QString("%1: %2").arg(formatLevel(altitudeFt), wind->headwindKts == 0 ? QString("no head- or tailwind")
        : QString("%1 %2 kt").arg(wind->headwindKts > 0 ? "headwind" : "tailwind").arg(std::abs(wind->headwindKts)));
    if (wind->tempC) {
        const int deviation = *wind->tempC - static_cast<int>(std::lround(geo::isaTempC(altitudeFt)));
        text += QString(", %1 °C (ISA %2%3)").arg(*wind->tempC).arg(deviation < 0 ? "" : "+").arg(deviation);
    }
    return text;
}

QString hazardText(const RouteHazard& h) {
    const QString where = h.toNm > h.fromNm ? QString("from %1 to %2 NM").arg(h.fromNm).arg(h.toNm) : QString("at %1 NM").arg(h.fromNm);
    if (h.kind == RouteHazard::kStorm) {
        return QString("Storms %1, tops %2, on up to %3 % of the area.").arg(where, formatLevel(h.topFt)).arg(std::lround(h.value));
    }
    const QString level = h.topFt > h.baseFt ? formatLevel(h.baseFt) + " to " + formatLevel(h.topFt) : formatLevel(h.baseFt);
    return QString("%1 turbulence %2 at %3.").arg(h.severe ? "Severe" : "Moderate", where, level);
}

} // namespace apron
