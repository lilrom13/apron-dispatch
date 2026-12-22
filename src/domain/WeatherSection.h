#pragma once

#include "Models.h"

#include <QList>
#include <QString>
#include <optional>

namespace apron {

// What the Weather section of the mission form says: where the weather came from, the airports with their
// flight category and the runway for the wind, where the hazards of the route are, and the cruise level.

// "X-Plane: real weather of 22 Dec 14:00Z" / "Real world (aviationweather.gov), fetched 14:05Z" / "Not fetched".
QString weatherSourceLine(const WeatherBriefing& briefing);

// The runway for the wind, whatever runway is planned: "RWY 31R  head 12 kt, cross 4 kt R".
// Adds "(planned 13L)" when another runway is planned. Without a wind: the longest runway, said so.
QString recommendedRunwayText(const Airport& airport, const StationWeather* weather, bool forLanding,
                              int preferMinLengthFt, const QString& plannedIdent);

// "DEP LFML  VFR   310/12KT G20" then the runway. role: DEP, ARR or ALT.
QString stationWeatherLine(const QString& role, const Airport& airport, const StationWeather* weather,
                           const QString& runwayText);

// Where a hazard of the route is: "Storms 120-180 NM after LFML, near MTL, tops FL340, up to 40 % of the area".
// The nearest waypoint of the route, when it has one within the stretch or 30 NM of it.
QString hazardLocationText(const RouteHazard& hazard, const QString& departureIcao, const QList<RouteWaypoint>& waypoints);

struct LevelAdvice {
    int altitudeFt = 0;        // recommended
    int headwindKts = 0;       // there, negative = tailwind
    int hazards = 0;           // stretches of storms or turbulence met at that level
    int plannedFt = 0;
    int plannedHeadwindKts = 0;
    int plannedHazards = 0;
    bool isPlanned() const { return altitudeFt == plannedFt; }
};

// The cruise level with the least headwind and the fewest hazards, for the direction of flight (odd
// thousands eastbound, even westbound), within 6,000 ft of the planned one, no higher than maxAltitudeFt and low enough to be reached on the
// route. The planned level is kept unless another is better by 5 kt or more. Nothing without a forecast.
std::optional<LevelAdvice> recommendCruiseLevel(const RouteForecast& forecast, const FlightPath& planned,
                                                int initialBearingTrue, int maxAltitudeFt);

// "FL230 recommended: tailwind 8 kt, no hazards (planned FL250: headwind 14 kt, 1 hazard)."
QString levelAdviceText(const LevelAdvice& advice);

} // namespace apron
