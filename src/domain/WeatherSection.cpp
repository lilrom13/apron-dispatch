#include "WeatherSection.h"

#include "AviationCalc.h"
#include "Geo.h"
#include "RouteWeather.h"
#include "RunwayPlanning.h"
#include "Language.h"

#include <QStringList>
#include <algorithm>
#include <cmath>

namespace apron {

QString weatherSourceLine(const WeatherBriefing& briefing) {
    if (briefing.stations.isEmpty()) return tl("Not fetched");
    const QDateTime fetched = parseUtcDateTime(briefing.fetchedAtUtc);
    const QString at = fetched.isValid() ? tl(", fetched ") + formatUtcTimeOnly(fetched) : QString();
    if (briefing.source.isEmpty()) return tl("Real world (aviationweather.gov)") + at;
    return (briefing.source.startsWith("X-Plane", Qt::CaseInsensitive) ? briefing.source : "X-Plane: " + briefing.source) + at;
}

static QString windPart(const WindComponents& w) {
    const QString along = w.headwindKts >= 0 ? tl("head %1 kt").arg(w.headwindKts) : tl("TAIL %1 kt").arg(w.tailwindKts());
    if (w.crosswindKts == 0) return along;
    return tl("%1, cross %2 kt %3").arg(along).arg(w.crosswindKts).arg(w.fromRight ? tl("R", "side") : tl("L", "side"));
}

QString recommendedRunwayText(const Airport& airport, const StationWeather* weather, bool forLanding,
                              int preferMinLengthFt, const QString& plannedIdent) {
    const RunwaySelection best = selectRunway(airport, {}, {}, weather, preferMinLengthFt, forLanding);
    if (!best.end) return tl("no runway data");
    QString text = "RWY " + best.end->ident;
    if (best.source == RunwaySource::BestWind && weather && weather->windDirDegTrue) {
        text += "  " + windPart(windComponents(best.end->headingTrue, *weather->windDirDegTrue, weather->windSpeedKts));
    } else {
        text += weather && (weather->windVariable || weather->windSpeedKts == 0) && !weather->metarRaw.isEmpty()
                    ? tl("  (calm or variable wind: longest)") : tl("  (no wind: longest)");
    }
    const QString planned = normalizeRunwayIdent(plannedIdent);
    if (!planned.isEmpty() && planned != best.end->ident) text += tl("  (planned %1)").arg(planned);
    return text;
}

QString stationWeatherLine(const QString& role, const Airport& airport, const StationWeather* weather,
                           const QString& runwayText) {
    const bool reported = weather && !weather->metarRaw.isEmpty();
    const QString cat = reported && !weather->flightCategory.isEmpty() ? weather->flightCategory : QString("---");
    const QString wind = reported ? formatWind(*weather) : tl("no report");
    return QString("%1 %2  %3  %4  %5").arg(role, airport.icao.leftJustified(4), cat.leftJustified(4), wind.leftJustified(12), runwayText);
}

QString hazardLocationText(const RouteHazard& h, const QString& departureIcao, const QList<RouteWaypoint>& waypoints) {
    const QString stretch = h.toNm > h.fromNm ? QString("%1-%2 NM").arg(h.fromNm).arg(h.toNm) : QString("%1 NM").arg(h.fromNm);
    QString where = tl("%1 after %2").arg(stretch, departureIcao.isEmpty() ? tl("departure") : departureIcao);

    // The waypoint nearest the middle of the stretch, counted along the route
    constexpr double kNearNm = 30.0;
    const double middle = (h.fromNm + h.toNm) / 2.0;
    double along = 0.0;
    double bestGap = kNearNm + (h.toNm - h.fromNm) / 2.0;
    QString nearest;
    for (int i = 0; i < waypoints.size(); ++i) {
        if (i > 0) {
            along += geo::greatCircleNm(waypoints[i - 1].latitude, waypoints[i - 1].longitude,
                                        waypoints[i].latitude, waypoints[i].longitude);
        }
        const RouteWaypoint& wp = waypoints[i];
        if (wp.type.compare("AIRPORT", Qt::CaseInsensitive) == 0 || wp.ident.isEmpty()) continue;
        const double gap = std::abs(along - middle);
        if (gap <= bestGap) {
            bestGap = gap;
            nearest = wp.ident;
        }
    }
    if (!nearest.isEmpty()) where += tl(", near ") + nearest;

    if (h.kind == RouteHazard::kStorm) {
        return tl("Storms %1, tops %2, up to %3 % of the area").arg(where, formatLevel(h.topFt)).arg(std::lround(h.value));
    }
    const QString level = h.topFt > h.baseFt ? formatLevel(h.baseFt) + tl(" to ") + formatLevel(h.topFt) : formatLevel(h.baseFt);
    return tl("%1 turbulence %2, %3").arg(h.severe ? tl("SEVERE") : tl("Moderate"), where, level);
}

namespace {

// Headwind plus a penalty for the distance flown in hazards, in knots: 1 kt per 4 NM of moderate turbulence,
// 2 kt per NM of storms or severe turbulence. Crossing a layer in the climb costs little, cruising in it a lot.
struct LevelScore {
    int headwindKts = 0;
    int hazards = 0;
    double penaltyKts = 0.0;
    int score() const { return headwindKts + static_cast<int>(std::lround(penaltyKts)); }
};

LevelScore scoreLevel(const RouteForecast& forecast, const FlightPath& planned, int altitudeFt) {
    FlightPath path = planned;
    if (planned.cruiseFt > 0) {
        const double scale = static_cast<double>(altitudeFt) / planned.cruiseFt;
        path.climbNm = planned.climbNm * scale;
        path.descentNm = planned.descentNm * scale;
    }
    path.cruiseFt = altitudeFt;
    LevelScore s;
    if (const auto wind = routeWindAt(forecast, altitudeFt)) s.headwindKts = wind->headwindKts;
    for (const RouteHazard& h : hazardsAlong(forecast, path)) {
        ++s.hazards;
        const int nm = h.toNm - h.fromNm + 1;
        s.penaltyKts += (h.severe || h.kind == RouteHazard::kStorm) ? 2.0 * nm : nm / 4.0;
    }
    return s;
}

} // namespace

std::optional<LevelAdvice> recommendCruiseLevel(const RouteForecast& forecast, const FlightPath& planned,
                                                int initialBearingTrue, int maxAltitudeFt) {
    if (!forecast.isValid() || planned.cruiseFt <= 0 || planned.totalNm <= 0.0) return std::nullopt;
    const LevelScore atPlanned = scoreLevel(forecast, planned, planned.cruiseFt);
    LevelAdvice advice;
    advice.plannedFt = advice.altitudeFt = planned.cruiseFt;
    advice.plannedHeadwindKts = advice.headwindKts = atPlanned.headwindKts;
    advice.plannedHazards = advice.hazards = atPlanned.hazards;

    // The levels of the direction of flight, within the forecast, with some cruise left on the route
    const bool eastbound = ((initialBearingTrue % 360) + 360) % 360 < 180;
    // Further from the planned level the speed and the fuel flow change more than the wind
    constexpr int kSearchFt = 6000;
    const int lowest = std::max({3000, forecast.winds.first().altitudeFt, planned.cruiseFt - kSearchFt});
    const int highest = std::min({std::max(maxAltitudeFt, planned.cruiseFt), forecast.winds.last().altitudeFt, planned.cruiseFt + kSearchFt});
    const double climbAndDescentPerFt = (planned.climbNm + planned.descentNm) / planned.cruiseFt;
    constexpr int kWorthKts = 5;
    int bestScore = atPlanned.score() - kWorthKts + 1; // another level must be better by kWorthKts
    // 2,000 ft apart for one direction up to FL410, then 4,000 ft: FL430 and 470 to the west, FL450 and 490 to the east
    const auto nextLevel = [](int ft) { return ft + (ft < 40000 ? 2000 : ft == 40000 ? 3000 : 4000); };
    for (int alt = eastbound ? 3000 : 4000; alt <= highest; alt = nextLevel(alt)) {
        if (alt < lowest || alt == planned.cruiseFt) continue;
        if (climbAndDescentPerFt * alt > planned.totalNm * 0.8) break;
        const LevelScore s = scoreLevel(forecast, planned, alt);
        const bool better = s.score() < bestScore ||
                            (s.score() == bestScore && !advice.isPlanned() &&
                             std::abs(alt - planned.cruiseFt) < std::abs(advice.altitudeFt - planned.cruiseFt));
        if (!better) continue;
        bestScore = s.score();
        advice.altitudeFt = alt;
        advice.headwindKts = s.headwindKts;
        advice.hazards = s.hazards;
    }
    return advice;
}

static QString windAndHazards(int headwindKts, int hazards) {
    const QString wind = headwindKts == 0 ? tl("no head- or tailwind")
        : QString("%1 %2 kt").arg(headwindKts > 0 ? tl("headwind", "level") : tl("tailwind", "level")).arg(std::abs(headwindKts));
    const QString haz = hazards == 0 ? tl("no hazards") : tl("%1 hazard%2").arg(hazards).arg(hazards == 1 ? "" : "s");
    return wind + ", " + haz;
}

QString levelAdviceText(const LevelAdvice& a) {
    if (a.isPlanned()) {
        return tl("%1 (planned) recommended: %2.").arg(formatLevel(a.altitudeFt), windAndHazards(a.headwindKts, a.hazards));
    }
    return tl("%1 recommended: %2 (planned %3: %4).")
        .arg(formatLevel(a.altitudeFt), windAndHazards(a.headwindKts, a.hazards), formatLevel(a.plannedFt),
             windAndHazards(a.plannedHeadwindKts, a.plannedHazards));
}

} // namespace apron
