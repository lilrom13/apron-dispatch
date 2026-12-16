#pragma once

#include "PerformanceTables.h"
#include "RunwayPlanning.h"

#include <QList>
#include <QString>
#include <functional>
#include <optional>

namespace apron {

// Takeoff and landing on a given runway: wind, slope, wet or covered surface, and the weights they allow.
// Like PerformanceTables this is the method only, the figures come from the aircraft file.

// The takeoff chart for one condition, read for any weight.
class TakeoffChart {
public:
    struct Figures {
        QString problem;         // why there are no figures; empty when there are
        bool outOfChart = false; // a condition above what the chart covers
        int v1Kias = 0;
        int vrKias = 0;
        int v2Kias = 0;
        int fieldLengthFt = 0;
    };

    TakeoffChart(const PerformanceTables& tables, int pressureAltFt, int oatC, const QString& flaps, bool antiIce,
                 const RunwayState& runway);

    bool hasFigures() const { return !m_rows.isEmpty(); } // the file has a chart for this setting
    const QStringList& notCounted() const { return m_notCounted; }
    Figures at(int weightLbs) const;
    int minWeightLbs() const;
    int maxWeightLbs() const;

private:
    const PerformanceTables& m_tables;
    QString m_flaps;
    bool m_antiIce = false;
    RunwayState m_runway;
    QString m_chartRunway = kDryRunway; // the runway the rows are for
    bool m_useCondition = false;        // the surface is counted with a condition table
    QList<const TakeoffRow*> m_rows;    // of one altitude and temperature, by weight
    QStringList m_beyond;
    QStringList m_notCounted;
};

struct LandingResult {
    bool valid = false;
    bool outOfChart = false;
    QString limitReason;        // why there is no figure
    QString tablesName;
    QString flaps;
    int inputWeightLbs = 0;
    int inputPressureAltFt = 0;
    int inputOatC = 15;
    RunwayState runway;
    QStringList notCounted;     // as in TakeoffResult
    int vappKias = 0;
    int vrefKias = 0;
    int dryDistanceFt = 0;      // with wind and slope
    int distanceFt = 0;         // on this surface
    int planningDistanceFt = 0; // the runway length to plan with, see computeLanding
    int runwayAvailableFt = 0;
    std::optional<int> weightLimitLbs; // for the missed approach and the brakes, see landingWeightLimitLbs

    bool hasFigures() const { return valid && limitReason.isEmpty(); }
    bool tooLong() const { return hasFigures() && runwayAvailableFt > 0 && distanceFt > runwayAvailableFt; }
    bool overPlanning() const { return hasFigures() && runwayAvailableFt > 0 && planningDistanceFt > runwayAvailableFt; }
};

// Planning rule for jets: stop within 60 % of the landing distance available, which is the distance x 1.67.
inline constexpr double kLandingPlanningFactor = 1.67;
inline constexpr double kWetPlanningFactor = 1.15;

// Approach speeds and landing distance from 50 ft. The planning distance is the dry distance times the planning
// factor; on a wet runway 15 % more and at least the wet distance; on a covered one at least 115 % of its distance.
LandingResult computeLanding(const PerformanceTables& tables, int weightLbs, int pressureAltFt, int oatC,
                             const QString& flaps = {}, const RunwayState& runway = {}, int availableFt = 0,
                             double planningFactor = kLandingPlanningFactor);

// The weights below: empty when the file has no such table, 0 when the table allows no weight at all.
std::optional<int> takeoffClimbLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC,
                                        const QString& flaps = {}, bool antiIce = false);
std::optional<int> takeoffRunwayLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, int availableFt,
                                         const QString& flaps = {}, bool antiIce = false, const RunwayState& runway = {});
std::optional<int> landingWeightLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC,
                                         const QString& flaps = {}, const RunwayState& runway = {});

// Highest landing weight whose planning distance fits the runway.
std::optional<int> landingRunwayLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, int availableFt,
                                         const QString& flaps = {}, const RunwayState& runway = {},
                                         double planningFactor = kLandingPlanningFactor);

struct WeightLimit {
    QString reason; // "STRUCTURE", "CLIMB", "RUNWAY", "LANDING WEIGHT"
    int lbs = 0;
};
// All limits of the takeoff weight that are known, the lowest first. tripFuelLbs is burned before the landing;
// landingLimitLbs is the limit at the destination (0 = only the structural one).
QList<WeightLimit> takeoffWeightLimits(const PerformanceTables& tables, const WeightBalanceSpec& weights, int pressureAltFt,
                                       int oatC, int availableFt, int tripFuelLbs, int landingLimitLbs = 0,
                                       const QString& flaps = {}, bool antiIce = false, const RunwayState& runway = {});

// Climb gradient in percent with one engine and no wind; empty when the file has no figure.
std::optional<double> climbGradientPercent(const PerformanceTables& tables, const QString& segment, int pressureAltFt,
                                           int oatC, int weightLbs, bool antiIce = false, const QString& flaps = {});
int gradientFtPerNm(double percent);
int isaTemperatureC(int altitudeFt);
// The highest altitude that can be held with one engine, 0 when not known.
int oneEngineCeilingFt(const PerformanceTables& tables, int weightLbs, int isaDeviationC = 0, bool antiIce = false);

// The headwind to count: gusts count when they are a tailwind, not when they are a headwind.
int countedHeadwind(const std::optional<WindComponents>& steady, const std::optional<WindComponents>& gust);
RunwayState runwayStateFor(const Airport& airport, const RunwayEnd& end, const StationWeather* weather, const QString& surface);

// ---- Cruise level, range and points on the way --------------------------------------------------

struct CruiseLevelOption {
    int altitudeFt = 0;
    int headwindKts = 0;
    FlightProfile profile;
    bool leastFuel = false;
    bool leastTime = false;
    int rangeNm = 0; // with the trip fuel given
};
QList<CruiseLevelOption> compareCruiseLevels(const PerformanceTables& tables, int distanceNm, int takeoffWeightLbs,
                                             int tripFuelAvailableLbs, const QString& cruiseMode = {},
                                             const QString& descentMode = {}, bool antiIce = false,
                                             const std::function<int(int altitudeFt)>& headwindAt = {});

// Farthest distance whose climb, cruise and descent use no more than this fuel.
int rangeNm(const PerformanceTables& tables, int tripFuelLbs, int cruiseAltitudeFt, int takeoffWeightLbs,
            const QString& cruiseMode = {}, const QString& descentMode = {}, bool antiIce = false, int headwindKts = 0);

struct DecisionPoints {
    int equalTimeNm = 0;   // from the departure: from here going on takes as long as going back
    int equalTimeMin = 0;
    int safeReturnNm = 0;  // farthest point from which the fuel brings the aircraft back, the reserve untouched
    int safeReturnMin = 0;
};
DecisionPoints decisionPoints(const FlightProfile& profile, int distanceNm, int fuelWithoutReserveLbs, int headwindKts = 0);

} // namespace apron
