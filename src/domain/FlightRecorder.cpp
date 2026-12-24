#include "FlightRecorder.h"
#include "AviationCalc.h"
#include "Geo.h"
#include "Language.h"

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

void FlightRecorder::restore(const LiveFlightMilestones& milestones, const QList<TrackPoint>& track, const Airport* departure,
                             const FlightLog& log) {
    reset(milestones.missionId);
    m_milestones = milestones;
    m_log = log;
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
    const LiveFlightMilestones before = m_milestones;
    updateFlightMilestones(m_milestones, m_previous, state, nowUtc);
    m_previous = state;
    constexpr qint64 kBounceSec = 10;
    if (before.landings > 0 && m_milestones.landings > before.landings && nowSec - m_lastOnGroundSec < kBounceSec) {
        m_milestones.landings = before.landings; // a bounce is no second landing
        m_milestones.landingUtc = before.landingUtc;
    }
    addToLog(before, state, nowSec);
    if (landed && nowSec - lastInFlight->epochSec > 60) {
        const qint64 landingSec = estimatedLandingSec(*lastInFlight, state, nowSec);
        m_milestones.landingUtc = QDateTime::fromSecsSinceEpoch(landingSec, QTimeZone::utc()).toString(kStampFormat);
        const double simSec = state.simZuluSec < 0.0 ? -1.0 : std::fmod(state.simZuluSec - static_cast<double>(nowSec - landingSec) + 86400.0 * 7, 86400.0);
        m_log.landing = {};
        m_log.landing.epochSec = landingSec;
        m_log.landing.simZuluSec = simSec;
        m_log.landingEstimated = true;
        step.landingEstimated = true;
    }
    step.trackGrew = addTrackPoint(state, nowSec);
    step.tookOff = !wasAirborne && m_milestones.airborneSeen;
    return step;
}

void FlightRecorder::addToLog(const LiveFlightMilestones& before, const XPlaneAircraftState& state, qint64 nowSec) {
    const LiveFlightMilestones& now = m_milestones;
    const FlightMoment moment = momentOf(state, nowSec);
    if (before.offBlockUtc.isEmpty() && !now.offBlockUtc.isEmpty() && state.onGround) m_log.offBlock = moment;
    if (!before.airborneSeen && now.airborneSeen) {
        if (m_lastOnGroundSec > 0) m_log.takeoff = moment; // else it was already flying when the recording began
        m_earlierTouchdowns = state.touchdown.serial;
    }
    if (!state.onGround) {
        constexpr double kClearOfGroundFt = 200.0;
        if (state.altitudeAglFt > kClearOfGroundFt) {
            m_log.iasAt50FtKts = 0.0;
            m_earlierTouchdowns = state.touchdown.serial;
        } else if (state.altitudeAglFt <= 50.0 && m_log.iasAt50FtKts <= 0.0 && state.verticalSpeedFpm < 0.0) {
            m_log.iasAt50FtKts = state.iasKts;
        }
        if (!state.simPaused) m_log.maxBumpG = std::max(m_log.maxBumpG, state.bumpG.value_or(0.0));
        m_log.maxIcing = std::max(m_log.maxIcing, state.icingRatio);
    }
    if (now.landings > before.landings) {
        m_log.landing = moment;
        m_log.landingEstimated = false;
        m_log.touchdown = {};
    }
    // The reading grows for a second after the contact, and with a bounce.
    if (state.onGround && m_log.landing.known() && state.touchdown.serial > m_earlierTouchdowns) m_log.touchdown = state.touchdown;
    if (now.onBlockUtc.isEmpty()) m_log.onBlock = {};
    else if (before.onBlockUtc.isEmpty()) m_log.onBlock = moment;
    if (state.onGround) m_lastOnGroundSec = nowSec;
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
    tp.fuelLbs = state.fuelTotalLbs;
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
    if (!m_log.onBlock.known()) m_log.onBlock = momentOf(state, nowUtc.toSecsSinceEpoch());
    m_log.onBlock.fuelLbs = state.fuelTotalLbs;
    m_milestones.fuelInLbs = static_cast<int>(std::lround(std::max(0.0, state.fuelTotalLbs)));

    PostFlightRecord rec = m_milestones.toPostFlightRecord(mission, defaultCaptain);
    if (rec.actualPic.trimmed().isEmpty()) rec.actualPic = "PIC";
    if (rec.fuelOutLbs <= 0) rec.fuelOutLbs = rec.fuelInLbs;
    if (rec.fuelInLbs > rec.fuelOutLbs) rec.fuelInLbs = rec.fuelOutLbs;
    rec.remarks = tl("Auto-completed on arrival at %1 (engines off, parking brake set).").arg(parkedAt);
    if (m_log.landingEstimated) rec.remarks += tl(" The landing was not seen: its time is an estimate.");
    return rec;
}

} // namespace apron
