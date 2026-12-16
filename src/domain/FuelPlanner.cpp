#include "FuelPlanner.h"

#include <algorithm>
#include <cmath>

namespace apron {

namespace {

int roundLbs(double v) { return static_cast<int>(std::lround(v)); }

struct CategoryBurn {
    double burnLph;
    int taxiLbs;
    int usableLbs;
};

CategoryBurn categoryBurn(const QString& category) {
    if (category == "Very Light Jet") return {620.0, 60, 2600};
    if (category == "Light Jet") return {950.0, 80, 5200};
    if (category == "Midsize Jet") return {1400.0, 120, 9500};
    if (category == "Super-Midsize Jet") return {1750.0, 150, 14500};
    if (category == "Heavy Jet") return {2400.0, 200, 26000};
    if (category == "Ultra-Long-Range") return {3100.0, 250, 44000};
    if (category == "Turboprop") return {420.0, 40, 2700};
    return {1100.0, 100, 7000};
}

// Strategy 1: performance tables. Returns the burn rate used for the alternate fallback.
double fillFromTables(FuelPlan& fp, const Aircraft& ac, const PerformanceTables& tables, const FlightProfile& p) {
    const auto& perf = ac.perf;
    fp.sourceLabel = "Perf. Tables";
    fp.taxiFuelLbs = perf.hasFuelProfile ? roundLbs(perf.taxiFuelLbs) : tables.taxiFuelLbs;
    fp.extraFuelLbs = perf.hasFuelProfile ? roundLbs(perf.extraFuelLbs) : 0;
    fp.contingencyPercent = perf.hasFuelProfile ? perf.contingencyPercent : tables.contingencyPercent;
    fp.usableFuelLbs = perf.usableFuelLbs > 0.0 ? roundLbs(perf.usableFuelLbs) : tables.usableFuelLbs;
    fp.tripFuelLbs = p.tripFuelLbs;
    fp.reserveFuelLbs = perf.reserveFuelLbs > 0.0 ? roundLbs(perf.reserveFuelLbs) : p.holdingReserveLbs;
    return tables.alternateFuelFlowLph;
}

// Strategy 2: Little Navmap .lnmperf fuel flows split into climb / cruise / descent.
double fillFromLnmProfile(FuelPlan& fp, const Aircraft& ac, int estimatedMinutes) {
    const auto& perf = ac.perf;
    fp.sourceLabel = "LNM Profile";
    fp.taxiFuelLbs = roundLbs(perf.taxiFuelLbs);
    fp.extraFuelLbs = roundLbs(perf.extraFuelLbs);
    fp.contingencyPercent = perf.contingencyPercent;
    fp.usableFuelLbs = roundLbs(perf.usableFuelLbs);

    const double tripHrs = estimatedMinutes / 60.0;
    const double climbHrs = std::min(0.25, tripHrs * 0.35);
    const double descentHrs = std::min(0.30, tripHrs * 0.35);
    const double cruiseHrs = std::max(0.0, tripHrs - climbHrs - descentHrs);
    const double climbFlow = perf.climbFuelFlowLph > 0.0 ? perf.climbFuelFlowLph : perf.cruiseFuelFlowLph;
    const double descentFlow = perf.descentFuelFlowLph > 0.0 ? perf.descentFuelFlowLph : perf.cruiseFuelFlowLph;
    fp.tripFuelLbs = roundLbs(climbHrs * climbFlow + cruiseHrs * perf.cruiseFuelFlowLph + descentHrs * descentFlow);
    fp.reserveFuelLbs = roundLbs(perf.reserveFuelLbs);
    return perf.cruiseFuelFlowLph;
}

// Strategy 3: typical burn for the aircraft category so a plan is always available.
double fillFromCategory(FuelPlan& fp, const Aircraft& ac, int estimatedMinutes) {
    const CategoryBurn c = categoryBurn(ac.category);
    fp.isCategoryEstimate = true;
    fp.sourceLabel = "Category Est.";
    fp.taxiFuelLbs = c.taxiLbs;
    fp.tripFuelLbs = roundLbs(estimatedMinutes / 60.0 * c.burnLph);
    fp.contingencyPercent = 5.0;
    fp.reserveFuelLbs = roundLbs(c.burnLph * 0.75); // 45-min reserve
    fp.usableFuelLbs = c.usableLbs;
    return c.burnLph;
}

} // namespace

AlternateLeg planAlternateLeg(const Aircraft& ac, const PerformanceTables* tables, int alternateDistanceNm,
                              double fallbackBurnLph, bool antiIce) {
    AlternateLeg leg;
    if (alternateDistanceNm <= 0) return leg;
    double speed = 0.0;
    double flow = 0.0;
    if (ac.perf.hasFuelProfile && ac.perf.alternateSpeedKts > 0.0 && ac.perf.alternateFuelFlowLph > 0.0) {
        speed = ac.perf.alternateSpeedKts;
        flow = ac.perf.alternateFuelFlowLph;
    } else if (tables) {
        speed = tables->alternateKtas;
        flow = tables->alternateFuelFlowLph;
    } else if (ac.perf.hasFuelProfile && ac.perf.cruiseFuelFlowLph > 0.0) {
        speed = std::max(140.0, ac.cruiseSpeedKts * 0.85);
        flow = ac.perf.cruiseFuelFlowLph * 0.85;
    } else {
        speed = std::max(140.0, ac.cruiseSpeedKts * 0.85);
        flow = fallbackBurnLph * 0.85;
    }
    if (antiIce && tables) flow *= tables->antiIceFuelFactor;
    const double hrs = alternateDistanceNm / std::max(120.0, speed) + 0.15;
    leg.minutes = static_cast<int>(std::lround(hrs * 60.0));
    leg.fuelLbs = roundLbs(hrs * flow);
    return leg;
}

FuelPlan planFuel(
    const Aircraft& ac,
    const PerformanceTables* tables,
    int estimatedMinutes,
    int alternateDistanceNm,
    const std::optional<FlightProfile>& profile
) {
    FuelPlan fp;
    fp.available = true;

    double altBurn = 0.0;
    const bool fromTables = tables && profile.has_value() && profile->valid;
    if (fromTables) {
        altBurn = fillFromTables(fp, ac, *tables, *profile);
    } else if (ac.perf.hasFuelProfile && ac.perf.cruiseFuelFlowLph > 0.0) {
        altBurn = fillFromLnmProfile(fp, ac, estimatedMinutes);
    } else {
        altBurn = fillFromCategory(fp, ac, estimatedMinutes);
    }

    const double lbsPerGal = (ac.perf.hasFuelProfile && !ac.perf.jetFuel) ? 6.0 : 6.7;
    fp.alternateFuelLbs = planAlternateLeg(ac, tables, alternateDistanceNm, altBurn, fromTables && profile->antiIce).fuelLbs;
    fp.usableFuelKg = static_cast<int>(std::lround(fp.usableFuelLbs / 2.20462));
    fp.contingencyFuelLbs = roundLbs(fp.tripFuelLbs * (fp.contingencyPercent / 100.0));
    fp.totalRequiredLbs = fp.taxiFuelLbs + fp.tripFuelLbs + fp.contingencyFuelLbs +
                          fp.alternateFuelLbs + fp.reserveFuelLbs + fp.extraFuelLbs;
    fp.totalRequiredKg = static_cast<int>(std::lround(fp.totalRequiredLbs / 2.20462));
    fp.totalRequiredGal = roundLbs(fp.totalRequiredLbs / lbsPerGal);
    fp.marginLbs = fp.usableFuelLbs - fp.totalRequiredLbs;
    return fp;
}

} // namespace apron
