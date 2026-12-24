#include "PerformanceTables.h"
#include "RunwayPerformance.h"
#include "Language.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace apron {

namespace {

int roundInt(double v) { return static_cast<int>(std::lround(v)); }

int lerpInt(int a, int b, double t) { return roundInt(a + (b - a) * t); }

// The row with the lowest score among those that pass, the first one when several are equal.
template <typename Row, typename Pass, typename Score>
const Row* nearestRow(const QList<Row>& rows, Pass pass, Score score) {
    const Row* best = nullptr;
    int bestScore = std::numeric_limits<int>::max();
    for (const Row& r : rows) {
        if (!pass(r)) continue;
        const int s = score(r);
        if (s < bestScore) {
            bestScore = s;
            best = &r;
        }
    }
    return best;
}

// Altitude decides first, then weight.
template <typename Row>
auto byAltitudeAndWeight(int altitudeFt, int weightLbs) {
    return [=](const Row& r) {
        return std::abs(r.altitudeFt - altitudeFt) * 10 + std::abs(r.weightLbs - weightLbs);
    };
}

template <typename Row>
QStringList distinct(const QList<Row>& rows, QString Row::*field) {
    QStringList out;
    for (const Row& r : rows) {
        if (!out.contains(r.*field)) out << r.*field;
    }
    return out;
}

void fillReturnSpeeds(TakeoffResult& res, const PerformanceTables& tables) {
    const ReturnSpeedRow* lo = nullptr; // nearest row at or below the weight, then at or above it
    const ReturnSpeedRow* hi = nullptr;
    for (const ReturnSpeedRow& r : tables.returnSpeeds) {
        if (r.antiIce != res.antiIce) continue;
        if (r.weightLbs <= res.inputWeightLbs && (!lo || r.weightLbs > lo->weightLbs)) lo = &r;
        if (r.weightLbs >= res.inputWeightLbs && (!hi || r.weightLbs < hi->weightLbs)) hi = &r;
    }
    if (!lo) lo = hi;
    if (!hi) hi = lo;
    if (!lo) return;
    const double t = static_cast<double>(res.inputWeightLbs - lo->weightLbs) / std::max(1, hi->weightLbs - lo->weightLbs);
    res.returnVappKias = lo == hi ? lo->vappKias : lerpInt(lo->vappKias, hi->vappKias, t);
    res.returnVrefKias = lo == hi ? lo->vrefKias : lerpInt(lo->vrefKias, hi->vrefKias, t);
}

} // namespace

// ---- The tables -----------------------------------------------------------------------------

bool PerformanceTables::matches(const Aircraft& ac) const {
    const QString type = ac.icaoType.trimmed();
    if (!type.isEmpty()) return icaoTypes.contains(type, Qt::CaseInsensitive);
    return std::any_of(modelContains.begin(), modelContains.end(),
                       [&](const QString& part) { return ac.model.contains(part, Qt::CaseInsensitive); });
}

QStringList PerformanceTables::flapSettings() const { return distinct(takeoff, &TakeoffRow::flaps); }
QStringList PerformanceTables::landingFlapSettings() const { return distinct(landing, &LandingRow::flaps); }
QStringList PerformanceTables::cruiseModes() const { return distinct(cruise, &CruiseRow::mode); }
QStringList PerformanceTables::descentModes() const { return distinct(descent, &DescentRow::mode); }

QStringList PerformanceTables::runwaySurfaces(const QString& phase) const {
    QStringList out{kDryRunway, kWetRunway};
    for (const RunwayConditionRow& r : runwayConditions) {
        if (r.phase == phase && !out.contains(r.condition, Qt::CaseInsensitive)) out << r.condition;
    }
    return out;
}

QList<int> PerformanceTables::cruiseAltitudes() const {
    QList<int> out;
    for (const CruiseRow& r : cruise) {
        if (!out.contains(r.altitudeFt)) out << r.altitudeFt;
    }
    std::sort(out.begin(), out.end());
    return out;
}

int PerformanceTables::defaultCruiseAltitude(int distanceNm) const {
    for (const AltitudeForDistanceRow& r : altitudeForDistance) {
        if (r.belowNm <= 0 || distanceNm < r.belowNm) return r.altitudeFt;
    }
    // Without a rule in the file: the highest level that leaves half of the flight for the cruise.
    const QList<int> altitudes = cruiseAltitudes();
    for (auto it = altitudes.rbegin(); it != altitudes.rend(); ++it) {
        const FlightProfile p = computeFlightProfile(*this, 20000, *it, typicalTakeoffLbs);
        if (p.valid && (p.climbNm + p.descentNm) * 2 <= distanceNm) return *it;
    }
    return altitudes.isEmpty() ? 0 : altitudes.first();
}

int PerformanceTables::minWeightLbs() const {
    int w = std::numeric_limits<int>::max();
    const auto look = [&w](const auto& rows) { for (const auto& r : rows) w = std::min(w, r.weightLbs); };
    look(takeoff);
    look(climb);
    look(cruise);
    look(descent);
    look(holding);
    return w;
}

int PerformanceTables::maxWeightLbs() const {
    int w = 0;
    const auto look = [&w](const auto& rows) { for (const auto& r : rows) w = std::max(w, r.weightLbs); };
    look(takeoff);
    look(climb);
    look(cruise);
    look(descent);
    look(holding);
    return w;
}

const PerformanceTables* findPerformanceTables(const QList<PerformanceTables>& all, const Aircraft* ac) {
    if (!ac) return nullptr;
    for (const PerformanceTables& t : all) {
        if (t.matches(*ac)) return &t;
    }
    return nullptr;
}

// ---- Takeoff --------------------------------------------------------------------------------

TakeoffResult computeTakeoff(const PerformanceTables& tables, int takeoffWeightLbs, int pressureAltFt, int oatC,
                             const QString& flaps, bool antiIce, int availableRunwayFt, const RunwayState& runway) {
    TakeoffResult res;
    res.tablesName = tables.name;
    res.flaps = flaps.isEmpty() && tables.hasTakeoff() ? tables.takeoff.first().flaps : flaps;
    res.antiIce = antiIce;
    res.inputPressureAltFt = pressureAltFt;
    res.inputOatC = oatC;
    res.inputWeightLbs = takeoffWeightLbs;
    res.enrouteClimbKias = tables.enrouteClimbKias;
    res.runwayAvailableFt = availableRunwayFt;
    res.runway = runway;
    fillReturnSpeeds(res, tables);

    const TakeoffChart chart(tables, pressureAltFt, oatC, res.flaps, antiIce, runway);
    if (!chart.hasFigures()) return res;
    res.valid = true;
    res.notCounted = chart.notCounted();

    const TakeoffChart::Figures f = chart.at(takeoffWeightLbs);
    if (!f.problem.isEmpty()) {
        res.exceedsLimit = true;
        res.outOfChart = f.outOfChart;
        res.limitReason = f.problem;
        return res;
    }
    res.v1Kias = f.v1Kias;
    res.vrKias = f.vrKias;
    res.v2Kias = f.v2Kias;
    res.fieldLengthFt = f.fieldLengthFt;
    if (availableRunwayFt > 0) res.runwayMarginFt = availableRunwayFt - res.fieldLengthFt;
    return res;
}

// ---- Climb, cruise, descent, holding ----------------------------------------------------------

FlightProfile computeFlightProfile(const PerformanceTables& tables, int distanceNm, int cruiseAltitudeFt,
                                   int takeoffWeightLbs, const QString& cruiseMode, const QString& descentMode,
                                   bool antiIce, int headwindKts) {
    FlightProfile p;
    if (distanceNm <= 0 || !tables.hasProfile()) return p;

    p.tablesName = tables.name;
    p.climbSchedule = tables.climbSchedule;
    p.descentMode = descentMode.isEmpty() ? tables.descent.first().mode : descentMode;
    p.antiIce = antiIce;
    p.cruiseAltitudeFt = cruiseAltitudeFt;
    p.takeoffWeightLbs = std::clamp(takeoffWeightLbs, tables.minWeightLbs(), tables.maxWeightLbs());
    const QString wantedCruise = cruiseMode.isEmpty() ? tables.cruise.first().mode : cruiseMode;

    const ClimbRow* climb = nearestRow(
        tables.climb, [&](const ClimbRow& r) { return r.antiIce == antiIce; },
        byAltitudeAndWeight<ClimbRow>(cruiseAltitudeFt, p.takeoffWeightLbs));
    if (!climb) return p;
    p.climbMin = climb->minutes;
    p.climbNm = std::max(0, climb->nm - roundInt(headwindKts * climb->minutes / 60.0));
    p.climbFuelLbs = climb->fuelLbs;
    p.climbTopFpm = climb->fpm;

    // The weight drops during the flight: a first estimate for the middle of the cruise and the descent.
    const CruiseRow* cruise = nearestRow(
        tables.cruise, [&](const CruiseRow& r) { return r.mode == wantedCruise; },
        byAltitudeAndWeight<CruiseRow>(cruiseAltitudeFt, p.takeoffWeightLbs - p.climbFuelLbs - 200));
    const DescentRow* descent = nearestRow(
        tables.descent, [&](const DescentRow& r) { return r.mode == p.descentMode && r.antiIce == antiIce; },
        byAltitudeAndWeight<DescentRow>(cruiseAltitudeFt, p.takeoffWeightLbs - p.climbFuelLbs - 450));
    if (!cruise || !descent) return p;
    p.valid = true;
    p.descentMin = descent->minutes;
    p.descentNm = std::max(0, descent->nm - roundInt(headwindKts * descent->minutes / 60.0));
    p.descentFuelLbs = descent->fuelLbs;
    p.descentStartKias = descent->kias;

    // A short route: less climb and descent.
    if (p.climbNm + p.descentNm > distanceNm) {
        const double ratio = static_cast<double>(distanceNm) / (p.climbNm + p.descentNm);
        p.climbNm = roundInt(p.climbNm * ratio);
        p.descentNm = std::max(0, distanceNm - p.climbNm);
        p.climbMin = std::max(1, roundInt(p.climbMin * ratio));
        p.descentMin = std::max(1.0, std::round(p.descentMin * ratio * 10.0) / 10.0);
        p.climbFuelLbs = roundInt(p.climbFuelLbs * ratio);
        p.descentFuelLbs = roundInt(p.descentFuelLbs * ratio);
    }

    p.cruiseNm = std::max(0, distanceNm - p.climbNm - p.descentNm);
    p.cruiseN1 = cruise->n1;
    p.cruiseFuelFlowLph = roundInt(cruise->fuelFlowLph * (antiIce ? tables.antiIceFuelFactor : 1.0));
    p.cruiseKias = cruise->kias;
    p.cruiseMach = cruise->mach;
    p.cruiseKtas = cruise->ktas;
    if (p.cruiseNm > 0) {
        const double hours = static_cast<double>(p.cruiseNm) / std::max(30, cruise->ktas - headwindKts);
        p.cruiseMin = roundInt(hours * 60.0);
        p.cruiseFuelLbs = roundInt(hours * p.cruiseFuelFlowLph);
    }

    const int landingLbs = p.takeoffWeightLbs - p.climbFuelLbs - p.cruiseFuelLbs - p.descentFuelLbs;
    const HoldingRow* holding = nearestRow(
        tables.holding, [&](const HoldingRow& r) { return r.antiIce == antiIce; },
        byAltitudeAndWeight<HoldingRow>(kHoldingReserveAltitudeFt, landingLbs));
    p.holdingLph = holding ? holding->fuelFlowLph : p.cruiseFuelFlowLph;
    p.holdingReserveLbs = roundInt(p.holdingLph * (kHoldingReserveMinutes / 60.0));

    p.totalFlightMin = p.climbMin + p.cruiseMin + roundInt(p.descentMin);
    p.tripFuelLbs = p.climbFuelLbs + p.cruiseFuelLbs + p.descentFuelLbs;
    return p;
}

QString signedPercent(int percent) { return QString("%1%2 %").arg(percent > 0 ? "+" : "").arg(percent); }

QString PerformanceTables::identity() const {
    QString text = name;
    if (!revision.isEmpty()) text += ", revision " + revision;
    if (!checksum.isEmpty()) text += " [" + checksum + "]";
    if (burnCorrectionPct != 0) text += ", burn " + signedPercent(burnCorrectionPct);
    return text;
}

QString shownAircraftFile(const QString& identity) {
    if (language() == Language::English) return identity;
    return identity == "none" ? tl("none") : QString(identity).replace(", revision ", tl(", revision ")).replace(", burn ", tl(", burn "));
}

} // namespace apron
