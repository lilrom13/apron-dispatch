#pragma once

#include "Models.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

// One usable runway direction ("27" of runway 09/27).
struct RunwayEnd {
    QString ident;
    QString oppositeIdent;
    double headingTrue = 0.0;
    bool headingEstimated = false; // derived from the runway number, not surveyed data
    int lengthFt = 0;              // full length, used as takeoff run available
    int landingDistanceFt = 0;     // length minus this end's displaced threshold
    int widthFt = 0;
    QString surface;
    std::optional<int> elevationFt;
};

struct RunwaySurface {
    bool wet = false;
    bool snowOrIce = false; // the runway may be covered, which only a runway report can tell
};
// Rain or snow falling at the airport now, from the METAR.
// By the code of OurAirports; one that is not known counts as paved.
bool isPavedRunway(const QString& surface);

RunwaySurface surfaceFromMetar(const QString& metarRaw);
// Engines and wings can ice up on the ground: 10 C or colder with rain, snow or fog, the usual definition.
bool icingOnGround(const StationWeather& weather);

struct WindComponents {
    int headwindKts = 0;   // negative = tailwind
    int crosswindKts = 0;  // absolute value
    bool fromRight = false;
    bool isTailwind() const { return headwindKts < 0; }
    int tailwindKts() const { return headwindKts < 0 ? -headwindKts : 0; }
};

// How the planned runway was chosen.
enum class RunwaySource { None, Planned, FlightPlan, BestWind, Longest };
QString toString(RunwaySource source);

struct RunwaySelection {
    std::optional<RunwayEnd> end;
    RunwaySource source = RunwaySource::None;
};

// "RW27", "27 ", "rwy 09l" -> "27", "09L"
QString normalizeRunwayIdent(const QString& ident);
QString runwayNumber(const QString& ident); // "04L"; empty for a helipad or a runway named by a direction

// The parts of a route between its airports, in upper case: "LFML/31R MTL UN852 LFPO" -> MTL, UN852.
QStringList routeWithoutAirports(const QString& route, const QString& departureIcao, const QString& arrivalIcao);

// All directions of all open runways. Headings are estimated from the ident when missing.
QList<RunwayEnd> runwayEnds(const Airport& airport);
std::optional<RunwayEnd> findRunwayEnd(const Airport& airport, const QString& ident);

// Longest open runway: from runway data when present, otherwise the manual value.
std::optional<int> longestRunwayFt(const Airport& airport);

// Slope along the runway from this end: positive = uphill. Empty without the elevation of both ends.
std::optional<double> runwaySlopePercent(const Airport& airport, const RunwayEnd& end);

WindComponents windComponents(double runwayHeadingTrue, int windDirTrue, int windSpeedKts);

// Picks the runway: explicit plan > flight-plan runway > best headwind (if wind known) > longest.
// Automatic choices prefer runways at least preferMinLengthFt long (takeoff run, or landing
// distance when forLanding) when the airport has any.
RunwaySelection selectRunway(
    const Airport& airport,
    const QString& plannedIdent,
    const QString& flightPlanIdent,
    const StationWeather* weather,
    int preferMinLengthFt = 0,
    bool forLanding = false
);

} // namespace apron
