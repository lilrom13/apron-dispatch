#pragma once

#include "Models.h"
#include "PerformanceTables.h"

#include <QString>
#include <optional>

namespace apron {

struct FuelPlan {
    bool available = false;
    bool isCategoryEstimate = false; // true without the climb, cruise and descent tables of an aircraft file
    QString sourceLabel;             // "Perf. Tables" or "Category Est."
    int taxiFuelLbs = 0;
    int tripFuelLbs = 0;
    int contingencyFuelLbs = 0;
    double contingencyPercent = 0.0;
    int alternateFuelLbs = 0;
    int reserveFuelLbs = 0;
    int extraFuelLbs = 0;
    int totalRequiredLbs = 0;
    int totalRequiredKg = 0;
    int totalRequiredGal = 0;        // Jet A-1 6.7 lb/gal, avgas 6.0 (fuelType of the aircraft file)
    int usableFuelLbs = 0;
    int usableFuelKg = 0;
    int marginLbs = 0;
    int estimatedBowLbs = 0;         // from the aircraft's weight & balance data (0 if unknown)
    int estimatedTowLbs = 0;         // BOW + PAX/Bag/Cargo + Required Fuel (minus taxi)
    int mtowLbs = 0;                 // 0 if unknown
};

// Typical figures for an aircraft category: only when the aircraft file has none.
struct CategoryFuel {
    double burnLph;
    int taxiLbs;
    int usableLbs;
};
CategoryFuel categoryFuel(const QString& category);

// Cruise fuel flow: of the standard cruise mode at its highest level in the aircraft file, else of the category.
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
    const std::optional<FlightProfile>& profile
);

} // namespace apron
