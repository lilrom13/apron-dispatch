#include "FlightTracking.h"
#include "AviationCalc.h"
#include "Geo.h"
#include "Language.h"

#include <QTimeZone>

#include <algorithm>
#include <cmath>

namespace apron {

namespace {

struct SegmentProjection {
    double crossTrackSignedNm = 0.0; // >0 right of A->B, <0 left of A->B
    double alongFraction = 0.0;      // clamped 0..1 along A->B
    double distanceToSegmentNm = 0.0;
    double legLengthNm = 0.0;
};

// Projects point P onto the great-circle segment A->B (spherical cross-track / along-track).
SegmentProjection projectOntoSegment(
    double latA, double lonA,
    double latB, double lonB,
    double latP, double lonP
) {
    SegmentProjection out;
    out.legLengthNm = geo::greatCircleNm(latA, lonA, latB, lonB);
    const double distApNm = geo::greatCircleNm(latA, lonA, latP, lonP);
    if (out.legLengthNm < 1e-3) {
        out.distanceToSegmentNm = distApNm;
        return out;
    }

    const double distAp = distApNm / geo::kEarthRadiusNm;
    const double offCourse = geo::toRad(geo::initialBearingDeg(latA, lonA, latP, lonP) -
                                        geo::initialBearingDeg(latA, lonA, latB, lonB));
    // Aviation convention: positive XTK = right of course, negative XTK = left of course.
    const double crossNm =
        std::asin(std::clamp(std::sin(distAp) * std::sin(offCourse), -1.0, 1.0)) * geo::kEarthRadiusNm;
    const double alongNm =
        std::atan2(std::sin(distAp) * std::cos(offCourse), std::cos(distAp)) * geo::kEarthRadiusNm;

    out.alongFraction = std::clamp(alongNm / out.legLengthNm, 0.0, 1.0);
    if (alongNm < 0.0) out.distanceToSegmentNm = distApNm;
    else if (alongNm > out.legLengthNm) out.distanceToSegmentNm = geo::greatCircleNm(latB, lonB, latP, lonP);
    else out.distanceToSegmentNm = std::abs(crossNm);
    out.crossTrackSignedNm = (crossNm >= 0.0 ? 1.0 : -1.0) * out.distanceToSegmentNm;
    return out;
}

QString utcMinuteStamp(const QDateTime& dt) {
    return dt.toUTC().toString("yyyy-MM-ddTHH:mm");
}

} // namespace

void BumpMeter::add(qint64 timeMs, double loadFactorG) {
    if (!std::isfinite(loadFactorG)) return;
    // After a pause or a lost signal the earlier samples no longer belong to the same stretch.
    if (!m_samples.isEmpty() && (timeMs < m_samples.last().first || timeMs - m_samples.last().first > 2000)) clear();
    m_samples.append({timeMs, loadFactorG});
    while (timeMs - m_samples.first().first > kWindowMs) m_samples.removeFirst();
}

std::optional<double> BumpMeter::peakG() const {
    if (m_samples.size() < 10 || m_samples.last().first - m_samples.first().first < kWindowMs / 2) return {};
    double mean = 0.0; // and not 1 g: a steady turn is no bump
    for (const auto& s : m_samples) mean += s.second / m_samples.size();
    double peak = 0.0;
    for (const auto& s : m_samples) peak = std::max(peak, std::abs(s.second - mean));
    return peak;
}

void LandingProbe::verticalSpeed(double fpm) {
    constexpr qsizetype kSamples = 4; // a fifth of a second
    if (!std::isfinite(fpm) || m_onGround) return;
    m_descent << -fpm;
    if (m_descent.size() > kSamples) m_descent.removeFirst();
}

void LandingProbe::loadFactor(qint64 timeMs, double g) {
    constexpr qint64 kImpactMs = 1000;
    if (!std::isfinite(g)) return;
    m_lastG = g;
    if (m_contactMs >= 0 && timeMs - m_contactMs <= kImpactMs) m_reading.peakG = std::max(m_reading.peakG, g);
}

void LandingProbe::ground(qint64 timeMs, bool onGround) {
    constexpr qint64 kBounceMs = 10000;
    if (m_known && !onGround && m_onGround) {
        m_leftGroundMs = timeMs;
        m_descent.clear();
    } else if (m_known && onGround && !m_onGround && !m_descent.isEmpty()) {
        // The highest of the last samples: one of them can be from after the contact.
        const double rate = std::max(0.0, *std::max_element(m_descent.cbegin(), m_descent.cend()));
        const bool shortHop = m_leftGroundMs > 0 && timeMs - m_leftGroundMs < kBounceMs;
        const bool bounce = shortHop && m_contactMs >= 0 && m_leftGroundMs - m_contactMs < kBounceMs;
        if (bounce) {
            m_reading.rateFpm = std::max(m_reading.rateFpm, rate);
            m_reading.peakG = std::max(m_reading.peakG, m_lastG);
            ++m_reading.contacts;
        } else if (!shortHop) { // else a skip of the takeoff run
            m_reading = {m_reading.serial + 1, rate, m_lastG, 1};
        }
        if (bounce || !shortHop) m_contactMs = timeMs;
    }
    m_known = true;
    m_onGround = onGround;
}

FlightMoment momentOf(const XPlaneAircraftState& s, qint64 epochSec) {
    return {epochSec, s.simZuluSec, s.iasKts, s.groundSpeedKts, s.headingTrueDeg, s.pitchDeg, s.rollDeg,
            s.fuelTotalLbs, s.grossWeightLbs, s.windDirTrueDeg, s.windSpeedKts};
}

QString describeBumps(double peakG) {
    const QString name = peakG >= 1.0 ? tl("severe") : peakG >= 0.5 ? tl("moderate") : peakG >= 0.15 ? tl("light") : tl("smooth");
    return QString("%1, %2 g").arg(name).arg(peakG, 0, 'f', 1);
}

QDateTime cockpitClockUtc(const XPlaneAircraftState& state, const QDateTime& near) {
    if (state.simZuluSec < 0.0 || !near.isValid()) return {};
    constexpr qint64 kDay = 86400;
    const qint64 clock = static_cast<qint64>(state.simZuluSec) % kDay, at = near.toSecsSinceEpoch();
    const qint64 days = static_cast<qint64>(std::floor(static_cast<double>(at - clock) / kDay + 0.5));
    return QDateTime::fromSecsSinceEpoch(days * kDay + clock, QTimeZone::utc());
}

QDateTime simWeatherTimeUtc(const XPlaneAircraftState& st, const QDateTime& nowUtc) {
    if (!st.weatherFollowsSimTime || st.simLocalDayOfYear < 0 || st.simZuluSec < 0.0 || st.simLocalSec < 0.0) {
        return nowUtc;
    }
    // X-Plane gives the local date only. Local and UTC clocks on different days differ from the time
    // zone expected at this longitude (240 s per degree) by a whole day.
    const auto dayShift = std::lround((st.simLocalSec - st.simZuluSec - st.longitude * 240.0) / 86400.0);
    const auto forYear = [&](int year) {
        return QDateTime(QDate(year, 1, 1), QTime(0, 0), QTimeZone::utc())
            .addDays(st.simLocalDayOfYear + dayShift)
            .addSecs(static_cast<qint64>(st.simZuluSec));
    };
    constexpr qint64 kForecastStepSec = 3 * 3600;
    // The latest one that is not in the future. It can be 1 January in the simulator and 31 December in UTC.
    const QDateTime latest = nowUtc.addSecs(kForecastStepSec);
    int year = nowUtc.date().year() + 1;
    // With its date up to a day ahead, X-Plane takes the weather of the day before at the same time of day.
    for (int y = year; y >= year - 1; --y) {
        const QDateTime t = forYear(y);
        if (t > latest && t <= latest.addDays(1)) return t.addDays(-1);
    }
    while (year > nowUtc.date().year() - 1 && forYear(year) > latest) --year;
    return forYear(year);
}

QString toString(FlightPhase phase) {
    switch (phase) {
        case FlightPhase::Parked:   return tl("PARKED");
        case FlightPhase::TaxiOut:  return tl("TAXI");
        case FlightPhase::Takeoff:  return tl("TAKEOFF");
        case FlightPhase::Climb:    return tl("CLIMB");
        case FlightPhase::Cruise:   return tl("CRUISE");
        case FlightPhase::Descent:  return tl("DESCENT");
        case FlightPhase::Approach: return tl("APPROACH");
        case FlightPhase::Landed:   return tl("LANDED");
        case FlightPhase::Arrived:  return tl("ON BLOCK");
    }
    return tl("UNKNOWN");
}

void thinTrack(QList<TrackPoint>& track, int maxPoints) {
    if (track.size() <= maxPoints) return;
    const qsizetype half = track.size() / 2;
    QList<TrackPoint> kept;
    kept.reserve(maxPoints);
    for (qsizetype i = 0; i < track.size(); ++i) {
        if (i >= half || i % 2 == 0) kept << track[i];
    }
    track = kept;
}

bool isTrackTeleportJump(const TrackPoint& prev, double nextLat, double nextLon, qint64 nextEpochSec) {
    const double movedNm = geo::greatCircleNm(prev.latitude, prev.longitude, nextLat, nextLon);
    const qint64 dtSec = (nextEpochSec > prev.epochSec) ? (nextEpochSec - prev.epochSec) : 1;
    const double impliedKts = movedNm * 3600.0 / static_cast<double>(dtSec);
    return (movedNm > 2.0 && impliedKts > 1200.0) || (movedNm > 25.0 && dtSec < 30);
}

bool landedSince(const TrackPoint& last, const XPlaneAircraftState& now, qint64 nowEpochSec,
                 const Airport* departure, const Airport* arrival) {
    constexpr double kSamePlaceNm = 2.0;
    constexpr qint64 kLiveSec = 5;       // without a gap, a jump is a jump
    constexpr qint64 kShortGapSec = 60;
    constexpr double kFastestKts = 700.0;
    const double movedNm = geo::greatCircleNm(last.latitude, last.longitude, now.latitude, now.longitude);
    const qint64 gapSec = std::max<qint64>(0, nowEpochSec - last.epochSec);
    if (movedNm <= kSamePlaceNm && gapSec <= kShortGapSec) return true;
    if (gapSec <= kLiveSec) return false;
    // Back at the departure after a while: the flight is started again
    if (departure && geo::hasValidCoordinates(departure->latitude, departure->longitude) && !(arrival && arrival->id == departure->id) &&
        geo::greatCircleNm(now.latitude, now.longitude, departure->latitude, departure->longitude) <= kDepartureTrackRadiusNm) {
        return false;
    }
    return movedNm <= kSamePlaceNm + kFastestKts * static_cast<double>(gapSec) / 3600.0;
}

qint64 estimatedLandingSec(const TrackPoint& last, const XPlaneAircraftState& now, qint64 nowEpochSec) {
    const double movedNm = geo::greatCircleNm(last.latitude, last.longitude, now.latitude, now.longitude);
    const double kts = std::max(60.0, last.groundSpeedKts);
    return std::min(nowEpochSec, last.epochSec + static_cast<qint64>(std::lround(movedNm / kts * 3600.0)));
}

QList<TrackPoint> sanitizeFlightTrack(const QList<TrackPoint>& track, const Airport* departureAirport, bool airborneSeen) {
    if (track.isEmpty()) return {};
    qsizetype startIdx = 0;
    for (qsizetype i = 1; i < track.size(); ++i) {
        if (isTrackTeleportJump(track[i - 1], track[i].latitude, track[i].longitude, track[i].epochSec)) {
            startIdx = i;
        }
    }
    QList<TrackPoint> cleaned = (startIdx == 0) ? track : track.mid(startIdx);
    if (!airborneSeen && departureAirport && !cleaned.isEmpty()) {
        const bool depHasCoords = std::abs(departureAirport->latitude) > 1e-5 || std::abs(departureAirport->longitude) > 1e-5;
        if (depHasCoords) {
            const double distNm = geo::greatCircleNm(cleaned.first().latitude, cleaned.first().longitude,
                                                     departureAirport->latitude, departureAirport->longitude);
            if (distNm > 10.0) return {};
        }
    }
    return cleaned;
}

XPlaneAircraftState stateOnTrack(const QList<TrackPoint>& track, qint64 epochSec) {
    XPlaneAircraftState s;
    if (track.isEmpty()) return s;
    auto next = std::lower_bound(track.cbegin(), track.cend(), epochSec, [](const TrackPoint& p, qint64 t) { return p.epochSec < t; });
    if (next == track.cend()) --next;
    const TrackPoint& b = *next;
    const TrackPoint& a = next == track.cbegin() ? b : *(next - 1);
    const double span = static_cast<double>(b.epochSec - a.epochSec);
    const double f = span > 0.0 ? std::clamp(static_cast<double>(epochSec - a.epochSec) / span, 0.0, 1.0) : 1.0;
    const auto mix = [f](double x, double y) { return x + (y - x) * f; };

    s.valid = true;
    s.receivedAtUtc = QDateTime::fromSecsSinceEpoch(epochSec, QTimeZone::utc());
    geo::greatCirclePoint(a.latitude, a.longitude, b.latitude, b.longitude, f, s.latitude, s.longitude);
    s.altitudeMslFt = mix(a.altitudeMslFt, b.altitudeMslFt);
    s.groundSpeedKts = mix(a.groundSpeedKts, b.groundSpeedKts);
    s.verticalSpeedFpm = span > 0.0 ? (b.altitudeMslFt - a.altitudeMslFt) / span * 60.0 : 0.0;
    s.windDirTrueDeg = f < 0.5 ? a.windDirDeg : b.windDirDeg;
    s.windSpeedKts = mix(a.windSpeedKts, b.windSpeedKts);
    s.precipOnAircraftRatio = mix(a.precipRatio, b.precipRatio);
    s.onGround = s.groundSpeedKts < 30.0;
    // The last two points with a distance between them: standing still has no direction.
    for (auto it = next; it != track.cbegin(); --it) {
        const TrackPoint &to = *it, &from = *(it - 1);
        if (geo::greatCircleNm(from.latitude, from.longitude, to.latitude, to.longitude) < 0.003) continue;
        s.trackTrueDeg = s.headingTrueDeg = geo::initialBearingDeg(from.latitude, from.longitude, to.latitude, to.longitude);
        break;
    }
    return s;
}

QList<RouteNode> buildRouteNodes(
    const Mission* mission,
    const Airport* dep,
    const Airport* arr
) {
    QList<RouteNode> nodes;
    if (mission && mission->proposedRoute.waypoints.size() >= 2 && routeFitsAirports(mission->proposedRoute, dep, arr)) {
        double cumNm = 0.0;
        const auto& wps = mission->proposedRoute.waypoints;
        for (int i = 0; i < wps.size(); ++i) {
            const auto& w = wps[i];
            if (i > 0) {
                cumNm += geo::greatCircleNm(wps[i - 1].latitude, wps[i - 1].longitude, w.latitude, w.longitude);
            }
            RouteNode n;
            n.ident = w.ident.isEmpty() ? QString("WPT%1").arg(i + 1) : w.ident;
            n.name = w.name;
            n.type = (i == 0) ? "DEP" : (i == wps.size() - 1 ? "ARR" : (w.type.isEmpty() ? "WAYPOINT" : w.type));
            n.latitude = w.latitude;
            n.longitude = w.longitude;
            n.plannedAltFt = w.altitudeFt > 0 ? w.altitudeFt : mission->proposedRoute.cruisingAltFt;
            n.cumulativeNm = cumNm;
            nodes.append(n);
        }
        return nodes;
    }

    if (dep) {
        RouteNode d;
        d.ident = dep->icao;
        d.name = dep->name;
        d.type = "DEP";
        d.latitude = dep->latitude;
        d.longitude = dep->longitude;
        d.plannedAltFt = dep->elevationFt.value_or(0);
        d.cumulativeNm = 0.0;
        nodes.append(d);
    }
    if (arr && (!dep || arr->id != dep->id)) {
        RouteNode a;
        a.ident = arr->icao;
        a.name = arr->name;
        a.type = "ARR";
        a.latitude = arr->latitude;
        a.longitude = arr->longitude;
        a.plannedAltFt = arr->elevationFt.value_or(0);
        a.cumulativeNm = dep ? geo::greatCircleNm(dep->latitude, dep->longitude, arr->latitude, arr->longitude) : 0.0;
        nodes.append(a);
    }
    return nodes;
}

FlightPhase detectFlightPhase(
    const XPlaneAircraftState& state,
    double distFromDepNm,
    double distToArrNm,
    int plannedCruiseAltFt,
    bool hasBeenAirborne
) {
    if (!state.valid) return FlightPhase::Parked;

    if (state.onGround) {
        if (hasBeenAirborne && distToArrNm <= 15.0) {
            if (state.groundSpeedKts < 2.0 && (state.parkingBrakeSet || !state.engineRunning)) {
                return FlightPhase::Arrived;
            }
            return FlightPhase::Landed;
        }
        if (state.groundSpeedKts >= 42.0) {
            return hasBeenAirborne ? FlightPhase::Landed : FlightPhase::Takeoff;
        }
        if (state.groundSpeedKts >= 2.0 || (!state.parkingBrakeSet && state.engineRunning)) {
            return hasBeenAirborne ? FlightPhase::Landed : FlightPhase::TaxiOut;
        }
        return hasBeenAirborne ? FlightPhase::Arrived : FlightPhase::Parked;
    }

    // Airborne phases
    if (state.altitudeAglFt < 1500.0 && state.verticalSpeedFpm > 300.0 && distFromDepNm < 12.0) {
        return FlightPhase::Takeoff;
    }
    if (distToArrNm <= 18.0 && (state.altitudeAglFt < 4000.0 || state.verticalSpeedFpm < -250.0)) {
        return FlightPhase::Approach;
    }
    if (state.verticalSpeedFpm > 350.0) {
        if (plannedCruiseAltFt <= 0 || state.altitudeMslFt < plannedCruiseAltFt - 800.0) {
            return FlightPhase::Climb;
        }
    }
    if (state.verticalSpeedFpm < -350.0) {
        return FlightPhase::Descent;
    }
    return FlightPhase::Cruise;
}

RouteProgress computeRouteProgress(
    const XPlaneAircraftState& state,
    const Mission* mission,
    const Airport* dep,
    const Airport* arr,
    const Aircraft* aircraft
) {
    RouteProgress prog;
    const QList<RouteNode> nodes = buildRouteNodes(mission, dep, arr);
    prog.hasRoute = nodes.size() >= 2;
    if (prog.hasRoute) {
        prog.totalRouteNm = nodes.last().cumulativeNm;
        prog.fromIdent = nodes.first().ident;
        prog.toIdent = nodes[1].ident;
        prog.distanceRemainingNm = prog.totalRouteNm;
    }

    if (!state.valid) return prog;
    prog.hasAircraft = true;

    const double trackForWind = state.groundSpeedKts >= 15.0 ? state.trackTrueDeg : state.headingTrueDeg;
    prog.aloftWind = windComponents(
        trackForWind,
        static_cast<int>(std::lround(geo::normalizeDeg(state.windDirTrueDeg))),
        static_cast<int>(std::lround(std::max(0.0, state.windSpeedKts))));

    if (!prog.hasRoute) {
        prog.phase = detectFlightPhase(state, 999.0, 999.0, 0, !state.onGround);
        return prog;
    }

    prog.directFromDepNm = geo::greatCircleNm(
        nodes.first().latitude, nodes.first().longitude, state.latitude, state.longitude);
    prog.directToDestNm = geo::greatCircleNm(
        state.latitude, state.longitude, nodes.last().latitude, nodes.last().longitude);

    int bestLeg = 0;
    SegmentProjection bestProj;
    double bestDist = 1e12;
    for (int i = 0; i + 1 < nodes.size(); ++i) {
        const SegmentProjection sp = projectOntoSegment(
            nodes[i].latitude, nodes[i].longitude,
            nodes[i + 1].latitude, nodes[i + 1].longitude,
            state.latitude, state.longitude);
        if (sp.distanceToSegmentNm < bestDist) {
            bestDist = sp.distanceToSegmentNm;
            bestLeg = i;
            bestProj = sp;
        }
    }

    // Advance to the next leg when right on top of the turn waypoint (< 1.5 NM and >95% along leg)
    if (bestProj.alongFraction > 0.96 && bestLeg + 2 < nodes.size()) {
        const double dToTurn = geo::greatCircleNm(
            state.latitude, state.longitude,
            nodes[bestLeg + 1].latitude, nodes[bestLeg + 1].longitude);
        if (dToTurn < 1.5) {
            ++bestLeg;
            bestProj = projectOntoSegment(
                nodes[bestLeg].latitude, nodes[bestLeg].longitude,
                nodes[bestLeg + 1].latitude, nodes[bestLeg + 1].longitude,
                state.latitude, state.longitude);
        }
    }

    const RouteNode& legStart = nodes[bestLeg];
    const RouteNode& legEnd = nodes[bestLeg + 1];

    prog.activeLegIndex = bestLeg;
    prog.fromIdent = legStart.ident;
    prog.toIdent = legEnd.ident;
    prog.crossTrackErrorNm = bestProj.crossTrackSignedNm;
    prog.distToNextNm = geo::greatCircleNm(state.latitude, state.longitude, legEnd.latitude, legEnd.longitude);
    prog.bearingToNextDeg = geo::initialBearingDeg(state.latitude, state.longitude, legEnd.latitude, legEnd.longitude);

    const double flownOnLeg = bestProj.alongFraction * bestProj.legLengthNm;
    prog.distanceFlownNm = std::clamp(legStart.cumulativeNm + flownOnLeg, 0.0, prog.totalRouteNm);
    const double afterLegEnd = std::max(0.0, prog.totalRouteNm - legEnd.cumulativeNm);
    prog.distanceRemainingNm = prog.distToNextNm + afterLegEnd;
    prog.progressFraction = prog.totalRouteNm > 0.1
        ? std::clamp(prog.distanceFlownNm / prog.totalRouteNm, 0.0, 1.0)
        : 0.0;

    const int plannedAlt = (mission && mission->proposedRoute.cruisingAltFt > 0)
        ? mission->proposedRoute.cruisingAltFt
        : 0;
    const double cruiseKts = aircraft && aircraft->cruiseSpeedKts > 0 ? static_cast<double>(aircraft->cruiseSpeedKts) : 340.0;
    // On the way up most of the flight is still flown faster than now
    const bool descentIsFar = prog.distanceRemainingNm > state.altitudeMslFt / 1000.0 * 3.0 + 20.0;
    const bool climbing = !state.onGround && descentIsFar &&
                          (state.verticalSpeedFpm > 300.0 ||
                           (state.altitudeMslFt < plannedAlt * 0.85 && prog.distanceFlownNm < prog.distanceRemainingNm));
    const double effectiveSpeedKts = state.groundSpeedKts < 45.0 ? cruiseKts
                                     : climbing ? std::max(cruiseKts, state.groundSpeedKts) : state.groundSpeedKts;
    if (effectiveSpeedKts > 1.0 && prog.distanceRemainingNm > 0.1) {
        prog.eteRemainingMin = std::max(1, static_cast<int>(std::lround((prog.distanceRemainingNm / effectiveSpeedKts) * 60.0)));
        const QDateTime nowUtc = state.receivedAtUtc.isValid() ? state.receivedAtUtc : QDateTime::currentDateTimeUtc();
        const QDateTime cockpitUtc = cockpitClockUtc(state, nowUtc);
        prog.etaUtc = (cockpitUtc.isValid() ? cockpitUtc : nowUtc).addSecs(static_cast<qint64>(prog.eteRemainingMin) * 60);
    }

    const bool airborneOrDownroute = !state.onGround || prog.distanceFlownNm > 10.0;
    prog.phase = detectFlightPhase(state, prog.directFromDepNm, prog.directToDestNm, plannedAlt, airborneOrDownroute);
    return prog;
}

CorridorMatch matchPointToRouteAndAircraft(
    double latDeg,
    double lonDeg,
    const QList<RouteNode>& routeNodes,
    const XPlaneAircraftState* aircraftState,
    double maxRouteCorridorNm,
    double maxAircraftRadiusNm
) {
    CorridorMatch m;
    if (aircraftState && aircraftState->valid) {
        m.distanceFromAircraftNm = geo::greatCircleNm(
            aircraftState->latitude, aircraftState->longitude, latDeg, lonDeg);
        m.nearAircraft = (m.distanceFromAircraftNm <= maxAircraftRadiusNm);
    }

    if (routeNodes.size() >= 2) {
        double bestDist = 1e12;
        double bestAlong = 0.0;
        for (int i = 0; i + 1 < routeNodes.size(); ++i) {
            const SegmentProjection sp = projectOntoSegment(
                routeNodes[i].latitude, routeNodes[i].longitude,
                routeNodes[i + 1].latitude, routeNodes[i + 1].longitude,
                latDeg, lonDeg);
            if (sp.distanceToSegmentNm < bestDist) {
                bestDist = sp.distanceToSegmentNm;
                bestAlong = routeNodes[i].cumulativeNm + sp.alongFraction * sp.legLengthNm;
            }
        }
        m.crossTrackAbsNm = bestDist;
        m.distanceAlongRouteNm = bestAlong;
        m.nearRoute = (bestDist <= maxRouteCorridorNm);
    } else if (routeNodes.size() == 1) {
        const double d = geo::greatCircleNm(routeNodes[0].latitude, routeNodes[0].longitude, latDeg, lonDeg);
        m.crossTrackAbsNm = d;
        m.nearRoute = (d <= maxRouteCorridorNm);
    }

    m.matched = m.nearRoute || m.nearAircraft;
    return m;
}

void updateFlightMilestones(
    LiveFlightMilestones& ms,
    const std::optional<XPlaneAircraftState>& previous,
    const XPlaneAircraftState& current,
    const QDateTime& nowUtc
) {
    if (!current.valid) return;
    const QString stamp = utcMinuteStamp(nowUtc);
    const int fuelLbs = static_cast<int>(std::lround(std::max(0.0, current.fuelTotalLbs)));

    // 1. Off-block: on ground, engine running and either parking brake released or rolling > 2.5 kt
    if (ms.offBlockUtc.isEmpty() && current.onGround &&
        (current.groundSpeedKts > 2.5 || (current.engineRunning && !current.parkingBrakeSet))) {
        ms.offBlockUtc = stamp;
        ms.fuelOutLbs = fuelLbs;
    }

    // 2. Takeoff: transition from on-ground to airborne (or started tracking already airborne)
    if (!current.onGround) {
        if (!ms.airborneSeen) {
            ms.airborneSeen = true;
            if (ms.offBlockUtc.isEmpty()) {
                ms.offBlockUtc = stamp;
                ms.fuelOutLbs = fuelLbs;
            }
            if (ms.takeoffUtc.isEmpty()) {
                ms.takeoffUtc = stamp;
            }
        }
        // Touch-and-go / go-around clears on-block if we lifted off again
        ms.onBlockUtc.clear();
    }

    // 3. Touchdown: transition from airborne to on-ground (ignore abrupt >2 NM teleport resets to a ramp)
    if (previous.has_value() && previous->valid && !previous->onGround && current.onGround && ms.airborneSeen) {
        const double jumpNm = geo::greatCircleNm(previous->latitude, previous->longitude,
                                                 current.latitude, current.longitude);
        if (jumpNm <= 2.0) {
            ms.landingUtc = stamp;
            ++ms.landings;
        }
    }

    // 4. On-block: after having been airborne, stopped on ground with parking brake set or engines off
    if (ms.airborneSeen && current.onGround && !ms.landingUtc.isEmpty() &&
        current.groundSpeedKts < 1.5 && (current.parkingBrakeSet || !current.engineRunning)) {
        if (ms.onBlockUtc.isEmpty()) {
            ms.onBlockUtc = stamp;
        }
        ms.fuelInLbs = fuelLbs;
    } else if (current.onGround && current.groundSpeedKts > 5.0) {
        ms.onBlockUtc.clear(); // it was a stop on the way to the stand
    }
}

PostFlightRecord LiveFlightMilestones::toPostFlightRecord(
    const Mission& mission,
    const QString& defaultCaptain
) const {
    PostFlightRecord r = mission.postFlight;
    r.recorded = true;
    if (!offBlockUtc.isEmpty()) r.offBlockUtc = offBlockUtc;
    if (!takeoffUtc.isEmpty()) r.takeoffUtc = takeoffUtc;
    if (!landingUtc.isEmpty()) r.landingUtc = landingUtc;
    if (!onBlockUtc.isEmpty()) r.onBlockUtc = onBlockUtc;
    if (fuelOutLbs > 0) r.fuelOutLbs = fuelOutLbs;
    if (fuelInLbs > 0) r.fuelInLbs = fuelInLbs;
    r.landings = std::max(1, landings);
    if (r.actualPic.trimmed().isEmpty()) {
        r.actualPic = !mission.captainName.trimmed().isEmpty()
            ? mission.captainName.trimmed()
            : defaultCaptain.trimmed();
    }
    if (r.actualSic.trimmed().isEmpty()) {
        r.actualSic = mission.firstOfficerName.trimmed();
    }
    if (r.remarks.trimmed().isEmpty()) {
        r.remarks = tl("Captured automatically from X-Plane live telemetry.");
    }
    return r;
}

QString MissionEndCheck::parkedAt() const {
    if (diverted()) {
        return landedIcao + (parkedStandName.isEmpty() ? QString() : tl(" stand ") + parkedStandName) +
               (arrivalIcao.isEmpty() ? QString() : tl(" (diverted from %1)").arg(arrivalIcao));
    }
    const QString apt = arrivalIcao.isEmpty() ? tl("destination") : arrivalIcao;
    if (parkedStandName.isEmpty()) return apt;
    if (!arrivalStandName.isEmpty() && parkedStandName.compare(arrivalStandName, Qt::CaseInsensitive) != 0) {
        return tl("%1 stand %2 (briefed %3)").arg(apt, parkedStandName, arrivalStandName);
    }
    return tl("%1 stand %2").arg(apt, parkedStandName);
}

QString MissionEndCheck::statusSummary() const {
    if (!eligible) return {};
    if (shouldComplete()) return tl("Mission end detected at %1.").arg(parkedAt());
    if (!onGroundStopped) return {};
    if (diverted() && !atAlternate && canCompleteHere()) {
        return tl("At %1, not at %2 -- record the post-flight to end the mission here.").arg(landedIcao, arrivalIcao);
    }
    if (arrivalAirportKnown && !arrivalAirportOk && !diverted()) {
        return tl("Stopped %1 NM from %2 -- taxi/fly to destination to complete.")
            .arg(distanceToAirportNm, 0, 'f', 1)
            .arg(arrivalIcao);
    }
    QStringList pending;
    if (!enginesOff) pending << tl("shut down engines");
    if (!parkingBrakeSet) pending << tl("set parking brake");
    if (pending.isEmpty()) return {};
    return tl("At %1 -- %2 to end mission.").arg(parkedAt(), pending.join(tl(" and ")));
}

MissionEndCheck evaluateMissionEnd(
    const Mission& mission,
    const Airport* arrivalAirport,
    const LiveFlightMilestones& milestones,
    const XPlaneAircraftState& state,
    const QList<Airport>& directory
) {
    MissionEndCheck chk;
    if (!state.valid) return chk;
    if (mission.status != MissionStatus::Released && mission.status != MissionStatus::InFlight) return chk;
    if (!milestones.airborneSeen || milestones.landingUtc.isEmpty()) return chk;

    chk.eligible = true;
    chk.onGroundStopped = state.onGround && state.groundSpeedKts < 1.5;
    chk.enginesOff = !state.engineRunning;
    chk.parkingBrakeSet = state.parkingBrakeSet;

    if (arrivalAirport) {
        chk.arrivalIcao = arrivalAirport->icao;
        if (geo::hasValidCoordinates(arrivalAirport->latitude, arrivalAirport->longitude)) {
            chk.arrivalAirportKnown = true;
            chk.distanceToAirportNm = geo::greatCircleNm(state.latitude, state.longitude,
                                                         arrivalAirport->latitude, arrivalAirport->longitude);
            chk.arrivalAirportOk = chk.distanceToAirportNm <= MissionEndCheck::kArrivalAirportMaxDistanceNm;
        }
        if (!mission.arrivalParking.trimmed().isEmpty()) {
            chk.arrivalStandName = mission.arrivalParking.trimmed();
            if (const ParkingSpot* sp = arrivalAirport->findParkingSpot(chk.arrivalStandName);
                sp && geo::hasValidCoordinates(sp->latitude, sp->longitude)) {
                chk.arrivalParkingRequired = true;
                chk.distanceToParkingM = geo::greatCircleNm(state.latitude, state.longitude,
                                                            sp->latitude, sp->longitude) * 1852.0;
                chk.arrivalParkingOk = chk.distanceToParkingM <= MissionEndCheck::kArrivalParkingMaxDistanceM;
            }
        }
    }

    const Airport* here = arrivalAirport;
    if (chk.arrivalAirportKnown && !chk.arrivalAirportOk) {
        double nearestNm = MissionEndCheck::kArrivalAirportMaxDistanceNm;
        for (const Airport& a : directory) {
            if (a.id == arrivalAirport->id || !geo::hasValidCoordinates(a.latitude, a.longitude)) continue;
            const double nm = geo::greatCircleNm(state.latitude, state.longitude, a.latitude, a.longitude);
            if (nm > nearestNm) continue;
            nearestNm = nm;
            here = &a;
            chk.landedAirportId = a.id;
            chk.landedIcao = a.icao;
        }
        chk.atAlternate = chk.diverted() && chk.landedAirportId == mission.alternateAirportId;
    }
    double nearestM = MissionEndCheck::kArrivalParkingMaxDistanceM;
    for (const ParkingSpot& sp : here ? here->parkingSpots : QList<ParkingSpot>{}) {
        if (!geo::hasValidCoordinates(sp.latitude, sp.longitude)) continue;
        const double m = geo::greatCircleNm(state.latitude, state.longitude, sp.latitude, sp.longitude) * 1852.0;
        if (m <= nearestM) {
            nearestM = m;
            chk.parkedStandName = sp.name;
        }
    }
    return chk;
}

QString formatAircraftCloudSummary(const XPlaneAircraftState& state) {
    if (!state.valid) return "---";
    QStringList layers;
    for (int i = 0; i < 3; ++i) {
        const double cov = state.cloudCoverageRatio[i];
        const double base = state.cloudBaseMslFt[i];
        const double top = state.cloudTopMslFt[i];
        if (cov < 0.06 || top <= base || top <= 0.0) continue;
        QString code = "FEW";
        if (cov >= 0.87) code = "OVC";
        else if (cov >= 0.52) code = "BKN";
        else if (cov >= 0.25) code = "SCT";
        layers << QString("%1 %2-%3 FT")
                      .arg(code)
                      .arg(static_cast<int>(std::lround(base / 100.0) * 100))
                      .arg(static_cast<int>(std::lround(top / 100.0) * 100));
    }
    return layers.isEmpty() ? tl("CLR / NIL SIG CLOUDS") : layers.join(", ");
}

} // namespace apron
