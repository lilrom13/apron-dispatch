#pragma once

#include "Models.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace apron {

// Performance tables of one aircraft type. The program ships none: the figures come from an aircraft file that
// the user adds (docs/wiki/Aircraft-Files.md, read by services/AircraftTypeFile). This file is the method only:
// how a table is looked up.

// Runway surfaces. Others (snow, standing water) have the names the aircraft file gives them.
inline const QString kDryRunway = QStringLiteral("dry");
inline const QString kWetRunway = QStringLiteral("wet");

struct TakeoffRow {
    QString flaps;
    bool antiIce = false;
    QString runway = kDryRunway; // or wet
    int pressureAltFt = 0;
    int oatC = 15;
    int weightLbs = 0;
    int v1Kias = 0;
    int vrKias = 0;
    int v2Kias = 0;
    int fieldLengthFt = 0; // 0 = the chart gives no figure here
    // The same with 10 kt tailwind and 10, 20 and 30 kt headwind. 0 = not in the file.
    int v1Tw10Kias = 0;
    int fieldTw10Ft = 0;
    int v1Hw10Kias = 0;
    int fieldHw10Ft = 0;
    int v1Hw20Kias = 0;
    int fieldHw20Ft = 0;
    int v1Hw30Kias = 0;
    int fieldHw30Ft = 0;
};

struct LandingRow {
    QString flaps;
    int pressureAltFt = 0;
    int oatC = 15;
    int weightLbs = 0;
    int vappKias = 0;
    int vrefKias = 0;
    int distanceFt = 0; // on a dry runway without wind; 0 = the chart gives no figure here
    int distanceTw10Ft = 0;
    int distanceHw10Ft = 0;
    int distanceHw20Ft = 0;
    int distanceHw30Ft = 0;
};

// Highest takeoff weight that still climbs well enough with one engine. 0 = no takeoff allowed here.
struct TakeoffLimitRow {
    QString flaps;
    bool antiIce = false;
    int pressureAltFt = 0;
    int oatC = 15;
    int maxLbs = 0;
};

// Highest landing weight for the climb after a missed approach and for the brakes.
struct LandingLimitRow {
    QString flaps;
    int pressureAltFt = 0;
    int oatC = 15;
    double slopePercent = 0.0; // level, or negative = downhill
    int windKts = 0;           // none, or negative = tailwind
    int maxLbs = 0;
};

// Climb gradient with one engine, without wind. Segments: "second", "enroute", "approach".
struct ClimbGradientRow {
    QString segment;
    QString flaps;
    bool antiIce = false;
    int pressureAltFt = 0;
    int oatC = 15;
    int weightLbs = 0;
    double percent = 0.0;
};

// Distance needed on a wet or covered runway for the distance needed on a dry one.
struct RunwayConditionRow {
    QString phase; // "takeoff" or "landing"
    QString flaps;
    QString condition;
    int dryFt = 0;
    int requiredFt = 0;
    double tailwindFactor = 0.0; // landing only: 0 = no figures with a tailwind
};

// Distance needed on a sloping runway for the distance needed on a level one.
struct RunwaySlopeRow {
    QString phase;
    QString flaps;
    bool antiIce = false;
    QString runway = kDryRunway;
    double slopePercent = 0.0; // negative = downhill
    int levelFt = 0;
    int correctedFt = 0;
};

struct ReturnSpeedRow {
    bool antiIce = false;
    int weightLbs = 0;
    int vappKias = 0;
    int vrefKias = 0;
};

struct ClimbRow {
    bool antiIce = false;
    int altitudeFt = 0;
    int weightLbs = 0; // at takeoff
    int minutes = 0;
    int nm = 0;
    int fuelLbs = 0;
    int fpm = 0;
    int kias = 0;      // 0 = not in the file
};

struct CruiseRow {
    QString mode;
    int altitudeFt = 0;
    int weightLbs = 0;
    int ktas = 0;
    int kias = 0;
    double mach = 0.0;
    int fuelFlowLph = 0;
    double n1 = 0.0;
    double nmPer100LbHw50 = 0.0; // with 50 kt headwind, no wind, 50 kt tailwind
    double nmPer100Lb = 0.0;
    double nmPer100LbTw50 = 0.0;
};

struct DescentRow {
    QString mode;
    bool antiIce = false;
    int altitudeFt = 0;
    int weightLbs = 0;
    double minutes = 0.0;
    int nm = 0;
    int fuelLbs = 0;
    int kias = 0;
};

struct HoldingRow {
    bool antiIce = false;
    int altitudeFt = 0;
    int weightLbs = 0;
    int kias = 0;
    int fuelFlowLph = 0;
};

struct AltitudeForDistanceRow {
    int belowNm = 0; // 0 = any distance
    int altitudeFt = 0;
};

QString signedPercent(int percent); // "+12 %"

struct PerformanceTables {
    QString name;
    QStringList icaoTypes;
    QStringList modelContains; // for aircraft entered without an ICAO type
    QString revision;
    QString author;
    QString source;
    QString license;
    QString fileName;
    QString checksum; // of the file, 8 characters
    int burnCorrectionPct = 0; // not of the file: withBurnCorrection() has changed its fuel figures

    // "Example Light Jet, revision 2 [1A2B3C4D]", with ", burn +12 %" when it is corrected; the same only for the same figures
    QString identity() const;

    WeightBalanceSpec weights;
    int maxPayloadLbs = 0;     // certified structural payload, 0 = not in the file
    int typicalTakeoffLbs = 0; // when the weight of the mission is not known

    // The "aircraft" section: what a tail of this type gets unless it says otherwise. 0 / empty = not in the file.
    QString category;
    int maxPassengers = 0;
    int maxRangeNm = 0;
    int minRunwayFt = 0;
    int cruiseKtas = 0;
    QString fuelType = "jet";  // "jet" (Jet A-1, 6.7 lb/gal) or "avgas" (6.0 lb/gal)

    bool avgas() const { return fuelType == QLatin1String("avgas"); }

    int usableFuelLbs = 0;
    int taxiFuelLbs = 0;
    double contingencyPercent = 5.0;
    int typicalLoadLbs = 0;    // fuel for a first guess of the takeoff weight
    double alternateKtas = 0.0;
    double alternateFuelFlowLph = 0.0;

    // Limits of the type, 0 = not in the file
    int maxTailwindKts = 0;
    int maxCrosswindKts = 0;
    int maxAltitudeFt = 0;
    int maxAirportAltitudeFt = 0;

    int enrouteClimbKias = 0;  // 0 = not in the file
    QString climbSchedule;
    double antiIceFuelFactor = 1.0; // cruise fuel flow with anti-ice on

    // For flaps and modes, the first one in the table is the standard one used for a mission.
    QList<TakeoffRow> takeoff;
    QList<ReturnSpeedRow> returnSpeeds;
    QList<ClimbRow> climb;
    QList<CruiseRow> cruise;
    QList<DescentRow> descent;
    QList<HoldingRow> holding;
    QList<AltitudeForDistanceRow> altitudeForDistance;
    // Looked up in RunwayPerformance.h
    QList<LandingRow> landing;
    QList<TakeoffLimitRow> takeoffLimits;
    QList<LandingLimitRow> landingLimits;
    QList<ClimbGradientRow> climbGradients;
    QList<RunwayConditionRow> runwayConditions;
    QList<RunwaySlopeRow> runwaySlopes;

    // By ICAO type. An aircraft with another type never matches, whatever its model name says.
    bool matches(const Aircraft& ac) const;

    bool hasTakeoff() const { return !takeoff.isEmpty(); }
    bool hasProfile() const { return !climb.isEmpty() && !cruise.isEmpty() && !descent.isEmpty(); }
    QStringList flapSettings() const;
    QStringList landingFlapSettings() const;
    QStringList runwaySurfaces(const QString& phase) const; // dry, wet and the conditions of the file
    QStringList cruiseModes() const;
    QStringList descentModes() const;
    QList<int> cruiseAltitudes() const;
    int defaultCruiseAltitude(int distanceNm) const;
    int minWeightLbs() const; // lightest and heaviest row of any table
    int maxWeightLbs() const;
};

// An identity(), or "none", in the language of the program. The mission keeps the English one, to compare it.
QString shownAircraftFile(const QString& identity);

// The tables for an aircraft, or null.
const PerformanceTables* findPerformanceTables(const QList<PerformanceTables>& all, const Aircraft* ac);

// The runway a takeoff or landing is worked out for.
struct RunwayState {
    int headwindKts = 0;       // negative = tailwind
    double slopePercent = 0.0; // negative = downhill
    QString surface = kDryRunway;
};

struct TakeoffResult {
    bool valid = false;
    bool exceedsLimit = false;   // no figure: outside the chart, or the chart gives none
    bool outOfChart = false;     // altitude, temperature or weight above what the chart covers
    QString limitReason;
    QString tablesName;
    QString flaps;
    bool antiIce = false;
    int inputPressureAltFt = 0;  // as asked for
    int inputOatC = 15;
    int inputWeightLbs = 0;
    int v1Kias = 0;
    int vrKias = 0;
    int v2Kias = 0;
    int enrouteClimbKias = 0;    // 0 = not in the file, as the two below
    int returnVappKias = 0;
    int returnVrefKias = 0;
    int fieldLengthFt = 0;
    int runwayAvailableFt = 0;
    int runwayMarginFt = 0;
    RunwayState runway;          // as asked for
    QStringList notCounted;      // what the file has no figures for: "tailwind", "uphill slope", "wet runway"
};

// Takeoff speeds and field length. The next higher altitude and temperature of the chart are used, and the weight
// is interpolated. Below the chart its edge is used, which is on the safe side. Above it nothing is extrapolated:
// the result is flagged outOfChart. An empty flap setting means the standard one. Wind, slope and surface are counted
// when the file has figures for them; otherwise they are named in notCounted.
TakeoffResult computeTakeoff(const PerformanceTables& tables, int takeoffWeightLbs, int pressureAltFt, int oatC,
                             const QString& flaps = {}, bool antiIce = false, int availableRunwayFt = 0,
                             const RunwayState& runway = {});

inline constexpr int kHoldingReserveMinutes = 45;
inline constexpr int kHoldingReserveAltitudeFt = 5000;

struct FlightProfile {
    bool valid = false;
    QString tablesName;
    QString climbSchedule;
    QString descentMode;
    bool antiIce = false;
    int cruiseAltitudeFt = 0;
    int takeoffWeightLbs = 0;

    int climbMin = 0;
    int climbNm = 0;
    int climbFuelLbs = 0;
    int climbTopFpm = 0;

    int cruiseNm = 0;
    int cruiseMin = 0;
    int cruiseFuelLbs = 0;
    double cruiseN1 = 0.0;
    int cruiseFuelFlowLph = 0;
    int cruiseKias = 0;
    double cruiseMach = 0.0;
    int cruiseKtas = 0;

    double descentMin = 0.0;
    int descentNm = 0;
    int descentFuelLbs = 0;
    int descentStartKias = 0;

    int holdingLph = 0; // cruise fuel flow when the file has no holding table
    int holdingReserveLbs = 0;

    int totalFlightMin = 0;
    int tripFuelLbs = 0;
};

// Climb, cruise, descent and holding reserve from the nearest rows. Invalid when the file has no figures for the
// chosen modes. Empty modes mean the standard ones. The headwind is the average over the flight (negative = tailwind).
FlightProfile computeFlightProfile(const PerformanceTables& tables, int distanceNm, int cruiseAltitudeFt,
                                   int takeoffWeightLbs, const QString& cruiseMode = {},
                                   const QString& descentMode = {}, bool antiIce = false, int headwindKts = 0);

} // namespace apron
