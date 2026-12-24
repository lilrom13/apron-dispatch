#include "RunwayPerformance.h"
#include "Units.h"
#include "Language.h"

#include <algorithm>
#include <cmath>

namespace apron {

namespace {

constexpr int kMaxCountedHeadwindKts = 30; // the last column of the tables
constexpr int kTableTailwindKts = 10;
constexpr double kLevelPercent = 0.05;     // flatter than this is level

int roundInt(double v) { return static_cast<int>(std::lround(v)); }
int lerpInt(int a, int b, double t) { return roundInt(a + (b - a) * t); }
int roundUpTo10(double v) { return static_cast<int>(std::ceil((v - 0.001) / 10.0)) * 10; }

// The next chart value at or above the condition, or the highest one of the chart.
template <typename Row, typename Pass>
std::optional<int> nextUp(const QList<Row>& rows, int Row::*axis, int value, Pass pass) {
    std::optional<int> above;
    std::optional<int> highest;
    for (const Row& r : rows) {
        if (!pass(r)) continue;
        const int v = r.*axis;
        if (!highest || v > *highest) highest = v;
        if (v >= value && (!above || v < *above)) above = v;
    }
    return above ? above : highest;
}

// The rows for one altitude and temperature: the next higher ones of the chart. Says what lies beyond it.
template <typename Row, typename Pass>
QList<const Row*> chartBlock(const QList<Row>& rows, int pressureAltFt, int oatC, Pass pass, QStringList& beyond,
                             const QString& setting = {}) {
    const auto alt = nextUp(rows, &Row::pressureAltFt, pressureAltFt, pass);
    if (!alt) return {};
    const auto atAltitude = [&](const Row& r) { return r.pressureAltFt == *alt && pass(r); };
    const int oat = *nextUp(rows, &Row::oatC, oatC, atAltitude); // a high airport may stop at a lower temperature
    if (pressureAltFt > *alt) beyond << QString("PA %1 ft > %2 ft").arg(pressureAltFt).arg(*alt);
    if (oatC > oat) beyond << tl("OAT %1 C > %2 C at PA %3 ft%4").arg(oatC).arg(oat).arg(*alt).arg(setting);
    QList<const Row*> out;
    for (const Row& r : rows) {
        if (r.oatC == oat && atAltitude(r)) out << &r;
    }
    return out;
}

// The rows around a weight. Lighter than the chart: the lightest row twice. Heavier: the second is null.
template <typename Row>
std::pair<const Row*, const Row*> aroundWeight(const QList<const Row*>& rows, int weightLbs) {
    const Row* lo = nullptr;
    const Row* hi = nullptr;
    for (const Row* r : rows) {
        if (r->weightLbs <= weightLbs && (!lo || r->weightLbs > lo->weightLbs)) lo = r;
        if (r->weightLbs >= weightLbs && (!hi || r->weightLbs < hi->weightLbs)) hi = r;
    }
    return {lo ? lo : hi, hi};
}

template <typename Row>
double weightShare(const Row* lo, const Row* hi, int weightLbs) {
    return lo == hi ? 0.0 : static_cast<double>(weightLbs - lo->weightLbs) / (hi->weightLbs - lo->weightLbs);
}

// A figure for the wind from the columns of a row. 0 when the row has none for it.
double atWind(int headwindKts, int tw10, int calm, int hw10, int hw20, int hw30) {
    if (calm <= 0) return 0.0;
    if (headwindKts < 0) return tw10 <= 0 ? 0.0 : calm + (tw10 - calm) * (-headwindKts / 10.0);
    int columns[] = {calm, hw10, hw20, hw30};
    for (int i = 1; i < 4; ++i) {
        if (columns[i] <= 0) columns[i] = columns[i - 1];
    }
    const double at = std::min(headwindKts, kMaxCountedHeadwindKts) / 10.0;
    const int i = std::min(2, static_cast<int>(at));
    return columns[i] + (columns[i + 1] - columns[i]) * (at - i);
}

struct CurvePoint {
    double x = 0;
    double y = 0;
};

// Read along a curve. Below it the first difference stays the same; above it there is no figure.
std::optional<double> alongCurve(QList<CurvePoint> curve, double x) {
    if (curve.isEmpty()) return std::nullopt;
    std::sort(curve.begin(), curve.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    if (x <= curve.first().x) return x + (curve.first().y - curve.first().x);
    for (int i = 1; i < curve.size(); ++i) {
        const CurvePoint& a = curve[i - 1];
        const CurvePoint& b = curve[i];
        if (x <= b.x) return a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
    }
    return std::nullopt;
}

enum class Counted { Yes, NotInFile, BeyondTable };

Counted applySlope(const PerformanceTables& t, const QString& phase, const QString& flaps, bool antiIce,
                   const QString& chartRunway, double slope, double& distanceFt) {
    if (std::abs(slope) < kLevelPercent) return Counted::Yes;
    const double steep = std::abs(slope);
    const auto matches = [&](const RunwaySlopeRow& r) {
        return (r.slopePercent < 0) == (slope < 0) && r.phase == phase && r.flaps == flaps && r.runway == chartRunway &&
               (phase == "landing" || r.antiIce == antiIce);
    };
    double inner = 0.0; // the two slopes of the table around this one, 0 = level
    double outer = 0.0;
    bool any = false;
    for (const RunwaySlopeRow& r : t.runwaySlopes) {
        if (!matches(r)) continue;
        any = true;
        const double s = std::abs(r.slopePercent);
        if (s <= steep && s > inner) inner = s;
        if (s >= steep && (outer == 0.0 || s < outer)) outer = s;
    }
    // Downhill helps a takeoff and uphill a landing: without figures the level distance is on the safe side.
    if (!any) return (slope < 0) == (phase == "takeoff") ? Counted::Yes : Counted::NotInFile;
    if (outer == 0.0) return Counted::BeyondTable;
    const auto corrected = [&](double s) -> std::optional<double> {
        if (s == 0.0) return distanceFt;
        QList<CurvePoint> curve;
        for (const RunwaySlopeRow& r : t.runwaySlopes) {
            if (matches(r) && std::abs(std::abs(r.slopePercent) - s) < 1e-6) {
                curve << CurvePoint{static_cast<double>(r.levelFt), static_cast<double>(r.correctedFt)};
            }
        }
        return alongCurve(curve, distanceFt);
    };
    const auto a = corrected(inner);
    const auto b = corrected(outer);
    if (!a || !b) return Counted::BeyondTable;
    distanceFt = outer == inner ? *b : *a + (*b - *a) * (steep - inner) / (outer - inner);
    return Counted::Yes;
}

Counted applyCondition(const PerformanceTables& t, const QString& phase, const QString& flaps, const QString& condition,
                       double& distanceFt, double* tailwindFactor = nullptr) {
    QList<CurvePoint> curve;
    for (const RunwayConditionRow& r : t.runwayConditions) {
        if (r.phase != phase || r.flaps != flaps || r.condition.compare(condition, Qt::CaseInsensitive) != 0) continue;
        curve << CurvePoint{static_cast<double>(r.dryFt), static_cast<double>(r.requiredFt)};
        if (tailwindFactor) *tailwindFactor = r.tailwindFactor;
    }
    if (curve.isEmpty()) return Counted::NotInFile;
    const auto needed = alongCurve(curve, distanceFt);
    if (!needed) return Counted::BeyondTable;
    distanceFt = std::max(distanceFt, *needed);
    return Counted::Yes;
}

QString standardFlaps(const QStringList& settings, const QString& flaps) {
    return flaps.isEmpty() && !settings.isEmpty() ? settings.first() : flaps;
}

QString slopeText(double percent) {
    return QString("%1 % %2").arg(std::abs(percent), 0, 'f', 1).arg(percent < 0 ? tl("downhill") : tl("uphill"));
}

// The highest weight that passes, rounded down to 10 lb; 0 when the lightest does not.
template <typename Fits>
int heaviestThatFits(int lightest, int heaviest, Fits fits) {
    if (!fits(lightest)) return 0;
    if (fits(heaviest)) return heaviest;
    int good = lightest;
    int bad = heaviest;
    while (bad - good > 1) {
        const int middle = (good + bad) / 2;
        (fits(middle) ? good : bad) = middle;
    }
    return good / 10 * 10;
}

bool isDry(const QString& surface) { return surface.isEmpty() || surface.compare(kDryRunway, Qt::CaseInsensitive) == 0; }
bool isWet(const QString& surface) { return surface.compare(kWetRunway, Qt::CaseInsensitive) == 0; }

} // namespace

// ---- Takeoff --------------------------------------------------------------------------------

TakeoffChart::TakeoffChart(const PerformanceTables& tables, int pressureAltFt, int oatC, const QString& flaps,
                           bool antiIce, const RunwayState& runway)
    : m_tables(tables),
      m_flaps(flaps.isEmpty() && tables.hasTakeoff() ? tables.takeoff.first().flaps : flaps),
      m_antiIce(antiIce),
      m_runway(runway) {
    const QString setting = antiIce ? tl(" with anti-ice") : "";
    const auto readRows = [&](const QString& surface) {
        m_chartRunway = surface;
        m_rows = chartBlock(tables.takeoff, pressureAltFt, oatC, [&](const TakeoffRow& r) {
            return r.antiIce == antiIce && r.runway == surface && r.flaps == m_flaps;
        }, m_beyond, setting);
    };
    if (isWet(runway.surface)) readRows(kWetRunway);
    if (m_rows.isEmpty()) {
        readRows(kDryRunway);
        m_useCondition = !isDry(runway.surface);
    }
    std::sort(m_rows.begin(), m_rows.end(),
              [](const TakeoffRow* a, const TakeoffRow* b) { return a->weightLbs < b->weightLbs; });

    const bool windColumns = std::any_of(m_rows.begin(), m_rows.end(), [](const TakeoffRow* r) {
        return r->fieldTw10Ft > 0 || r->fieldHw10Ft > 0;
    });
    if (runway.headwindKts < 0 && !windColumns) {
        m_notCounted << tl("tailwind");
        m_runway.headwindKts = 0;
    } else if (runway.headwindKts < -kTableTailwindKts) {
        m_beyond << tl("tailwind %1 kt > %2 kt").arg(-runway.headwindKts).arg(kTableTailwindKts);
    }
    double probe = 0.0; // only to see whether the file has the table
    if (applySlope(tables, "takeoff", m_flaps, antiIce, m_chartRunway, m_runway.slopePercent, probe) == Counted::NotInFile) {
        m_notCounted << tl("uphill slope");
        m_runway.slopePercent = 0.0;
    }
    if (m_useCondition && applyCondition(tables, "takeoff", m_flaps, runway.surface, probe) == Counted::NotInFile) {
        m_notCounted << tl("%1 runway").arg(tl(runway.surface).toLower());
        m_useCondition = false;
    }
}

int TakeoffChart::minWeightLbs() const { return m_rows.isEmpty() ? 0 : m_rows.first()->weightLbs; }
int TakeoffChart::maxWeightLbs() const { return m_rows.isEmpty() ? 0 : m_rows.last()->weightLbs; }

TakeoffChart::Figures TakeoffChart::at(int weightLbs) const {
    Figures f;
    const auto noFigure = [&f](const QString& why, bool outOfChart) {
        f.problem = why;
        f.outOfChart = outOfChart;
        return f;
    };
    // Reading the edge of the chart instead would give a field length that is too short.
    QStringList beyond = m_beyond;
    if (weightLbs > maxWeightLbs()) beyond << tl("weight %1 > %2").arg(weightText(weightLbs)).arg(weightText(maxWeightLbs()));
    if (!beyond.isEmpty()) return noFigure(tl("Outside the takeoff chart: ") + beyond.join(", "), true);

    const auto [lo, hi] = aroundWeight(m_rows, weightLbs);
    const auto fieldOf = [this](const TakeoffRow& r) {
        return atWind(m_runway.headwindKts, r.fieldTw10Ft, r.fieldLengthFt, r.fieldHw10Ft, r.fieldHw20Ft, r.fieldHw30Ft);
    };
    const double fieldLo = fieldOf(*lo);
    const double fieldHi = fieldOf(*hi);
    if (fieldLo <= 0.0 || fieldHi <= 0.0) {
        return noFigure(tl("The takeoff chart shows no field length (WAT limit) -- reduce weight"), false);
    }
    const double t = weightShare(lo, hi, weightLbs);
    double field = roundInt((fieldLo + (fieldHi - fieldLo) * t) / 10.0) * 10;
    if (applySlope(m_tables, "takeoff", m_flaps, m_antiIce, m_chartRunway, m_runway.slopePercent, field) == Counted::BeyondTable) {
        return noFigure(tl("The aircraft file has no takeoff figure for a slope of %1 with %2 ft on a level runway")
                            .arg(slopeText(m_runway.slopePercent)).arg(roundUpTo10(field)), true);
    }
    if (m_useCondition && applyCondition(m_tables, "takeoff", m_flaps, m_runway.surface, field) == Counted::BeyondTable) {
        return noFigure(tl("The aircraft file has no takeoff figure for \"%1\" with %2 ft on a dry runway")
                            .arg(m_runway.surface).arg(roundUpTo10(field)), true);
    }
    const auto v1Of = [this](const TakeoffRow& r) {
        return roundInt(atWind(m_runway.headwindKts, r.v1Tw10Kias > 0 ? r.v1Tw10Kias : r.v1Kias, r.v1Kias,
                               r.v1Hw10Kias, r.v1Hw20Kias, r.v1Hw30Kias));
    };
    f.vrKias = lerpInt(lo->vrKias, hi->vrKias, t);
    f.v1Kias = std::min(lerpInt(v1Of(*lo), v1Of(*hi), t), f.vrKias);
    f.v2Kias = lerpInt(lo->v2Kias, hi->v2Kias, t);
    f.fieldLengthFt = roundUpTo10(field);
    return f;
}

std::optional<int> takeoffClimbLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, const QString& flaps,
                                        bool antiIce) {
    if (tables.takeoffLimits.isEmpty()) return std::nullopt;
    const QString setting = flaps.isEmpty() && tables.hasTakeoff() ? tables.takeoff.first().flaps : flaps;
    QStringList beyond;
    const auto rows = chartBlock(tables.takeoffLimits, pressureAltFt, oatC, [&](const TakeoffLimitRow& r) {
        return r.antiIce == antiIce && r.flaps == setting;
    }, beyond);
    if (rows.isEmpty()) return std::nullopt;
    return beyond.isEmpty() ? rows.first()->maxLbs : 0;
}

std::optional<int> takeoffRunwayLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, int availableFt,
                                         const QString& flaps, bool antiIce, const RunwayState& runway) {
    if (availableFt <= 0) return std::nullopt;
    const TakeoffChart chart(tables, pressureAltFt, oatC, flaps, antiIce, runway);
    if (!chart.hasFigures()) return std::nullopt;
    const auto fits = [&](int weight) {
        const auto f = chart.at(weight);
        return f.problem.isEmpty() && f.fieldLengthFt <= availableFt;
    };
    return heaviestThatFits(chart.minWeightLbs(), chart.maxWeightLbs(), fits);
}

QList<WeightLimit> takeoffWeightLimits(const PerformanceTables& tables, const WeightBalanceSpec& weights, int pressureAltFt,
                                       int oatC, int availableFt, int tripFuelLbs, int landingLimitLbs,
                                       const QString& flaps, bool antiIce, const RunwayState& runway) {
    QList<WeightLimit> out;
    if (weights.mtowLbs > 0) out << WeightLimit{tl("STRUCTURE"), weights.mtowLbs};
    if (const auto lbs = takeoffClimbLimitLbs(tables, pressureAltFt, oatC, flaps, antiIce)) out << WeightLimit{tl("CLIMB"), *lbs};
    if (const auto lbs = takeoffRunwayLimitLbs(tables, pressureAltFt, oatC, availableFt, flaps, antiIce, runway)) {
        out << WeightLimit{tl("RUNWAY"), *lbs};
    }
    int landing = weights.mlwLbs;
    if (landingLimitLbs > 0) landing = landing > 0 ? std::min(landing, landingLimitLbs) : landingLimitLbs;
    if (landing > 0 && tripFuelLbs > 0) out << WeightLimit{tl("LANDING WEIGHT"), landing + tripFuelLbs};
    std::stable_sort(out.begin(), out.end(), [](const WeightLimit& a, const WeightLimit& b) { return a.lbs < b.lbs; });
    return out;
}

// ---- Landing --------------------------------------------------------------------------------

std::optional<int> landingWeightLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, const QString& flaps,
                                         const RunwayState& runway) {
    if (tables.landingLimits.isEmpty()) return std::nullopt;
    const QString setting = flaps.isEmpty() && !tables.landing.isEmpty() ? tables.landing.first().flaps
                                                                         : standardFlaps({tables.landingLimits.first().flaps}, flaps);
    // The next steeper downhill slope and the next stronger tailwind of the table, or its last ones.
    const double slope = runway.slopePercent > -kLevelPercent ? 0.0 : runway.slopePercent;
    const int wind = std::min(0, runway.headwindKts);
    double chartSlope = -1000.0;
    double steepest = 0.0;
    int chartWind = -1000;
    int strongest = 0;
    bool any = false;
    for (const LandingLimitRow& r : tables.landingLimits) {
        if (r.flaps != setting) continue;
        any = true;
        steepest = std::min(steepest, r.slopePercent);
        strongest = std::min(strongest, r.windKts);
        if (r.slopePercent <= slope + 1e-6) chartSlope = std::max(chartSlope, r.slopePercent);
        if (r.windKts <= wind) chartWind = std::max(chartWind, r.windKts);
    }
    if (!any) return std::nullopt;
    if (chartSlope < -100.0) chartSlope = steepest;
    if (chartWind < -100) chartWind = strongest;
    QStringList beyond;
    const auto rows = chartBlock(tables.landingLimits, pressureAltFt, oatC, [&](const LandingLimitRow& r) {
        return r.windKts == chartWind && r.slopePercent == chartSlope && r.flaps == setting;
    }, beyond);
    if (rows.isEmpty()) return std::nullopt;
    return beyond.isEmpty() ? rows.first()->maxLbs : 0;
}

LandingResult computeLanding(const PerformanceTables& tables, int weightLbs, int pressureAltFt, int oatC,
                             const QString& flaps, const RunwayState& runway, int availableFt, double planningFactor) {
    LandingResult res;
    res.tablesName = tables.name;
    res.flaps = flaps.isEmpty() && !tables.landing.isEmpty() ? tables.landing.first().flaps : flaps;
    res.inputWeightLbs = weightLbs;
    res.inputPressureAltFt = pressureAltFt;
    res.inputOatC = oatC;
    res.runway = runway;
    res.runwayAvailableFt = availableFt;
    res.weightLimitLbs = landingWeightLimitLbs(tables, pressureAltFt, oatC, res.flaps, runway);

    QStringList beyond;
    const auto rows = chartBlock(tables.landing, pressureAltFt, oatC,
                                 [&](const LandingRow& r) { return r.flaps == res.flaps; }, beyond);
    if (rows.isEmpty()) return res;
    res.valid = true;
    const auto noFigure = [&res](const QString& why, bool outOfChart = true) {
        res.outOfChart = outOfChart;
        res.limitReason = why;
        return res;
    };

    int maxWeight = 0;
    bool windColumns = false;
    for (const LandingRow* r : rows) {
        maxWeight = std::max(maxWeight, r->weightLbs);
        windColumns = windColumns || r->distanceTw10Ft > 0 || r->distanceHw10Ft > 0;
    }
    int wind = runway.headwindKts;
    if (wind < 0 && !windColumns) {
        res.notCounted << tl("tailwind");
        wind = 0;
    }
    if (wind < -kTableTailwindKts) beyond << tl("tailwind %1 kt > %2 kt").arg(-wind).arg(kTableTailwindKts);
    if (weightLbs > maxWeight) beyond << tl("weight %1 > %2").arg(weightText(weightLbs)).arg(weightText(maxWeight));
    if (!beyond.isEmpty()) return noFigure(tl("Outside the landing chart: ") + beyond.join(", "));

    const auto [lo, hi] = aroundWeight(rows, weightLbs);
    const auto distanceOf = [wind](const LandingRow& r) {
        return atWind(wind, r.distanceTw10Ft, r.distanceFt, r.distanceHw10Ft, r.distanceHw20Ft, r.distanceHw30Ft);
    };
    const double distLo = distanceOf(*lo);
    const double distHi = distanceOf(*hi);
    if (distLo <= 0.0 || distHi <= 0.0) return noFigure(tl("The landing chart shows no distance here -- reduce weight"), false);
    const double t = weightShare(lo, hi, weightLbs);
    res.vrefKias = lerpInt(lo->vrefKias, hi->vrefKias, t);
    res.vappKias = lerpInt(lo->vappKias, hi->vappKias, t);
    double distance = distLo + (distHi - distLo) * t;

    switch (applySlope(tables, "landing", res.flaps, false, kDryRunway, runway.slopePercent, distance)) {
    case Counted::Yes: break;
    case Counted::NotInFile: res.notCounted << tl("downhill slope"); break;
    case Counted::BeyondTable:
        return noFigure(tl("The aircraft file has no landing figure for a slope of ") + slopeText(runway.slopePercent));
    }
    res.dryDistanceFt = roundUpTo10(distance);
    res.distanceFt = res.dryDistanceFt;
    res.planningDistanceFt = roundUpTo10(distance * planningFactor);
    if (isDry(runway.surface)) return res;

    const double wetPlanning = distance * planningFactor * kWetPlanningFactor;
    double tailwindFactor = 0.0;
    switch (applyCondition(tables, "landing", res.flaps, runway.surface, distance, &tailwindFactor)) {
    case Counted::Yes:
        if (wind < 0 && tailwindFactor <= 0.0) {
            return noFigure(tl("The aircraft file has no landing figure for \"%1\" with a tailwind").arg(runway.surface));
        }
        if (wind < 0) distance *= tailwindFactor;
        break;
    case Counted::NotInFile: res.notCounted << tl("%1 runway").arg(tl(runway.surface).toLower()); break;
    case Counted::BeyondTable:
        return noFigure(tl("The aircraft file has no landing figure for \"%1\" with %2 ft on a dry runway")
                            .arg(runway.surface).arg(res.dryDistanceFt));
    }
    res.distanceFt = roundUpTo10(distance);
    res.planningDistanceFt = roundUpTo10(std::max(wetPlanning, distance * (isWet(runway.surface) ? 1.0 : kWetPlanningFactor)));
    return res;
}

std::optional<int> landingRunwayLimitLbs(const PerformanceTables& tables, int pressureAltFt, int oatC, int availableFt,
                                         const QString& flaps, const RunwayState& runway, double planningFactor) {
    if (tables.landing.isEmpty() || availableFt <= 0) return std::nullopt;
    int lightest = tables.landing.first().weightLbs;
    int heaviest = lightest;
    for (const LandingRow& r : tables.landing) {
        lightest = std::min(lightest, r.weightLbs);
        heaviest = std::max(heaviest, r.weightLbs);
    }
    return heaviestThatFits(lightest, heaviest, [&](int weight) {
        const LandingResult r = computeLanding(tables, weight, pressureAltFt, oatC, flaps, runway, availableFt, planningFactor);
        return r.hasFigures() && !r.overPlanning();
    });
}

// ---- Climb with one engine ------------------------------------------------------------------

int isaTemperatureC(int altitudeFt) { return roundInt(std::max(-56.5, 15.0 - 1.98 * altitudeFt / 1000.0)); }

int gradientFtPerNm(double percent) { return roundInt(percent / 100.0 * 6076.12); }

namespace {

// Rows of one segment: between two altitudes of the chart, at the next higher temperature and between two weights.
std::optional<double> gradientAt(const QList<ClimbGradientRow>& rows, int pressureAltFt, int oatC, int weightLbs) {
    std::optional<int> below;
    std::optional<int> above;
    for (const ClimbGradientRow& r : rows) {
        if (r.pressureAltFt <= pressureAltFt && (!below || r.pressureAltFt > *below)) below = r.pressureAltFt;
        if (r.pressureAltFt >= pressureAltFt && (!above || r.pressureAltFt < *above)) above = r.pressureAltFt;
    }
    if (!above) return std::nullopt;
    const auto at = [&](int altitudeFt) -> std::optional<double> {
        QStringList beyond;
        const auto block = chartBlock(rows, altitudeFt, oatC, [](const ClimbGradientRow&) { return true; }, beyond);
        const auto [lo, hi] = aroundWeight(block, weightLbs);
        if (!beyond.isEmpty() || !hi) return std::nullopt;
        return lo->percent + (hi->percent - lo->percent) * weightShare(lo, hi, weightLbs);
    };
    const auto high = at(*above);
    if (!below || *below == *above || !high) return high;
    const auto low = at(*below);
    if (!low) return std::nullopt;
    return *low + (*high - *low) * (pressureAltFt - *below) / (*above - *below);
}

QList<ClimbGradientRow> gradientRows(const PerformanceTables& tables, const QString& segment, bool antiIce, const QString& flaps) {
    QList<ClimbGradientRow> out;
    for (const ClimbGradientRow& r : tables.climbGradients) {
        if (r.antiIce == antiIce && r.segment == segment && (flaps.isEmpty() || r.flaps == flaps)) out << r;
    }
    return out;
}

} // namespace

std::optional<double> climbGradientPercent(const PerformanceTables& tables, const QString& segment, int pressureAltFt,
                                           int oatC, int weightLbs, bool antiIce, const QString& flaps) {
    return gradientAt(gradientRows(tables, segment, antiIce, flaps), pressureAltFt, oatC, weightLbs);
}

int oneEngineCeilingFt(const PerformanceTables& tables, int weightLbs, int isaDeviationC, bool antiIce) {
    constexpr int kStepFt = 500;
    const QList<ClimbGradientRow> rows = gradientRows(tables, "enroute", antiIce, {});
    int highest = 0;
    for (const ClimbGradientRow& r : rows) highest = std::max(highest, r.pressureAltFt);
    for (int alt = highest; alt > 0; alt -= kStepFt) {
        const auto percent = gradientAt(rows, alt, isaTemperatureC(alt) + isaDeviationC, weightLbs);
        if (percent && *percent >= 0.0) return alt;
    }
    return 0;
}

// ---- Runways --------------------------------------------------------------------------------

int countedHeadwind(const std::optional<WindComponents>& steady, const std::optional<WindComponents>& gust) {
    int wind = steady ? steady->headwindKts : 0;
    if (gust && gust->headwindKts < 0) wind = std::min(wind, gust->headwindKts);
    return wind;
}

RunwayState runwayStateFor(const Airport& airport, const RunwayEnd& end, const StationWeather* weather, const QString& surface) {
    RunwayState state;
    state.surface = surface;
    state.slopePercent = runwaySlopePercent(airport, end).value_or(0.0);
    if (weather && weather->windDirDegTrue && weather->windSpeedKts > 0) {
        const auto steady = windComponents(end.headingTrue, *weather->windDirDegTrue, weather->windSpeedKts);
        std::optional<WindComponents> gust;
        if (weather->windGustKts) gust = windComponents(end.headingTrue, *weather->windDirDegTrue, *weather->windGustKts);
        state.headwindKts = countedHeadwind(steady, gust);
    }
    return state;
}

// ---- Cruise level, range and points on the way ----------------------------------------------

int rangeNm(const PerformanceTables& tables, int tripFuelLbs, int cruiseAltitudeFt, int takeoffWeightLbs,
            const QString& cruiseMode, const QString& descentMode, bool antiIce, int headwindKts) {
    const auto fits = [&](int nm) {
        const FlightProfile p = computeFlightProfile(tables, nm, cruiseAltitudeFt, takeoffWeightLbs, cruiseMode,
                                                     descentMode, antiIce, headwindKts);
        return p.valid && p.tripFuelLbs <= tripFuelLbs;
    };
    int good = 0;
    int bad = 12000;
    while (bad - good > 1) {
        const int middle = (good + bad) / 2;
        (fits(middle) ? good : bad) = middle;
    }
    return good;
}

QList<CruiseLevelOption> compareCruiseLevels(const PerformanceTables& tables, int distanceNm, int takeoffWeightLbs,
                                             int tripFuelAvailableLbs, const QString& cruiseMode, const QString& descentMode,
                                             bool antiIce, const std::function<int(int)>& headwindAt) {
    QList<CruiseLevelOption> out;
    for (int altitude : tables.cruiseAltitudes()) {
        CruiseLevelOption o;
        o.altitudeFt = altitude;
        o.headwindKts = headwindAt ? headwindAt(altitude) : 0;
        o.profile = computeFlightProfile(tables, distanceNm, altitude, takeoffWeightLbs, cruiseMode, descentMode, antiIce, o.headwindKts);
        if (!o.profile.valid) continue;
        if (tripFuelAvailableLbs > 0) {
            o.rangeNm = rangeNm(tables, tripFuelAvailableLbs, altitude, takeoffWeightLbs, cruiseMode, descentMode, antiIce, o.headwindKts);
        }
        out << o;
    }
    // A level that is left as soon as it is reached is no cruise level.
    CruiseLevelOption* fuel = nullptr;
    CruiseLevelOption* time = nullptr;
    for (CruiseLevelOption& o : out) {
        if (o.profile.cruiseNm <= 0) continue;
        if (!fuel || o.profile.tripFuelLbs < fuel->profile.tripFuelLbs) fuel = &o;
        if (!time || o.profile.totalFlightMin < time->profile.totalFlightMin) time = &o;
    }
    if (fuel) fuel->leastFuel = true;
    if (time) time->leastTime = true;
    return out;
}

DecisionPoints decisionPoints(const FlightProfile& p, int distanceNm, int fuelWithoutReserveLbs, int headwindKts) {
    DecisionPoints d;
    if (!p.valid || distanceNm <= 0 || p.cruiseKtas <= 0 || p.cruiseFuelFlowLph <= 0) return d;
    const double on = std::max(30, p.cruiseKtas - headwindKts);
    const double back = std::max(30, p.cruiseKtas + headwindKts);
    d.equalTimeNm = roundInt(distanceNm * back / (on + back));
    // Out and back: one climb and one descent, the rest at cruise speed.
    const double cruiseHours = std::max(0, fuelWithoutReserveLbs - p.climbFuelLbs - p.descentFuelLbs) / static_cast<double>(p.cruiseFuelFlowLph);
    // Less than that takes: a shorter climb and descent
    const int climbAndDescentLbs = p.climbFuelLbs + p.descentFuelLbs;
    const double share = climbAndDescentLbs > 0 ? std::clamp(fuelWithoutReserveLbs / static_cast<double>(climbAndDescentLbs), 0.0, 1.0)
                                                : (fuelWithoutReserveLbs > 0 ? 1.0 : 0.0);
    const double farthest = cruiseHours * on * back / (on + back) + share * (p.climbNm + p.descentNm) / 2.0;
    d.safeReturnNm = std::min(distanceNm, roundInt(farthest));
    const auto minutesTo = [&](int nm) {
        if (nm <= p.climbNm) return p.climbNm > 0 ? roundInt(p.climbMin * static_cast<double>(nm) / p.climbNm) : 0;
        return p.climbMin + roundInt((nm - p.climbNm) / on * 60.0);
    };
    d.equalTimeMin = minutesTo(d.equalTimeNm);
    d.safeReturnMin = minutesTo(d.safeReturnNm);
    return d;
}

} // namespace apron
