#pragma once

#include "Models.h"
#include "PerformanceTables.h"

#include <QString>
#include <optional>

namespace apron {

// What is flown besides the planned distance. Neither the straight line nor a Little Navmap plan has the way of the
// departure, the arrival and the approach: the plan only names the procedures.
inline constexpr double kDirectExtraPercent = 10.0; // without a route: no flight goes in a straight line
inline constexpr int kProcedureMinutes = 10;        // for the departure, the arrival and the approach
struct RoutingAllowance {
    int extraNm = 0; // 0 with a route
    int minutes = 0; // with the time for extraNm
    bool procedures = false; // kProcedureMinutes are in it
    int fuelLbs = 0; // counted in the trip fuel
    int enteredMinutes = 0; // of minutes: what the entered flight time is longer than the tables
};

// Jet A-1 6.7, avgas 6.0; tables may be null
double fuelLbsPerGallon(const PerformanceTables* tables);

// What the flight before left in the tanks
struct FuelInTanks {
    int lbs = 0;       // 0 = not known
    QString from;      // code of that mission
};

struct FuelPlan {
    bool available = false;
    bool isCategoryEstimate = false; // true without the climb, cruise and descent tables of an aircraft file
    QString sourceLabel;             // "Perf. Tables" or "Category Est."
    int taxiFuelLbs = 0;
    int tripFuelLbs = 0;             // with the routing allowance
    RoutingAllowance routing;
    int contingencyFuelLbs = 0;
    double contingencyPercent = 0.0;
    int alternateFuelLbs = 0;
    int reserveFuelLbs = 0;
    int extraFuelLbs = 0;            // as entered in the mission
    int totalRequiredLbs = 0;
    int totalRequiredKg = 0;
    int totalRequiredGal = 0;        // Jet A-1 6.7 lb/gal, avgas 6.0 (fuelType of the aircraft file)
    int usableFuelLbs = 0;
    int usableFuelKg = 0;
    int marginLbs = 0;
    int estimatedBowLbs = 0;         // from the aircraft's weight & balance data (0 if unknown)
    int estimatedTowLbs = 0;         // BOW + PAX/Bag/Cargo + Required Fuel (minus taxi)
    int mtowLbs = 0;                 // 0 if unknown
    FuelInTanks inTanks;
};
// "953 LB (~142 GAL) more, 847 LB are left from VA-2612-004"; empty when that is not known
QString describeUplift(const FuelPlan& plan);

// Typical figures for an aircraft category: only when the aircraft file has none.
struct CategoryFuel {
    double burnLph;
    int taxiLbs;
    int usableLbs;
};
CategoryFuel categoryFuel(const QString& category);

// Cruise fuel flow: of the standard cruise mode at its highest level in the aircraft file, else of the category.
// `tables` have the burn correction of the aircraft already.
double typicalCruiseFuelFlowLph(const Aircraft& ac, const PerformanceTables* tables);

struct AlternateLeg {
    int minutes = 0;
    int fuelLbs = 0;
};

// Diversion ARR -> ALT including a 9 min missed-approach allowance. Anti-ice counts with the factor of the tables.
AlternateLeg planAlternateLeg(const Aircraft& ac, const PerformanceTables* tables, int alternateDistanceNm,
                              double fallbackBurnLph, bool antiIce = false);

// Fuel plan from the flight profile of the aircraft file's tables, else a burn estimate for the category (with
// usable, taxi and contingency of the aircraft file when there is one).
FuelPlan planFuel(
    const Aircraft& ac,
    const PerformanceTables* tables,
    int estimatedMinutes,
    int alternateDistanceNm,
    const std::optional<FlightProfile>& profile,
    const RoutingAllowance& routing = {},
    int extraFuelLbs = 0
);

RoutingAllowance routingAllowance(const FlightProfile& profile, int distanceNm, bool fromRoute, int headwindKts);
// "37 NM MORE THAN THE STRAIGHT LINE, DEPARTURE AND APPROACH: 15 MIN, 190 LB"; empty when nothing was added.
QString describeRouting(const RoutingAllowance& routing);

} // namespace apron
