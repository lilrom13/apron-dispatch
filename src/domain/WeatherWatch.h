#pragma once

#include "FlightTracking.h"
#include "Models.h"
#include "RouteWeather.h"
#include "WeatherLayers.h"

#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

// All tunable limits, times and distances of the weather watch in one place.
struct WeatherWatchSettings {
    // Timing & lookahead
    int checkIntervalSec = 60;
    int simAcceleratedCheckSec = 300; // at least every 5 min of sim time under time acceleration
    int lookaheadMin = 60;
    int speedAverageWindowSec = 300;  // 5-minute cruise ground-speed average
    double cruiseAltDeviationFt = 1000.0;
    double sampleStepNm = 10.0;

    // Weather movement (advection)
    bool useMovement = true;          // switchable: false sets V = 0 (pure time blend)
    double movementSegmentNm = 60.0;
    double matchWindowNm = 90.0;
    double matchSearchRadiusNm = 90.0;
    double matchSearchStepNm = 15.0;
    double matchMinCorrelation = 0.60;
    double confidenceDisagreeKts = 15.0;
    double confidenceDisagreeRatio = 0.50;
    double radarConfirmRadiusNm = 20.0;

    // Spatial corridors & pause guards
    double corridorOnPathNm = 10.0;
    double corridorNearbyNm = 20.0;
    double offRoutePauseNm = 50.0;
    double quietBelowAglFt = 1000.0;

    // Hazard thresholds (caution / warning / ends-below hysteresis)
    double stormTopMarginFt = 2000.0;
    double stormCautionCoverPct = 10.0;
    double stormWarningCoverPct = 30.0;
    double stormClearCoverPct = 7.0;

    double turbAltMarginFt = 2000.0;
    double turbCautionEdr = 0.20;
    double turbWarningEdr = 0.45;
    double turbClearEdr = 0.17;

    double icingCloudCoverPct = 50.0;
    double icingWarmC = 0.0;
    double icingColdC = -20.0;
    double icingCautionLengthNm = 20.0;
    double icingClearLengthNm = 10.0;

    int airportLookaheadMin = 60;
    int airportCautionCeilingFt = 1000;
    double airportCautionVisSm = 3.0;
    int airportWarningCeilingFt = 500;
    double airportWarningVisSm = 1.0;
    double airportClearFactor = 1.20; // 20 % better than caution limit

    double crosswindCautionFactor = 0.80;
    double crosswindClearFactor = 0.70;

    double fuelClearFactor = 1.05; // 5 % above caution limit

    // Significant change & lifecycle
    double sameHazardDistanceNm = 30.0;
    double growthRatioThreshold = 0.50;
    double growthMinDeltaNm = 20.0;
    int confirmChecks = 2;
    int clearChecks = 2;
    int urgentWarningMin = 10;
    int repeatWarningMin = 15;
    int clearedKeepMin = 5;
};

enum class WeatherWatchStatus {
    On,
    OffNoMission,
    OffNotRealWeather,
    OffNoForecast,
    OffOnGround,
    OffOffRoute,
    OffPaused
};

enum class WatchAlertLevel { None, Caution, Warning };
enum class WatchConfidence { Low, Medium, High };
enum class WatchAlertLifecycle { Candidate, Active, Acknowledged, Cleared };
enum class WatchHazardKind { Storm, Turbulence, Icing, AirportCeilingVis, Crosswind, LandingFuel };

QString toString(WeatherWatchStatus s);
QString toString(WatchAlertLevel l);
QString toString(WatchConfidence c);
QString toString(WatchAlertLifecycle s);
QString toString(WatchHazardKind k);

WeatherWatchStatus watchStatusFromString(const QString& s);
WatchAlertLevel watchLevelFromString(const QString& s);
WatchConfidence watchConfidenceFromString(const QString& s);
WatchAlertLifecycle watchLifecycleFromString(const QString& s);
WatchHazardKind watchKindFromString(const QString& s);

// A detected hazard on or near the flight path (before/after comparison with crew knowledge).
struct WatchHazard {
    WatchHazardKind kind = WatchHazardKind::Storm;
    WatchAlertLevel level = WatchAlertLevel::Caution;
    WatchConfidence confidence = WatchConfidence::Medium;
    bool onPath = true;       // false = 10..20 NM nearby, app-only
    double fromNm = 0.0;      // along route from departure
    double toNm = 0.0;
    int baseFt = 0;
    int topFt = 0;
    double value = 0.0;       // storm cover %, EDR, icing length NM, crosswind kt, fuel margin lb
    double distanceAheadNm = 0.0;
    QDateTime reachedUtc;
    QString airportIcao;
    QString title;
    QStringList lines;
    QString movementLine;
    bool briefed = false;
    bool worsened = false;
};

// Tracked alert kept across checks and persisted in live-flight.json.
struct WatchAlert {
    QString id;
    int revision = 1;
    WatchAlertLifecycle lifecycle = WatchAlertLifecycle::Candidate;
    WatchAlertLevel level = WatchAlertLevel::Caution;
    WatchConfidence confidence = WatchConfidence::Medium;
    WatchHazardKind kind = WatchHazardKind::Storm;
    QString title;
    QStringList lines;
    QString note;             // e.g. "Not in the briefing", "Worse than briefed"
    double distanceNm = 0.0;  // distance ahead of aircraft
    QDateTime reachedUtc;
    bool sound = false;       // decided per message by the app
    bool voiceAllowed = true; // false below quietBelowAglFt
    bool acknowledged = false;
    bool repeatSent = false;
    int confirmCount = 1;
    int clearCount = 0;
    QDateTime clearedUtc;
    QString clearReason;      // "passed", "improved", "mission_ended"

    // Matching footprint along the route
    double fromNm = 0.0;
    double toNm = 0.0;
    int baseFt = 0;
    int topFt = 0;
    QString airportIcao;
    double peakValue = 0.0;
    double announcedLengthNm = 0.0; // when the crew was last told: growth counts from there
    bool endNotSeen = false;        // it went on beyond the searched part of the route
    bool isOpen() const {
        return lifecycle == WatchAlertLifecycle::Active || lifecycle == WatchAlertLifecycle::Acknowledged;
    }
};

struct SpeedSample {
    qint64 epochSec = 0;
    double groundSpeedKts = 0.0;
};

struct WeatherWatchState {
    QString missionId;
    WeatherWatchStatus status = WeatherWatchStatus::OffNoMission;
    QDateTime lastCheckedUtc;
    QString lastForecastKey; // changes when sim clock or forecast files jump
    int nextAlertSeq = 1;
    QList<SpeedSample> speedSamples;
    QList<WatchAlert> alerts;
    QList<WatchHazard> nearbyHazards; // 10..20 NM away or low-confidence (app-only)
    QStringList clearedBriefedNotes;  // briefed hazards that are no longer on the route
};

struct ForecastSnapshot {
    QDateTime validUtc;
    WeatherFieldSource source;
    bool isValid() const { return validUtc.isValid() && static_cast<bool>(source); }
};

struct WeatherWatchInput {
    QDateTime nowUtc; // always xplaneWeatherTimeUtc(), never the PC wall clock
    bool connected = false;
    bool missionActive = false;
    QString missionId;
    QString missionRouteKey;

    XPlaneAircraftState aircraft;
    QList<RouteNode> route;
    FlightPath flightPath;
    int plannedCruiseKts = 350;
    double cruiseFuelFlowLph = 0.0; // counts when the plan has no burn from here to the landing
    int toGoBurnLbs = 0;            // as planned, 0 = not known
    int toGoMin = 0;
    int reserveFuelLbs = 0;
    int contingencyFuelLbs = 0;

    QString arrivalIcao;
    QString alternateIcao;
    std::optional<RunwayEnd> arrivalRunway;
    int maxCrosswindKts = 0;

    ForecastSnapshot forecastBefore; // F0 (valid at T0 <= nowUtc)
    ForecastSnapshot forecastAfter;  // F1 (valid at T1 > nowUtc)
    QString forecastKey;             // identifies the loaded forecast pair/version

    QList<XPlaneRadarCell> radarCells;
    QList<RouteWeatherStation> airportReports;
    WeatherBriefing releasedBriefing;
};

struct WeatherWatchOutput {
    WeatherWatchState state;
    QList<WatchAlert> toSend;                 // alerts to emit to plugin (new, revised, or repeated)
    QList<QPair<QString, QString>> toClear;   // (id, reason: "passed" | "improved" | "mission_ended")
    WatchAlertLevel soundLevel = WatchAlertLevel::None;
};

// Pure evaluation step: no files, no network, no timers, no widgets.
WeatherWatchOutput evaluateWeatherWatch(const WeatherWatchInput& input,
                                        const WeatherWatchState& previous,
                                        const WeatherWatchSettings& settings = {});

// Marks an open alert acknowledged by the pilot (matching id and revision). Returns true if state changed.
bool acknowledgeWatchAlert(WeatherWatchState& state, const QString& id, int revision);

// Resets candidates (e.g. when the sim clock or weather changes) while preserving acknowledged alerts.
void dropWatchCandidates(WeatherWatchState& state);

} // namespace apron
