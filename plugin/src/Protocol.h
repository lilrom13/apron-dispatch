#pragma once

#include "ChecklistRun.h"

#include <cstdint>
#include <string>
#include <vector>

namespace apron_plugin {

inline constexpr int kProtocolVersion = 1;
inline constexpr uint16_t kDefaultPort = 8771;
inline constexpr size_t kMaxLineBytes = 16 * 1024;
inline constexpr double kDepartureMaxDistanceNm = 5.0;
inline constexpr double kParkingMaxDistanceM = 50.0;   // within 50 m of briefed parking stand
inline constexpr int64_t kMaxEarlyBeforeDepSec = 3600; // max 1 hour before briefed departure UTC
inline constexpr int64_t kMaxLateAfterDepSec = 3600;   // up to 1 hour after briefed departure UTC
inline constexpr int64_t kDefaultPreDepOffsetSec = 15 * 60; // Set Time places sim 15 min before departure

struct MissionItem {
    std::string id;
    std::string label; // e.g. "VA-2612-001 (LFPB -> LSGG) [RELEASED]"
};

struct AircraftConfig {
    bool available = false;
    std::string missionId;
    std::string missionCode;
    std::string aircraftLabel;
    std::string departureIcao;
    bool hasDeparturePos = false;
    double departureLat = 0.0;
    double departureLon = 0.0;
    std::string departureParking;
    bool hasDepartureParkingPos = false;
    double departureParkingLat = 0.0;
    double departureParkingLon = 0.0;
    double departureParkingHdg = 0.0;
    std::string departureUtc;
    int64_t departureEpochSec = 0;
    std::string arrivalIcao;
    bool hasArrivalPos = false;
    double arrivalLat = 0.0;
    double arrivalLon = 0.0;
    std::string arrivalParking;
    bool hasArrivalParkingPos = false;
    double arrivalParkingLat = 0.0;
    double arrivalParkingLon = 0.0;
    double arrivalParkingHdg = 0.0;
    bool missionStarted = false;
    bool missionCompleted = false;
    double bowKg = 0.0; // empty aircraft with crew, 0 when unknown
    double payloadKg = 0.0;
    double fuelKg = 0.0;
    int fuelLbs = 0;
    int paxCount = 0;
    int baggageKg = 0;
    int cargoKg = 0;
    int plannedCruiseAltFt = 0;
    std::string alternateIcao; // empty without one
    bool loadsInPounds = false;
    bool weightsInKilograms = false; // fuel and aircraft weights
    bool hasCg = false;
    double cgArmIn = 0.0;
    double cgEnvelopePct = -1.0; // 0..100 between fwd and aft limits (-1 if unknown)
    double cgShiftM = 0.0;       // (cgArmIn - bowArmIn) in meters
    std::vector<double> stationsKg;
};

struct PreflightReadiness {
    bool onGround = false;
    bool airportKnown = false;
    bool airportOk = false;
    double distanceToDepNm = 0.0;

    bool parkingRequired = false;
    bool parkingOk = true;
    double distanceToParkingM = 0.0;

    bool timeKnown = false;
    bool timeOk = false;
    int64_t simUtcEpochSec = 0;
    int64_t depUtcEpochSec = 0;
    int deltaMin = 0; // simUtc - depUtc (negative = early, positive = late)

    bool weatherKnown = false;
    bool weatherOk = true;
    int weatherSource = -1; // X-Plane 12: 1 = Real Weather

    bool loadRequired = false;
    bool loadOk = true;

    bool canStart() const {
        return onGround && airportOk && parkingOk && timeOk && weatherOk && loadOk;
    }
};

enum class TimelineStage {
    PreTakeoff = 0,
    Takeoff,
    Cruise,
    Descent,
    Landing,
    Parking,
    Completed
};

struct MissionTimeline {
    bool active = false;
    std::string missionId;
    double startElapsedSec = 0.0;
    double endElapsedSec = 0.0;
    int64_t plannedTakeoffUtcSec = 0;

    // 7 timeline milestone UTC timestamps (epoch seconds, 0 = not yet reached)
    int64_t startedUtcSec = 0;
    int64_t takeoffUtcSec = 0;
    int64_t cruiseUtcSec = 0;
    int64_t descentUtcSec = 0;
    int64_t landingUtcSec = 0;
    int64_t parkingUtcSec = 0;
    int64_t completedUtcSec = 0;

    double peakAltMslFt = 0.0;
    double totalRouteNm = 0.0;
    double distToDestNm = 0.0;
    double progress01 = 0.0; // 0.0 (Departure/START) .. 1.0 (Destination/END)
    TimelineStage stage = TimelineStage::PreTakeoff;
    bool awaitingAppCompletion = false;
    bool completed = false;
    std::string completedSummary;
};

struct ArrivalReadiness {
    bool onGround = false;
    bool stopped = false;
    bool airportKnown = false;
    bool airportOk = false;
    double distanceToArrNm = 0.0;

    bool parkingRequired = false;
    bool parkingOk = true;
    double distanceToParkingM = 0.0;

    bool enginesOff = false;
    bool parkingBrakeSet = false;

    // Any stand of the arrival airport will do (the briefed one can be taken); parkingOk is informational.
    bool allMet() const {
        return onGround && stopped && airportOk && enginesOff && parkingBrakeSet;
    }
};

struct CockpitAlert {
    std::string id;
    int revision = 1;
    std::string level;       // "caution" or "warning"
    std::string word;        // "Storm", "Turbulence", "Icing", "Destination", "Crosswind", "Fuel"
    std::string title;
    std::vector<std::string> lines;
    std::string note;
    std::string confidence;  // "low", "medium", "high"
    double distanceNm = 0.0;
    std::string reachedUtc;
    int64_t reachedEpochSec = 0; // in the PC's clock, whatever the simulator's is
    bool sound = false;
    bool voiceAllowed = true;
    bool acknowledged = false;
    bool heldBelowAgl = false;
};

struct ApplyResult {
    bool isPing = false;
    bool openWindow = false;
    bool newAlertArrived = false;
    bool checklistsChanged = false;
    bool missionStartedReply = false;
    bool missionStartedOk = false;
    std::string missionStartedMessage;
    bool missionCompletedReply = false;
    std::string missionCompletedMessage;
    bool flightPlanReply = false;
    std::string flightPlanMissionId;
    std::string flightPlanName;    // of the file in Output/FMS plans
    std::string flightPlanText;    // in X-Plane's format, empty = none
    std::string flightPlanMessage; // why there is none, or what is left to do
    int chimeLevel = 0;      // 0 = none, 1 = caution, 2 = warning
    bool speak = false;
    std::string speakText;
};

struct PluginLinkState {
    bool connected = false;
    bool protocolMismatch = false;
    std::string appVersion;
    std::string watchStatus = "off_paused";
    std::string checkedUtc;
    std::string missionCode;
    int64_t disconnectedSinceSec = 0;

    std::vector<MissionItem> missions;
    std::string selectedMissionId;
    AircraftConfig aircraftConfig;
    std::string startedMissionId;
    std::string startedMessage;
    std::string completedMissionId;
    std::string completedMessage;
    std::string flightInfoMissionId;
    std::vector<std::string> flightInfo; // the next point and the fuel, ready to show
    std::vector<CockpitChecklist> checklists; // of the tracked mission's aircraft

    std::vector<CockpitAlert> alerts;
    size_t currentIndex = 0;

    std::string selectedMissionLabel() const;
    bool isSelectedMissionStarted() const;
    bool isSelectedMissionCompleted() const;
};

// Parse/format ISO-8601 UTC timestamp ("YYYY-MM-DDTHH:MM:SSZ").
int64_t parseIsoUtcEpoch(const std::string& iso);
std::string formatIsoUtc(int64_t epochSec);
std::string formatHhMmZ(int64_t epochSec);

// Apply one newline-stripped JSON line from Apron Dispatch.
ApplyResult applyServerMessage(PluginLinkState& state, const std::string& line, int64_t nowEpochSec,
                               bool lowAgl);

// Release any caution alerts that were held below 1,000 ft AGL once the aircraft climbs above 1,000 ft AGL.
ApplyResult releaseHeldAlerts(PluginLinkState& state);

// The alerts that are on show: held ones are not. The index of the current one, or alerts.size() when there is none.
std::vector<size_t> visibleAlerts(const PluginLinkState& state);
size_t currentAlert(const PluginLinkState& state);
void stepAlert(PluginLinkState& state, int direction);

// Encoders for messages sent to Apron Dispatch (newline-terminated JSON).
std::string encodeHello(const std::string& pluginVersion, const std::string& xplaneVersion);
std::string encodeAck(const std::string& id, int revision);
std::string encodeSelectMission(const std::string& missionId);
std::string encodeStartMission(const std::string& missionId, bool aircraftConfigured,
                               const std::string& airportIcao, const std::string& simUtcIso);
std::string encodeEndMission(const std::string& missionId);
std::string encodeAbortMission(const std::string& missionId);
std::string encodeCompleteMission(const std::string& missionId);
std::string encodeRequestFlightPlan(const std::string& missionId);
std::string encodePing();

// What X-Plane's own flight plan form does not take from the FMS, to type there
std::string flightPlanFormText(const AircraftConfig& cfg);

// Format elapsed seconds as "T+HH:MM:SS".
std::string formatMissionTimer(double elapsedSec);

// Human-readable reason for non-"on" watchStatus values.
std::string watchStatusMessage(const std::string& status);

// Pure pre-flight checks (airport + sim UTC time) and X-Plane time setter math.
double greatCircleNm(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg);
int64_t simUtcEpochFromDatarefs(int localDateDays, double zuluSec, double localSec,
                                double lonDeg, int64_t referenceEpochSec);
void computeSetTimeDatarefs(int64_t targetUtcEpochSec, double lonDeg,
                            int& outLocalDateDays, float& outZuluSec);
PreflightReadiness evaluatePreflightReadiness(const AircraftConfig& cfg,
                                              bool onGround, double acLat, double acLon,
                                              int localDateDays, double zuluSec, double localSec,
                                              int64_t wallEpochSec,
                                              int weatherSource = 1,
                                              bool loadOk = true);
ArrivalReadiness evaluateArrivalReadiness(const AircraftConfig& cfg,
                                          bool onGround, double acLat, double acLon,
                                          double groundSpeedKts, bool anyEngineRunning,
                                          bool parkingBrakeSet);

// Active mission timeline state machine (START -> T/O -> CRZ -> DES -> LDG -> PARK -> END).
void startMissionTimeline(MissionTimeline& tl, const AircraftConfig& cfg,
                          double simElapsedSec, int64_t simUtcSec);
void updateMissionTimeline(MissionTimeline& tl, const AircraftConfig& cfg,
                           int64_t simUtcSec,
                           bool onGround, double acLat, double acLon,
                           double altMslFt, double aglFt, double vsFpm,
                           double groundSpeedKts, bool anyEngineRunning,
                           bool parkingBrakeSet);
void markTimelineCompleted(MissionTimeline& tl, double simElapsedSec, int64_t simUtcSec,
                           const std::string& summary);

// Pure distribution helpers for aircraft load, fuel, and CG.
// X-Plane 12 adds a nose and a tail station of 1 kg to every aircraft: they are not seats.
constexpr float kMinStationKg = 1.5f;
// The crew is the BOW less X-Plane's empty weight. 0 when that cannot be a crew (another aircraft, or a wrong BOW).
double crewWeightKg(double bowKg, double xpEmptyKg);
// The crew takes the front stations, the payload the room that is left.
std::vector<float> distributePayloadToStations(double totalPayloadKg,
                                               const std::vector<double>& briefingStationsKg,
                                               const std::vector<float>& xpStationMaxKg,
                                               const std::vector<float>& xpStationRefZ,
                                               double crewKg = 0.0);
std::vector<float> distributeFuelToTanks(double totalFuelKg, const std::vector<float>& tankRatios);
float computeTargetCgOffsetZ(const AircraftConfig& cfg, float acfCgZFwd, float acfCgZAft);

} // namespace apron_plugin
