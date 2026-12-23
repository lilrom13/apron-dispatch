#include "FuelPlanner.h"
#include "Units.h"

#include <QStringList>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

double burnFactor(const Aircraft& ac) { return 1.0 + ac.burnCorrectionPct / 100.0; }

int roundLbs(double v) { return static_cast<int>(std::lround(v)); }

// Strategy 1: the flight profile from the tables of the aircraft file. Returns the burn rate for the alternate.
double fillFromTables(FuelPlan& fp, const PerformanceTables& tables, const FlightProfile& p) {
    fp.sourceLabel = "Perf. Tables";
    fp.taxiFuelLbs = tables.taxiFuelLbs;
    fp.contingencyPercent = tables.contingencyPercent;
    fp.usableFuelLbs = tables.usableFuelLbs;
    fp.tripFuelLbs = p.tripFuelLbs;
    fp.reserveFuelLbs = p.holdingReserveLbs;
    return tables.alternateFuelFlowLph;
}

// Strategy 2: no climb, cruise and descent tables for this flight: typical burn for the aircraft category, so a
// plan is always available. What the aircraft file does give (usable, taxi, contingency) is still used.
double fillFromCategory(FuelPlan& fp, const Aircraft& ac, const PerformanceTables* tables, int estimatedMinutes) {
    CategoryFuel c = categoryFuel(ac.category);
    c.burnLph *= burnFactor(ac);
    fp.isCategoryEstimate = true;
    fp.sourceLabel = "Category Est.";
    fp.taxiFuelLbs = tables ? tables->taxiFuelLbs : c.taxiLbs;
    fp.tripFuelLbs = roundLbs(estimatedMinutes / 60.0 * c.burnLph);
    fp.contingencyPercent = tables ? tables->contingencyPercent : 5.0;
    fp.reserveFuelLbs = roundLbs(c.burnLph * 0.75); // 45-min reserve
    fp.usableFuelLbs = tables ? tables->usableFuelLbs : c.usableLbs;
    return c.burnLph;
}

} // namespace

CategoryFuel categoryFuel(const QString& category) {
    if (category == "Very Light Jet") return {620.0, 60, 2600};
    if (category == "Light Jet") return {950.0, 80, 5200};
    if (category == "Midsize Jet") return {1400.0, 120, 9500};
    if (category == "Super-Midsize Jet") return {1750.0, 150, 14500};
    if (category == "Heavy Jet") return {2400.0, 200, 26000};
    if (category == "Ultra-Long-Range") return {3100.0, 250, 44000};
    if (category == "Turboprop") return {420.0, 40, 2700};
    return {1100.0, 100, 7000};
}

double typicalCruiseFuelFlowLph(const Aircraft& ac, const PerformanceTables* tables) {
    if (tables && !tables->cruise.isEmpty()) {
        const QString mode = tables->cruise.first().mode;
        int altitude = -1;
        double flow = 0.0;
        for (const CruiseRow& r : tables->cruise) {
            if (r.mode != mode || r.fuelFlowLph <= 0) continue;
            if (r.altitudeFt > altitude) {
                altitude = r.altitudeFt;
                flow = r.fuelFlowLph;
            }
        }
        if (flow > 0.0) return flow;
    }
    return categoryFuel(ac.category).burnLph * burnFactor(ac);
}

AlternateLeg planAlternateLeg(const Aircraft& ac, const PerformanceTables* tables, int alternateDistanceNm,
                              double fallbackBurnLph, bool antiIce) {
    AlternateLeg leg;
    if (alternateDistanceNm <= 0) return leg;
    double speed = 0.0;
    double flow = 0.0;
    if (tables) {
        speed = tables->alternateKtas;
        flow = tables->alternateFuelFlowLph;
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

double fuelLbsPerGallon(const PerformanceTables* tables) { return tables && tables->avgas() ? 6.0 : 6.7; }

FuelPlan planFuel(
    const Aircraft& ac,
    const PerformanceTables* tables,
    int estimatedMinutes,
    int alternateDistanceNm,
    const std::optional<FlightProfile>& profile,
    const RoutingAllowance& routing,
    int extraFuelLbs
) {
    FuelPlan fp;
    fp.available = true;

    double altBurn = 0.0;
    const bool fromTables = tables && profile.has_value() && profile->valid;
    if (fromTables) altBurn = fillFromTables(fp, *tables, *profile);
    else altBurn = fillFromCategory(fp, ac, tables, estimatedMinutes);
    if (ac.burnCorrectionPct != 0) fp.sourceLabel += " " + signedPercent(ac.burnCorrectionPct);
    fp.routing = routing;
    if (fromTables) fp.tripFuelLbs += routing.fuelLbs;
    else fp.routing.fuelLbs = roundLbs(routing.minutes / 60.0 * altBurn); // in the estimated minutes already
    fp.extraFuelLbs = std::max(0, extraFuelLbs);

    fp.alternateFuelLbs = planAlternateLeg(ac, tables, alternateDistanceNm, altBurn, fromTables && profile->antiIce).fuelLbs;
    fp.usableFuelKg = lbsToKg(fp.usableFuelLbs);
    fp.contingencyFuelLbs = roundLbs(fp.tripFuelLbs * (fp.contingencyPercent / 100.0));
    fp.totalRequiredLbs = fp.taxiFuelLbs + fp.tripFuelLbs + fp.contingencyFuelLbs +
                          fp.alternateFuelLbs + fp.reserveFuelLbs + fp.extraFuelLbs;
    fp.totalRequiredKg = lbsToKg(fp.totalRequiredLbs);
    fp.totalRequiredGal = roundLbs(fp.totalRequiredLbs / fuelLbsPerGallon(tables));
    fp.marginLbs = fp.usableFuelLbs - fp.totalRequiredLbs;
    return fp;
}

QString describeUplift(const FuelPlan& p) {
    if (!p.available || p.inTanks.lbs <= 0 || p.totalRequiredLbs <= 0) return {};
    const QString left = QString("%1 are left from %2").arg(weightText(p.inTanks.lbs).toUpper()).arg(p.inTanks.from);
    const int more = p.totalRequiredLbs - p.inTanks.lbs;
    if (more <= 0) return QString("NONE, %1").arg(left) + (more < 0 ? QString(", %1 more than needed").arg(shownWeight(-more)) : QString());
    return QString("%1 (~%2) more, %3").arg(weightText(more).toUpper()).arg(volumeText(static_cast<double>(more) * p.totalRequiredGal / p.totalRequiredLbs).toUpper()).arg(left);
}

RoutingAllowance routingAllowance(const FlightProfile& p, int distanceNm, bool fromRoute, int headwindKts) {
    RoutingAllowance r;
    if (!p.valid || distanceNm <= 0) return r;
    if (!fromRoute) r.extraNm = static_cast<int>(std::lround(distanceNm * kDirectExtraPercent / 100.0));
    const double extraHours = r.extraNm / static_cast<double>(std::max(60, p.cruiseKtas - headwindKts));
    r.procedures = true;
    r.minutes = kProcedureMinutes + static_cast<int>(std::lround(extraHours * 60.0));
    r.fuelLbs = roundLbs(extraHours * p.cruiseFuelFlowLph + kProcedureMinutes / 60.0 * std::max(p.holdingLph, p.cruiseFuelFlowLph));
    return r;
}

QString describeRouting(const RoutingAllowance& r) {
    if (r.minutes <= 0) return {};
    QStringList parts;
    if (r.extraNm > 0) parts << QString("%1 NM MORE THAN THE STRAIGHT LINE").arg(r.extraNm);
    if (r.procedures) parts << "DEPARTURE AND APPROACH";
    if (r.enteredMinutes > 0) parts << QString("%1 MIN FOR THE ENTERED TIME").arg(r.enteredMinutes);
    return QString("%1: %2 MIN, %3").arg(parts.join(", ")).arg(r.minutes).arg(weightText(r.fuelLbs).toUpper());
}

} // namespace apron
