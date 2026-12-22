#include "FlightRecorder.h"
#include "AviationCalc.h"
#include "Geo.h"

#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <utility>

namespace apron {

namespace {

constexpr const char* kStampFormat = "yyyy-MM-ddTHH:mm";

} // namespace

void FlightRecorder::reset(QString missionId) {
    *this = FlightRecorder{};
    m_milestones.missionId = std::move(missionId);
}

void FlightRecorder::restore(const LiveFlightMilestones& milestones, const QList<TrackPoint>& track, const Airport* departure) {
    reset(milestones.missionId);
    m_milestones = milestones;
    // Never restore a ground/pre-takeoff path across restarts; sanitize any teleport jumps on airborne tracks.
    if (milestones.airborneSeen) m_track = sanitizeFlightTrack(track, departure, true);
}

std::optional<TrackPoint> FlightRecorder::lastSeenInFlight(const XPlaneAircraftState& state, qint64 nowSec) const {
    if (m_previous && m_previous->valid) {
        if (m_previous->onGround) return std::nullopt;
        TrackPoint p;
        p.latitude = m_previous->latitude;
        p.longitude = m_previous->longitude;
        p.groundSpeedKts = m_previous->groundSpeedKts;
        p.epochSec = m_previous->receivedAtUtc.isValid() ? m_previous->receivedAtUtc.toSecsSinceEpoch() : nowSec;
        return p;
    }
    // Of the recording that was restored
    if (state.onGround && !m_track.isEmpty() && m_milestones.airborneSeen && m_milestones.landingUtc.isEmpty()) return m_track.last();
    return std::nullopt;
}

FlightRecorder::Step FlightRecorder::update(const XPlaneAircraftState& state, const QDateTime& nowUtc,
                                            const Airport* departure, const Airport* arrival) {
    Step step;
    const qint64 nowSec = nowUtc.toSecsSinceEpoch();
    const bool wasAirborne = m_milestones.airborneSeen;
    step.modeChanged = !m_previous || m_previous->simPaused != state.simPaused ||
                       m_previous->weatherSource != state.weatherSource || m_previous->onGround != state.onGround;

    // Last seen in the air, now on the ground: a landing, seen or not (the link was lost, or the program closed), or the
    // simulator was put on a ramp elsewhere.
    const std::optional<TrackPoint> lastInFlight = state.onGround ? lastSeenInFlight(state, nowSec) : std::nullopt;
    const bool landed = lastInFlight && landedSince(*lastInFlight, state, nowSec, departure, arrival);
    if ((lastInFlight && !landed) ||
        (!landed && !m_track.isEmpty() && isTrackTeleportJump(m_track.last(), state.latitude, state.longitude, nowSec))) {
        reset(m_milestones.missionId);
        step.startedAgain = true;
    }
    if (landed) {
        m_previous = state; // touchdown here
        m_previous->onGround = false;
    }

    // Do not record any path or departure milestones while parked/taxiing at an unrelated airport before start.
    // If tracking begins while already airborne, record immediately.
    const bool departureKnown = departure && (std::abs(departure->latitude) > 1e-5 || std::abs(departure->longitude) > 1e-5);
    const bool atWrongAirportBeforeStart =
        state.onGround && departureKnown && m_track.isEmpty() && !m_milestones.airborneSeen &&
        geo::greatCircleNm(state.latitude, state.longitude, departure->latitude, departure->longitude) > kDepartureTrackRadiusNm;
    if (atWrongAirportBeforeStart) {
        m_previous = state;
        return step;
    }

    step.recorded = true;
    updateFlightMilestones(m_milestones, m_previous, state, nowUtc);
    m_previous = state;
    if (landed) {
        constexpr qint64 kUnseenSec = 60;
        m_landingEstimated = nowSec - lastInFlight->epochSec > kUnseenSec;
        if (m_landingEstimated) {
            m_milestones.landingUtc = QDateTime::fromSecsSinceEpoch(estimatedLandingSec(*lastInFlight, state, nowSec), QTimeZone::utc())
                                          .toString(kStampFormat);
            step.landingEstimated = true;
        }
    }
    step.trackGrew = addTrackPoint(state, nowSec);
    step.tookOff = !wasAirborne && m_milestones.airborneSeen;
    return step;
}

// A breadcrumb when moved >= 0.15 NM, or every 15 s while moving.
bool FlightRecorder::addTrackPoint(const XPlaneAircraftState& state, qint64 nowSec) {
    if (!m_track.isEmpty()) {
        const TrackPoint& last = m_track.last();
        const double movedNm = geo::greatCircleNm(last.latitude, last.longitude, state.latitude, state.longitude);
        if (movedNm < 0.15 && (state.groundSpeedKts < 5.0 || nowSec - last.epochSec < 15)) return false;
    }
    TrackPoint tp;
    tp.latitude = state.latitude;
    tp.longitude = state.longitude;
    tp.altitudeMslFt = state.altitudeMslFt;
    tp.groundSpeedKts = state.groundSpeedKts;
    tp.windDirDeg = state.windDirTrueDeg;
    tp.windSpeedKts = state.windSpeedKts;
    tp.precipRatio = std::max(state.precipOnAircraftRatio, state.regionRainRatio);
    tp.epochSec = nowSec;
    m_track.append(tp);
    constexpr int kMaxTrackPoints = 3500;
    thinTrack(m_track, kMaxTrackPoints);
    return true;
}

QList<TrackPoint> FlightRecorder::flownTrack() const {
    const QDateTime offBlock = parseUtcDateTime(m_milestones.offBlockUtc);
    const qint64 start = offBlock.isValid() ? offBlock.toSecsSinceEpoch() - 60 : 0;
    QList<TrackPoint> flight;
    for (const TrackPoint& p : m_track) {
        if (p.epochSec >= start) flight << p;
    }
    return flight;
}

PostFlightRecord FlightRecorder::finish(const Mission& mission, const QString& defaultCaptain, const XPlaneAircraftState& state,
                                        const QDateTime& nowUtc, const QString& parkedAt) {
    m_completedLanding = landingKey();
    const auto beforeLanding = [this]() { return parseUtcDateTime(m_milestones.onBlockUtc) < parseUtcDateTime(m_milestones.landingUtc); };
    if (m_milestones.onBlockUtc.isEmpty() || beforeLanding()) {
        m_milestones.onBlockUtc = nowUtc.toUTC().toString(kStampFormat);
        if (beforeLanding()) m_milestones.onBlockUtc = m_milestones.landingUtc;
    }
    m_milestones.fuelInLbs = static_cast<int>(std::lround(std::max(0.0, state.fuelTotalLbs)));

    PostFlightRecord rec = m_milestones.toPostFlightRecord(mission, defaultCaptain);
    if (rec.actualPic.trimmed().isEmpty()) rec.actualPic = "PIC";
    if (rec.fuelOutLbs <= 0) rec.fuelOutLbs = rec.fuelInLbs;
    if (rec.fuelInLbs > rec.fuelOutLbs) rec.fuelInLbs = rec.fuelOutLbs;
    rec.remarks = QString("Auto-completed on arrival at %1 (engines off, parking brake set).").arg(parkedAt);
    if (m_landingEstimated) rec.remarks += " The landing was not seen: its time is an estimate.";
    return rec;
}

} // namespace apron
