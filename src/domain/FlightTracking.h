#pragma once

#include "AircraftSpec.h"
#include "Models.h"
#include "RunwayPlanning.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

namespace apron {

enum class FlightPhase {
    Parked,
    TaxiOut,
    Takeoff,
    Climb,
    Cruise,
    Descent,
    Approach,
    Landed,
    Arrived
};

QString toString(FlightPhase phase);

// How the wheels met the ground. A bounce belongs to the same landing: its hardest contact counts.
struct TouchdownReading {
    int serial = 0;       // counts the landings since the program started, 0 = none
    double rateFpm = 0.0; // positive = down
    double peakG = 0.0;   // within a second of a contact
    int contacts = 0;     // 1 = no bounce
    bool operator==(const TouchdownReading&) const = default;
};

// Instantaneous aircraft flight state + local/regional weather streamed from X-Plane.
struct XPlaneAircraftState {
    bool valid = false;
    QDateTime receivedAtUtc;

    // Position & attitude
    double latitude = 0.0;
    double longitude = 0.0;
    double altitudeMslFt = 0.0;
    double altitudeAglFt = 0.0;
    double headingTrueDeg = 0.0;
    double trackTrueDeg = 0.0;
    double pitchDeg = 0.0;
    double rollDeg = 0.0;

    // Speeds & vertical rate
    double groundSpeedKts = 0.0;
    double iasKts = 0.0;
    double tasKts = 0.0;
    double verticalSpeedFpm = 0.0;

    // Weight, fuel & configuration
    double fuelTotalLbs = 0.0;
    double grossWeightLbs = 0.0;
    bool onGround = true;
    bool parkingBrakeSet = true;
    bool engineRunning = false;
    bool simPaused = false;
    bool simReplay = false; // a flight of before is shown again: nothing of it counts

    // Live X-Plane weather at the aircraft & surrounding region
    double ambientTempC = 15.0;
    double windDirTrueDeg = 0.0;
    double windSpeedKts = 0.0;
    double precipOnAircraftRatio = 0.0;  // 0..1
    double icingRatio = 0.0;             // 0..1
    double qnhHpa = 1013.25;
    double visibilitySm = 10.0;
    double regionRainRatio = 0.0;        // 0..1

    double cloudBaseMslFt[3] = {0.0, 0.0, 0.0};
    double cloudTopMslFt[3] = {0.0, 0.0, 0.0};
    double cloudCoverageRatio[3] = {0.0, 0.0, 0.0};

    // X-Plane 12 only: wind of the lowest layers around the aircraft, lowest first
    static constexpr int kLowWindLayers = 4;
    bool lowWindsKnown = false;
    double lowWindAltitudeMslFt[kLowWindLayers] = {};
    double lowWindDirTrueDeg[kLowWindLayers] = {};
    double lowWindSpeedKts[kLowWindLayers] = {};
    std::optional<double> seaLevelTempC;
    std::optional<double> bumpG;
    TouchdownReading touchdown;

    // Where the simulator's weather comes from, and its clock
    int weatherSource = -1;              // -1 unknown, 0 preset, 1 real weather, 2 controlpad, 3 plugin
    bool weatherFollowsSimTime = false;  // real weather of the simulator's date instead of right now
    bool weatherTimeSourceKnown = false; // the simulator has sent weatherFollowsSimTime
    double simZuluSec = -1.0;            // seconds since midnight, -1 unknown
    double simLocalSec = -1.0;
    int simLocalDayOfYear = -1;          // 0 = 1 January
    SimAircraft simAircraft;
};

/**
 * Turbulence as the aircraft feels it: how far the load factor departs from its average over the last seconds.
 * X-Plane's own turbulence datarefs stay close to zero while it shakes the aircraft from 0.2 to 2.0 g.
 */
class BumpMeter {
public:
    static constexpr qint64 kWindowMs = 15000;
    void add(qint64 timeMs, double loadFactorG);
    void clear() { m_samples.clear(); }
    std::optional<double> peakG() const; // none before half a window
private:
    QList<QPair<qint64, double>> m_samples;
};
// "moderate, 0.7 g"; the limits are those of airliner weather reports (AMDAR): 0.15, 0.5 and 1.0 g.
QString describeBumps(double peakG);

// Measures touchdowns from samples taken many times a second: the state itself comes too seldom for that.
class LandingProbe {
public:
    void verticalSpeed(double fpm);
    void loadFactor(qint64 timeMs, double g);
    void ground(qint64 timeMs, bool onGround);
    void forgetPlace() { m_known = false; } // after a lost link: the next sample is no contact
    const TouchdownReading& reading() const { return m_reading; }

private:
    QList<double> m_descent; // the last few vertical speeds in the air
    TouchdownReading m_reading;
    double m_lastG = 1.0;
    qint64 m_leftGroundMs = 0;
    qint64 m_contactMs = -1;
    bool m_known = false;
    bool m_onGround = true;
};

// The moment X-Plane's real weather is for: the real time, or the simulator's clock when the weather
// follows it. X-Plane does not report the year; a date up to a day ahead means the
// day before, as X-Plane does it, and one further ahead last year's weather.
QDateTime simWeatherTimeUtc(const XPlaneAircraftState& state, const QDateTime& nowUtc);

// What the UTC clock in the cockpit shows, on the day that is nearest to `near`; invalid when it is not known. Flights are
// often flown at another time of the day than it is outside.
QDateTime cockpitClockUtc(const XPlaneAircraftState& state, const QDateTime& near);

// One volumetric weather radar / cloud cell streamed by X-Plane's UDP RADR protocol.
struct XPlaneRadarCell {
    double latitude = 0.0;
    double longitude = 0.0;
    double cloudBaseFt = 0.0;
    double cloudTopFt = 0.0;
    double cloudRatio = 0.0;   // 0..1
    double precipRatio = 0.0;  // 0..1
    qint64 updatedEpochSec = 0;
};

// Flown breadcrumb sample recorded while tracking an active flight.
struct TrackPoint {
    double latitude = 0.0;
    double longitude = 0.0;
    double altitudeMslFt = 0.0;
    double groundSpeedKts = 0.0;
    double windDirDeg = 0.0;
    double windSpeedKts = 0.0;
    double precipRatio = 0.0;
    qint64 epochSec = 0;
    double fuelLbs = -1.0; // -1 = not recorded, in files of older versions
};

// The aircraft at one moment of the flight.
struct FlightMoment {
    qint64 epochSec = 0;     // the PC's clock, 0 = not recorded
    double simZuluSec = -1.0; // the simulator's clock, seconds since midnight UTC, -1 = unknown
    double iasKts = 0.0;
    double groundSpeedKts = 0.0;
    double headingTrueDeg = 0.0;
    double pitchDeg = 0.0;
    double rollDeg = 0.0;
    double fuelLbs = 0.0;
    double weightLbs = 0.0;
    double windDirDeg = 0.0;
    double windKts = 0.0;
    bool known() const { return epochSec > 0; }
    bool operator==(const FlightMoment&) const = default;
};
FlightMoment momentOf(const XPlaneAircraftState& state, qint64 epochSec);

// What the debrief needs besides the track and the times.
struct FlightLog {
    FlightMoment offBlock, takeoff, landing, onBlock; // the first takeoff and the last landing
    TouchdownReading touchdown;
    double iasAt50FtKts = 0.0;     // on the last approach, 0 = unknown
    bool landingEstimated = false; // it was not seen: only its time is known, and not exactly
    double maxBumpG = 0.0;
    double maxIcing = 0.0;         // 0..1
    bool known() const { return offBlock.known() || takeoff.known() || landing.known(); }
    bool operator==(const FlightLog&) const = default;
};

// Keeps the whole flight in at most maxPoints: every second point of the older half is dropped, so the
// oldest part of the line gets coarser instead of disappearing.
void thinTrack(QList<TrackPoint>& track, int maxPoints);
inline constexpr double kDepartureTrackRadiusNm = 5.0;
// True when moving from prev to (nextLat, nextLon) is a simulator teleport / reposition jump.
bool isTrackTeleportJump(const TrackPoint& prev, double nextLat, double nextLon, qint64 nextEpochSec);
// Drops any track segment preceding a teleport jump and rejects ground tracks not starting near departure.
QList<TrackPoint> sanitizeFlightTrack(const QList<TrackPoint>& track, const Airport* departureAirport, bool airborneSeen);
// The aircraft at one moment of a recorded track, between its two nearest points.
XPlaneAircraftState stateOnTrack(const QList<TrackPoint>& track, qint64 epochSec);

// Ordered waypoint node of the planned route polyline.
struct RouteNode {
    QString ident;
    QString name;
    QString type; // DEP, ARR, WAYPOINT, VOR, NDB, AIRPORT
    double latitude = 0.0;
    double longitude = 0.0;
    int plannedAltFt = 0;
    double cumulativeNm = 0.0;
};

// Weather observation at an airport along the route or in the vicinity of the aircraft.
struct RouteWeatherStation {
    QString icao;
    QString name;
    QString role; // "DEP", "ARR", "ALT", "ROUTE", "NEAR ACFT"
    double latitude = 0.0;
    double longitude = 0.0;
    double distanceAlongRouteNm = 0.0;
    double crossTrackNm = 0.0;
    double distanceFromAircraftNm = 0.0;
    bool fromXPlaneRealWeather = false;
    StationWeather weather;
};

// Live navigation & progress metrics against the planned mission route.
struct RouteProgress {
    bool hasRoute = false;
    bool hasAircraft = false;
    FlightPhase phase = FlightPhase::Parked;

    int activeLegIndex = 0; // segment [activeLegIndex -> activeLegIndex + 1]
    QString fromIdent;
    QString toIdent;
    double distToNextNm = 0.0;
    double bearingToNextDeg = 0.0;
    double crossTrackErrorNm = 0.0; // >0 right of course, <0 left of course

    double totalRouteNm = 0.0;
    double distanceFlownNm = 0.0;
    double distanceRemainingNm = 0.0;
    double directToDestNm = 0.0;
    double directFromDepNm = 0.0;
    double progressFraction = 0.0; // 0..1

    int eteRemainingMin = 0;
    QDateTime etaUtc;
    WindComponents aloftWind;
};

// Automatic OOOI (Out / Off / On / In) block & fuel milestones captured from X-Plane.
struct LiveFlightMilestones {
    QString missionId;
    bool airborneSeen = false;
    QString offBlockUtc; // yyyy-MM-ddTHH:mm
    QString takeoffUtc;
    QString landingUtc;
    QString onBlockUtc;
    int fuelOutLbs = 0;
    int fuelInLbs = 0;
    int landings = 0;

    bool hasAnyMilestone() const {
        return !offBlockUtc.isEmpty() || !takeoffUtc.isEmpty() ||
               !landingUtc.isEmpty() || !onBlockUtc.isEmpty();
    }

    PostFlightRecord toPostFlightRecord(const Mission& mission, const QString& defaultCaptain) const;
    bool operator==(const LiveFlightMilestones&) const = default;
};

// The aircraft was last seen in the air and stands on the ground now. True when it landed in between, also when that was
// not seen because the program or its link was closed; false when the simulator was put somewhere else. `departure` and
// `arrival` can be null.
bool landedSince(const TrackPoint& lastInFlight, const XPlaneAircraftState& now, qint64 nowEpochSec,
                 const Airport* departure, const Airport* arrival);
// When that landing was, from the distance and the ground speed. Between the two times.
qint64 estimatedLandingSec(const TrackPoint& lastInFlight, const XPlaneAircraftState& now, qint64 nowEpochSec);

struct CorridorMatch {
    bool matched = false;
    bool nearRoute = false;
    bool nearAircraft = false;
    double distanceAlongRouteNm = 0.0;
    double crossTrackAbsNm = 0.0;
    double distanceFromAircraftNm = 0.0;
};

QList<RouteNode> buildRouteNodes(
    const Mission* mission,
    const Airport* dep,
    const Airport* arr
);

FlightPhase detectFlightPhase(
    const XPlaneAircraftState& state,
    double distFromDepNm,
    double distToArrNm,
    int plannedCruiseAltFt,
    bool hasBeenAirborne = false
);

RouteProgress computeRouteProgress(
    const XPlaneAircraftState& state,
    const Mission* mission,
    const Airport* dep,
    const Airport* arr,
    const Aircraft* aircraft = nullptr
);

CorridorMatch matchPointToRouteAndAircraft(
    double latDeg,
    double lonDeg,
    const QList<RouteNode>& routeNodes,
    const XPlaneAircraftState* aircraftState,
    double maxRouteCorridorNm = 85.0,
    double maxAircraftRadiusNm = 140.0
);

void updateFlightMilestones(
    LiveFlightMilestones& milestones,
    const std::optional<XPlaneAircraftState>& previous,
    const XPlaneAircraftState& current,
    const QDateTime& nowUtc
);

// Automatic end-of-mission evaluation after landing: engines shut down, parking brake set, and at the
// arrival airport. Any stand there counts, not only the briefed one: a plugin cannot keep a stand free of
// X-Plane's parked or AI aircraft. The stand the aircraft stopped at (within 50 m) is recorded.
struct MissionEndCheck {
    static constexpr double kArrivalAirportMaxDistanceNm = 5.0;
    static constexpr double kArrivalParkingMaxDistanceM = 50.0;

    bool eligible = false;               // Mission is Released/InFlight and has landed after being airborne
    bool onGroundStopped = false;        // On ground with groundspeed < 1.5 kt
    bool enginesOff = false;             // All monitored engines shut down
    bool parkingBrakeSet = false;        // Parking brake engaged
    bool arrivalAirportKnown = false;
    bool arrivalAirportOk = true;
    double distanceToAirportNm = 0.0;
    QString arrivalIcao;

    bool arrivalParkingRequired = false; // Briefed arrival stand exists with coordinates on arrival airport
    bool arrivalParkingOk = true;        // At the briefed stand (informational: it does not block completion)
    double distanceToParkingM = 0.0;
    QString arrivalStandName;            // Briefed arrival stand
    QString parkedStandName;             // Stand of the arrival airport within 50 m of the aircraft, if any

    bool shouldComplete() const {
        return eligible && onGroundStopped && enginesOff && parkingBrakeSet && (arrivalAirportOk || atAlternate);
    }
    // Anywhere else it may be a stop on the way: then only when the pilot asks for it.
    bool canCompleteHere() const {
        return eligible && onGroundStopped && enginesOff && parkingBrakeSet && (arrivalAirportOk || diverted());
    }

    // Set when it is not at the arrival but at another airport of the directory
    QString landedAirportId;
    QString landedIcao;
    bool atAlternate = false;

    bool diverted() const { return !landedAirportId.isEmpty(); }
    // "LSGG stand 69 (briefed 48A)", "LSGG stand 48A", "LSGG", "LFLL stand 5 (diverted from LSGG)" or "destination".
    QString parkedAt() const;

    QString statusSummary() const;
};

MissionEndCheck evaluateMissionEnd(
    const Mission& mission,
    const Airport* arrivalAirport,
    const LiveFlightMilestones& milestones,
    const XPlaneAircraftState& state,
    const QList<Airport>& directory = {} // where else it can have landed
);

// Formats X-Plane's lowest significant cloud layer at the aircraft ("BKN 3200-8400 FT", "CLR").
QString formatAircraftCloudSummary(const XPlaneAircraftState& state);

} // namespace apron
