#pragma once

#include "AviationCalc.h"
#include "Debrief.h"
#include "FlightTracking.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

struct NavLogRow {
    QString ident;
    QString airway;        // empty for the departure and for a direct leg
    int trackTrue = 0;     // from the point before; 0 for the departure
    double legNm = 0.0;
    double totalNm = 0.0;  // from the departure
    int altitudeFt = 0;    // of the planned climb, cruise and descent
    int minutes = 0;       // since takeoff
    QDateTime etoUtc;
    int fuelLbs = 0;       // on board there, as planned; 0 without a fuel plan
    int minimumFuelLbs = 0; // needed there for the rest of the trip, the alternate and the reserve
};

// Time and fuel of the plan over the distance flown: the climb, the cruise and the descent at their own rates. The minutes
// of the departure and the approach are at both ends, so that the landing agrees with the ETA and the trip fuel.
class PlannedFlight {
public:
    PlannedFlight() = default;
    // `routeNm`: length of the route that `nm` is measured along
    PlannedFlight(const MissionMetrics& plan, double routeNm);

    bool isValid() const { return m_points.size() >= 2; }
    double minutesAt(double nm) const { return at(nm, &Point::minutes); }
    double burnedAt(double nm) const { return at(nm, &Point::burnedLbs); } // since takeoff
    double totalMinutes() const { return m_points.isEmpty() ? 0.0 : m_points.last().minutes; }
    double totalBurnLbs() const { return m_points.isEmpty() ? 0.0 : m_points.last().burnedLbs; }

private:
    struct Point {
        double nm = 0.0;
        double minutes = 0.0;
        double burnedLbs = 0.0;
    };
    double at(double nm, double Point::*value) const;

    QList<Point> m_points; // two at the same distance: a time without distance
};

// One row per point of the attached route. Empty without a route.
QList<NavLogRow> buildNavLog(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& plan);

// A point of the log on the flight itself: as flown when it is behind, else as expected with the time and the fuel at the
// last point that was passed.
struct FlownPoint {
    bool passed = false;
    bool skipped = false;  // it was left out, on a direct leg
    int minutes = 0;       // since takeoff
    int fuelLbs = 0;       // 0 = not known
};
// One for each row; empty before takeoff and when the log does not belong to the route. `takeoffSec` is of the clock of
// the track.
QList<FlownPoint> followNavLog(const QList<NavLogRow>& log, const QList<RouteNode>& route, const QList<TrackPoint>& track, qint64 takeoffSec);
// For the debrief; without rows when nothing was followed
DebriefSection navLogSection(const QList<NavLogRow>& log, const QList<FlownPoint>& flown);
QString minutesSinceTakeoff(int minutes);          // "0:34"
QString signedNumber(int value);                   // "+5", "-3", "0"

// The fuel on board now against the plan at this point of the route.
struct FuelOutlook {
    int againstPlanLbs = 0;  // more (+) or less (-) than planned here
    int atLandingLbs = 0;    // when the rest burns what was planned for it
    int minimumLbs = 0;      // to land with: the alternate and the reserve
    int reserveLbs = 0;
    int toGoMin = 0;         // planned from here to the landing
};
// Nothing on the ground, and without a route, a fuel plan or a fuel reading
std::optional<FuelOutlook> fuelOutlook(const MissionMetrics& plan, const RouteProgress& progress, const XPlaneAircraftState& state);
// "+120 lb to plan, 1450 lb at landing (needs 900)"
QString describeFuelOutlook(const FuelOutlook& outlook);

// For the window in the cockpit: the next point with its time against the plan, and the fuel. Empty on the ground.
QStringList cockpitFlightLines(const RouteProgress& progress, const QList<NavLogRow>& log, const QList<FlownPoint>& flown,
                               const std::optional<FuelOutlook>& fuel, const XPlaneAircraftState& state);

} // namespace apron
