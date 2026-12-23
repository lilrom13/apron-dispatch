#pragma once

#include "FlightTracking.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

namespace apron {

// Follows one flight of a mission from the states that the simulator sends: the flown track, and the off/out/on/in
// times. It knows when the simulator was put somewhere else, and finds a landing that was not seen because the link or
// the program was closed. Storing it and changing the mission is up to the controller.
class FlightRecorder {
public:
    struct Step {
        bool modeChanged = false;      // pause, weather source, or ground/air, since the state before
        bool startedAgain = false;     // the simulator was put somewhere else: the record before that is gone
        bool recorded = false;         // not while parked at another airport before the start
        bool tookOff = false;
        bool trackGrew = false;
        bool landingEstimated = false; // it landed while nobody was looking
    };

    void reset(QString missionId); // a copy: it can be the one of this record
    void setMissionId(const QString& missionId) { m_milestones.missionId = missionId; }
    // Goes on with a flight of an earlier run of the program.
    void restore(const LiveFlightMilestones& milestones, const QList<TrackPoint>& track, const Airport* departure,
                 const FlightLog& log = {});

    Step update(const XPlaneAircraftState& state, const QDateTime& nowUtc, const Airport* departure, const Airport* arrival);

    const LiveFlightMilestones& milestones() const { return m_milestones; }
    const QList<TrackPoint>& track() const { return m_track; }
    const FlightLog& log() const { return m_log; }
    QList<TrackPoint> flownTrack() const; // from the stand on; the track has the whole session

    // A mission is completed by itself once for each landing: not again when that was undone, or when it failed.
    bool canCompleteByItself() const { return m_completedLanding != landingKey(); }
    void allowCompletionAgain() { m_completedLanding.clear(); }
    // The post-flight record at the stand. Counts as the one completion of this landing.
    PostFlightRecord finish(const Mission& mission, const QString& defaultCaptain, const XPlaneAircraftState& state,
                            const QDateTime& nowUtc, const QString& parkedAt);

private:
    std::optional<TrackPoint> lastSeenInFlight(const XPlaneAircraftState& state, qint64 nowSec) const;
    bool addTrackPoint(const XPlaneAircraftState& state, qint64 nowSec);
    void addToLog(const LiveFlightMilestones& before, const XPlaneAircraftState& state, qint64 nowSec);
    QString landingKey() const { return QString("%1|%2").arg(m_milestones.landingUtc).arg(m_milestones.landings); }

    LiveFlightMilestones m_milestones;
    QList<TrackPoint> m_track;
    FlightLog m_log;
    std::optional<XPlaneAircraftState> m_previous;
    qint64 m_lastOnGroundSec = 0;
    int m_earlierTouchdowns = 0; // readings up to this one are of the time before
    QString m_completedLanding;
};

} // namespace apron
