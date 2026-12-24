#include "NavLog.h"
#include "Geo.h"
#include "Language.h"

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

QString minutesSinceTakeoff(int minutes) { return QString("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0')); }
QString signedNumber(int value) { return (value > 0 ? "+" : "") + QString::number(value); }

QList<FlownPoint> followNavLog(const QList<NavLogRow>& log, const QList<RouteNode>& route, const QList<TrackPoint>& track, qint64 takeoffSec) {
    if (log.size() != route.size() || log.size() < 2 || track.isEmpty() || takeoffSec <= 0 || track.last().epochSec < takeoffSec) return {};
    // Flat distances are good enough around a point, and quick: this runs over the whole track
    const auto nmTo = [](const RouteNode& n, const TrackPoint& p) {
        const double north = (p.latitude - n.latitude) * 60.0;
        const double east = std::remainder(p.longitude - n.longitude, 360.0) * 60.0 * std::cos(n.latitude * M_PI / 180.0);
        return std::hypot(north, east);
    };
    constexpr double kAbeamNm = 15.0;  // further off, the point was not flown
    constexpr double kPassedNm = 1.0;  // so much further away again than at the closest; more when it was not close

    QList<FlownPoint> out(log.size());
    const auto setFrom = [&](FlownPoint& f, const TrackPoint& p) {
        f.passed = true;
        f.minutes = static_cast<int>(std::lround(std::max<qint64>(0, p.epochSec - takeoffSec) / 60.0));
        f.fuelLbs = p.fuelLbs > 0.0 ? static_cast<int>(std::lround(p.fuelLbs)) : 0;
    };
    qsizetype from = 0;
    while (from + 1 < track.size() && track[from].epochSec < takeoffSec) ++from;
    setFrom(out[0], track[from]);

    qsizetype lastPassed = 0;
    for (qsizetype i = 1; i + 1 < log.size(); ++i) {
        // The closest approach after the point before, until it is left behind
        qsizetype best = -1;
        double bestNm = kAbeamNm;
        bool leftBehind = false;
        for (qsizetype k = from; k < track.size() && !leftBehind; ++k) {
            const double nm = nmTo(route[i], track[k]);
            if (nm < bestNm) {
                bestNm = nm;
                best = k;
            }
            leftBehind = best >= 0 && nm > bestNm + std::max(kPassedNm, bestNm / 2.0);
        }
        if (!leftBehind) continue;
        for (qsizetype k = lastPassed + 1; k < i; ++k) out[k].skipped = true;
        setFrom(out[i], track[best]);
        from = best;
        lastPassed = i;
    }
    // Landed: slow at the arrival. The first slow point of the end of the track is the landing.
    constexpr double kFieldNm = 5.0, kSlowKts = 80.0;
    qsizetype slow = track.size();
    while (slow > from + 1 && track[slow - 1].groundSpeedKts < kSlowKts) --slow;
    if (slow < track.size() && nmTo(route.last(), track.last()) < kFieldNm) {
        for (qsizetype k = lastPassed + 1; k + 1 < log.size(); ++k) out[k].skipped = true;
        lastPassed = log.size() - 1;
        setFrom(out[lastPassed], track[slow]);
    }
    // What is ahead takes as long and burns as much as planned
    const FlownPoint& now = out[lastPassed];
    for (qsizetype i = lastPassed + 1; i < log.size(); ++i) {
        out[i].minutes = now.minutes + log[i].minutes - log[lastPassed].minutes;
        if (now.fuelLbs > 0 && log[lastPassed].fuelLbs > 0) out[i].fuelLbs = std::max(0, now.fuelLbs + log[i].fuelLbs - log[lastPassed].fuelLbs);
    }
    return out;
}

DebriefSection navLogSection(const QList<NavLogRow>& log, const QList<FlownPoint>& flown) {
    DebriefSection s;
    s.title = tl("NAV LOG (SINCE TAKEOFF)");
    if (log.size() != flown.size()) return s;
    for (qsizetype i = 1; i < log.size(); ++i) {
        const NavLogRow& r = log[i];
        const FlownPoint& f = flown[i];
        if (!f.passed) continue;
        DebriefRow row;
        row.item = r.ident;
        row.planned = minutesSinceTakeoff(r.minutes) + (r.fuelLbs > 0 ? QString("  %1").arg(weightText(r.fuelLbs).toUpper()) : QString());
        row.flown = minutesSinceTakeoff(f.minutes) + (f.fuelLbs > 0 ? QString("  %1").arg(weightText(f.fuelLbs).toUpper()) : QString());
        row.difference = signedNumber(f.minutes - r.minutes) + " MIN";
        if (r.fuelLbs > 0 && f.fuelLbs > 0) {
            row.difference += "  " + signedWeight(f.fuelLbs - r.fuelLbs).toUpper();
            if (f.fuelLbs < r.minimumFuelLbs) row.tone = DebriefTone::Bad;
        }
        s.rows << row;
    }
    return s;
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
    o.toGoMin = static_cast<int>(std::lround(flight.totalMinutes() - flight.minutesAt(progress.totalRouteNm - progress.distanceRemainingNm)));
    return o;
}

QString describeFuelOutlook(const FuelOutlook& o) {
    return tl("%1 to plan, %2 at landing (needs %3)").arg(signedWeight(o.againstPlanLbs), weightText(std::max(0, o.atLandingLbs))).arg(shownWeight(o.minimumLbs));
}

QStringList cockpitFlightLines(const RouteProgress& progress, const QList<NavLogRow>& log, const QList<FlownPoint>& flown,
                               const std::optional<FuelOutlook>& fuel, const XPlaneAircraftState& state) {
    if (!state.valid || state.onGround || !progress.hasRoute) return {};
    QStringList lines;
    const qsizetype next = progress.activeLegIndex + 1;
    if (!progress.toIdent.isEmpty()) {
        QString line = tl("Next %1: %2 NM").arg(progress.toIdent).arg(std::lround(progress.distToNextNm));
        if (state.groundSpeedKts > 50.0) line += QString(", %1 min").arg(std::lround(progress.distToNextNm / state.groundSpeedKts * 60.0));
        if (flown.size() == log.size() && next < log.size() && !flown[next].passed && !flown[next].skipped) {
            const int late = flown[next].minutes - log[next].minutes;
            line += late == 0 ? tl(" (on time)") : QString(" (%1 min %2)").arg(std::abs(late)).arg(late > 0 ? tl("late") : tl("early"));
        }
        if (next + 1 < log.size()) line += tl("   |   Then ") + log[next + 1].ident;
        lines << line;
    }
    if (fuel) lines << tl("Fuel %1: ").arg(weightText(std::lround(state.fuelTotalLbs))) + describeFuelOutlook(*fuel);
    return lines;
}

} // namespace apron
