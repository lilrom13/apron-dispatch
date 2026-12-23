#include "NavLog.h"
#include "Geo.h"

#include <algorithm>
#include <cmath>

namespace apron {

PlannedFlight::PlannedFlight(const MissionMetrics& plan, double routeNm) {
    if (routeNm <= 0.0 || plan.estimatedMinutes <= 0) return;
    const double totalBurn = plan.fuel.available ? plan.fuel.tripFuelLbs : 0.0;
    m_points << Point{};
    const FlightProfile* p = plan.flightProfile && plan.flightProfile->valid ? &*plan.flightProfile : nullptr;
    if (!p || p->totalFlightMin <= 0 || p->climbNm + p->cruiseNm + p->descentNm <= 0) {
        m_points << Point{routeNm, static_cast<double>(plan.estimatedMinutes), totalBurn};
        return;
    }

    constexpr double kDepartureMinutes = 3.0; // of the minutes for the departure and the approach
    const RoutingAllowance& routing = plan.fuel.routing;
    const double lbsPerMinute = routing.minutes > 0 ? static_cast<double>(routing.fuelLbs) / routing.minutes : 0.0;
    const double before = routing.procedures ? std::min<double>(kDepartureMinutes, routing.minutes) : 0.0;
    const double inCruise = std::min<double>(routing.enteredMinutes, routing.minutes - before);
    const double after = routing.minutes - before - inCruise;
    const double scale = routeNm / (p->climbNm + p->cruiseNm + p->descentNm);
    const auto add = [&](double nm, double minutes, double lbs) {
        m_points << Point{m_points.last().nm + nm * scale, m_points.last().minutes + minutes, m_points.last().burnedLbs + lbs};
    };
    add(0, before, before * lbsPerMinute);
    add(p->climbNm, p->climbMin, p->climbFuelLbs);
    add(p->cruiseNm, p->cruiseMin + inCruise, p->cruiseFuelLbs + inCruise * lbsPerMinute);
    add(p->descentNm, p->descentMin, p->descentFuelLbs);
    add(0, after, after * lbsPerMinute);

    // Rounded parts, or a shorter time entered by hand: the landing is the one of the plan
    const Point end = m_points.last();
    for (Point& q : m_points) {
        if (end.minutes > 0.0) q.minutes *= plan.estimatedMinutes / end.minutes;
        if (end.burnedLbs > 0.0) q.burnedLbs *= totalBurn / end.burnedLbs;
    }
    m_points.last().nm = m_points[m_points.size() - 2].nm = routeNm;
}

double PlannedFlight::at(double nm, double Point::*value) const {
    if (m_points.isEmpty() || nm <= 0.0) return 0.0;
    for (qsizetype i = 1; i < m_points.size(); ++i) {
        const Point &a = m_points[i - 1], &b = m_points[i];
        if (nm >= b.nm) continue;
        return a.*value + (b.*value - a.*value) * (nm - a.nm) / (b.nm - a.nm);
    }
    return m_points.last().*value;
}

QList<NavLogRow> buildNavLog(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& plan) {
    if (!routeFitsAirports(mission.proposedRoute, inputs.dep, inputs.arr)) return {};
    const QList<RouteNode> nodes = buildRouteNodes(&mission, inputs.dep, inputs.arr);
    if (nodes.size() < 2) return {};
    const double totalNm = nodes.last().cumulativeNm;
    const PlannedFlight flight(plan, totalNm);
    const QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    const FuelPlan& fuel = plan.fuel;
    const int takeoffLbs = fuel.totalRequiredLbs - fuel.taxiFuelLbs;
    const auto& waypoints = mission.proposedRoute.waypoints; // nodes are made from them one by one
    const auto elevation = [](const Airport* a) { return a ? a->elevationFt.value_or(0) : 0; };

    QList<NavLogRow> rows;
    for (qsizetype i = 0; i < nodes.size(); ++i) {
        const RouteNode& n = nodes[i];
        const bool first = i == 0, last = i + 1 == nodes.size();
        NavLogRow r;
        r.ident = n.ident;
        r.totalNm = n.cumulativeNm;
        if (!first) {
            const RouteNode& from = nodes[i - 1];
            r.legNm = n.cumulativeNm - from.cumulativeNm;
            r.trackTrue = static_cast<int>(std::lround(geo::initialBearingDeg(from.latitude, from.longitude, n.latitude, n.longitude))) % 360;
            if (waypoints.size() == nodes.size()) r.airway = waypoints[i].airway;
        }
        FlightPath path = plan.path; // measured along the distance of the plan, which can differ a little
        const double along = totalNm > 0.0 ? n.cumulativeNm * path.totalNm / totalNm : 0.0;
        r.altitudeFt = first ? elevation(inputs.dep) : last ? elevation(inputs.arr)
                             : std::max(static_cast<int>(std::lround(path.altitudeAt(along) / 100.0)) * 100, elevation(inputs.dep));
        if (flight.isValid()) {
            const double burned = flight.burnedAt(n.cumulativeNm);
            r.minutes = static_cast<int>(std::lround(flight.minutesAt(n.cumulativeNm)));
            if (etd.isValid()) r.etoUtc = etd.addSecs(r.minutes * 60);
            if (fuel.available) {
                r.fuelLbs = static_cast<int>(std::lround(takeoffLbs - burned));
                r.minimumFuelLbs = static_cast<int>(std::lround(fuel.tripFuelLbs - burned)) + fuel.alternateFuelLbs + fuel.reserveFuelLbs;
            }
        }
        rows << r;
    }
    return rows;
}

std::optional<FuelOutlook> fuelOutlook(const MissionMetrics& plan, const RouteProgress& progress, const XPlaneAircraftState& state) {
    if (!state.valid || state.onGround || state.fuelTotalLbs <= 0.0 || !progress.hasRoute || !plan.fuel.available) return std::nullopt;
    const PlannedFlight flight(plan, progress.totalRouteNm);
    if (!flight.isValid()) return std::nullopt;
    // What is left counts, also after a detour or a short cut
    const double burned = flight.burnedAt(progress.totalRouteNm - progress.distanceRemainingNm);
    const FuelPlan& f = plan.fuel;
    FuelOutlook o;
    o.againstPlanLbs = static_cast<int>(std::lround(state.fuelTotalLbs - (f.totalRequiredLbs - f.taxiFuelLbs - burned)));
    o.atLandingLbs = static_cast<int>(std::lround(state.fuelTotalLbs - (flight.totalBurnLbs() - burned)));
    o.reserveLbs = f.reserveFuelLbs;
    o.minimumLbs = f.reserveFuelLbs + f.alternateFuelLbs;
    return o;
}

QString describeFuelOutlook(const FuelOutlook& o) {
    return QString("%1%2 lb to plan, %3 lb at landing (needs %4)")
        .arg(o.againstPlanLbs >= 0 ? "+" : "").arg(o.againstPlanLbs).arg(std::max(0, o.atLandingLbs)).arg(o.minimumLbs);
}

} // namespace apron
