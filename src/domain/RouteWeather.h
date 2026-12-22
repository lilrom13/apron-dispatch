#pragma once

#include "FlightTracking.h"
#include "Models.h"
#include "WeatherLayers.h"

#include <QList>
#include <functional>

namespace apron {

// The weather along a route from X-Plane's world-wide forecast: a side view (altitude against distance), and the
// summary of it that a mission keeps (RouteForecast in Models.h).

// From these values on it counts as a hazard, and is drawn.
constexpr float kModerateEdr = 0.20f;
constexpr float kSevereEdr = 0.45f;
constexpr float kStormCoverPct = 10.0f; // less is an isolated cell somewhere in the grid square

struct RouteSample {
    double nm = 0.0; // from the departure
    double latitude = 0.0;
    double longitude = 0.0;
    double trackTrue = 0.0;
};

// Evenly spaced points, with the first and the last point of the route. At most maxPoints.
QList<RouteSample> sampleRoute(const QList<RouteNode>& nodes, double stepNm = 10.0, int maxPoints = 240);

struct CloudSpan {
    float baseFt = 0.0f;
    float topFt = 0.0f;
    float coverPct = 0.0f; // 0: no cloud
    bool present() const { return coverPct > 0.0f && topFt > baseFt; }
};

struct RouteCrossSection {
    QDateTime validUtc;
    QList<RouteSample> points;
    // Rows by altitude, one value per point. NaN where the files have none.
    QList<int> altitudesFt; // ascending
    QList<float> headwindKts;
    QList<float> tempC;
    // The same, at the levels of the turbulence files: every 1,000 ft, closer than the winds
    QList<int> turbulenceAltitudesFt; // ascending
    QList<float> turbulenceEdr;
    // By point
    QList<CloudSpan> lowCloud;
    QList<CloudSpan> midCloud;
    QList<CloudSpan> highCloud;
    QList<CloudSpan> storms;
    QList<float> rainMmPerHour;
    // Rows by altitude, one value per point (for meteorological wind barbs on vertical profile charts).
    QList<float> windDirDeg;
    QList<float> windSpeedKts;

    bool isValid() const {
        if (points.size() < 2 || altitudesFt.isEmpty()) return false;
        const qsizetype nPts = points.size();
        const qsizetype nCells = altitudesFt.size() * nPts;
        if (turbulenceEdr.size() != turbulenceAltitudesFt.size() * nPts) return false;
        auto ok2d = [nCells](const auto& v) { return v.isEmpty() || v.size() == nCells; };
        auto ok1d = [nPts](const auto& v) { return v.isEmpty() || v.size() == nPts; };
        return ok2d(headwindKts) && ok2d(tempC) && ok2d(windDirDeg) && ok2d(windSpeedKts) &&
               ok1d(lowCloud) && ok1d(midCloud) && ok1d(highCloud) && ok1d(storms) && ok1d(rainMmPerHour);
    }
    double totalNm() const { return points.isEmpty() ? 0.0 : points.last().nm; }
    qsizetype index(qsizetype altitude, qsizetype point) const { return altitude * points.size() + point; }
};

// Gives one layer at one level, or null when there is no file. Called many times, so it should remember them.
using WeatherFieldSource = std::function<WeatherFieldPtr(WeatherLayer layer, int level)>;

RouteCrossSection buildRouteCrossSection(const QList<RouteNode>& nodes, const WeatherFieldSource& source);

// Average wind and temperature per altitude, and the stretches with storms or turbulence.
RouteForecast summarizeRoute(const RouteCrossSection& section, const QString& routeKey);

// Which route a forecast was made for. It is not used for a mission that has been changed since.
QString routeKeyOf(const Mission& mission);

// Wind and temperature at an altitude, between the two nearest levels. Nothing when the forecast has no winds.
std::optional<RouteWind> routeWindAt(const RouteForecast& forecast, int altitudeFt);

// Storms that reach the flight path, and turbulence within 2,000 ft of it, in the climb and the descent too.
QList<RouteHazard> hazardsAlong(const RouteForecast& forecast, const FlightPath& path);

// "FL350: headwind 42 kt, -54 °C (ISA +3)"
QString routeWindText(const RouteForecast& forecast, int altitudeFt);
// "Storms from 120 to 180 NM, tops FL340, on up to 40 % of the area."
QString hazardText(const RouteHazard& hazard);

// "FL350", "4500 FT"
QString formatLevel(int altitudeFt);

} // namespace apron
