#include "AircraftSpec.h"
#include "Units.h"
#include "Language.h"

#include <cmath>
#include <cstdlib>

namespace apron {

namespace {

struct CategoryFigures {
    int passengers;
    int payloadKg;
    int cruiseKts;
    int rangeNm;
    int runwayFt;
};

// Typical figures, only for a tail whose own value and aircraft file both say nothing.
CategoryFigures categoryFigures(const QString& category) {
    if (category == "Very Light Jet") return {4, 590, 340, 1150, 3110};
    if (category == "Light Jet") return {7, 900, 410, 1800, 3500};
    if (category == "Midsize Jet") return {8, 1100, 440, 2500, 5000};
    if (category == "Super-Midsize Jet") return {9, 1200, 460, 3200, 5000};
    if (category == "Heavy Jet") return {14, 2500, 470, 4500, 5500};
    if (category == "Ultra-Long-Range") return {16, 2900, 480, 6500, 6000};
    if (category == "Turboprop") return {9, 1000, 270, 1500, 3000};
    return {8, 1000, 450, 3000, 4500};
}

// The cruise speed of the file: as given, or the fastest of its standard cruise mode at the highest altitude.
int fileCruiseKtas(const PerformanceTables& t) {
    if (t.cruiseKtas > 0) return t.cruiseKtas;
    if (t.cruise.isEmpty()) return 0;
    const QString mode = t.cruise.first().mode;
    int altitude = -1;
    int ktas = 0;
    for (const CruiseRow& r : t.cruise) {
        if (r.mode != mode || r.ktas <= 0) continue;
        if (r.altitudeFt > altitude || (r.altitudeFt == altitude && r.ktas > ktas)) {
            altitude = r.altitudeFt;
            ktas = r.ktas;
        }
    }
    return ktas;
}

template <class T>
void pick(T& out, ValueSource& source, const T& own, const T& fromFile) {
    if (own != T{}) {
        out = own;
        source = ValueSource::Tail;
    } else if (fromFile != T{}) {
        out = fromFile;
        source = ValueSource::File;
    } else {
        out = T{};
        source = ValueSource::None;
    }
}

template <class T>
void estimateIfNone(T& out, ValueSource& source, const T& estimate) {
    if (source != ValueSource::None) return;
    out = estimate;
    source = ValueSource::Estimate;
}

ResolvedAircraft resolve(const Aircraft& own, const PerformanceTables* tables) {
    static const PerformanceTables kNoFile;
    const PerformanceTables& t = tables ? *tables : kNoFile;
    ResolvedAircraft r;
    r.aircraft = own;
    Aircraft& ac = r.aircraft;
    AircraftSources& s = r.sources;

    pick(ac.category, s.category, own.category.trimmed(), t.category);
    pick(ac.maxPassengers, s.maxPassengers, own.maxPassengers, t.maxPassengers);
    pick(ac.cruiseSpeedKts, s.cruiseSpeedKts, own.cruiseSpeedKts, tables ? fileCruiseKtas(t) : 0);
    pick(ac.maxRangeNm, s.maxRangeNm, own.maxRangeNm, t.maxRangeNm);
    pick(ac.minRunwayFt, s.minRunwayFt, own.minRunwayFt, t.minRunwayFt);
    pick(ac.limits.maxCrosswindKts, s.maxCrosswindKts, own.limits.maxCrosswindKts, t.maxCrosswindKts);
    pick(ac.limits.maxTailwindKts, s.maxTailwindKts, own.limits.maxTailwindKts, t.maxTailwindKts);

    pick(ac.wb.bowLbs, s.bowLbs, own.wb.bowLbs, t.weights.bowLbs);
    pick(ac.wb.maxRampLbs, s.maxRampLbs, own.wb.maxRampLbs, t.weights.maxRampLbs);
    pick(ac.wb.mtowLbs, s.mtowLbs, own.wb.mtowLbs, t.weights.mtowLbs);
    pick(ac.wb.mlwLbs, s.mlwLbs, own.wb.mlwLbs, t.weights.mlwLbs);
    pick(ac.wb.mzfwLbs, s.mzfwLbs, own.wb.mzfwLbs, t.weights.mzfwLbs);

    pick(ac.maxPayloadKg, s.maxPayloadKg, own.maxPayloadKg, t.maxPayloadLbs > 0 ? lbsToExactKg(t.maxPayloadLbs) : 0.0);
    if (s.maxPayloadKg == ValueSource::None && ac.wb.mzfwLbs > ac.wb.bowLbs && ac.wb.bowLbs > 0) {
        estimateIfNone(ac.maxPayloadKg, s.maxPayloadKg, lbsToExactKg(ac.wb.mzfwLbs - ac.wb.bowLbs));
    }

    const CategoryFigures c = categoryFigures(ac.category);
    estimateIfNone(ac.maxPassengers, s.maxPassengers, c.passengers);
    estimateIfNone(ac.maxPayloadKg, s.maxPayloadKg, static_cast<double>(c.payloadKg));
    estimateIfNone(ac.cruiseSpeedKts, s.cruiseSpeedKts, c.cruiseKts);
    estimateIfNone(ac.maxRangeNm, s.maxRangeNm, c.rangeNm);
    estimateIfNone(ac.minRunwayFt, s.minRunwayFt, c.runwayFt);
    return r;
}

} // namespace

QString valueSourceLabel(ValueSource source) {
    switch (source) {
        case ValueSource::Tail: return tl("tail");
        case ValueSource::File: return tl("aircraft file");
        case ValueSource::Estimate: return tl("estimate");
        case ValueSource::None: break;
    }
    return {};
}

ResolvedAircraft resolveAircraft(const Aircraft& ac, const PerformanceTables* tables) { return resolve(ac, tables); }

ResolvedAircraft aircraftFileDefaults(const Aircraft& identity, const PerformanceTables* tables) {
    Aircraft blank;
    blank.icaoType = identity.icaoType;
    blank.model = identity.model;
    blank.category.clear();
    blank.maxPassengers = 0;
    blank.maxPayloadKg = 0;
    blank.cruiseSpeedKts = 0;
    blank.maxRangeNm = 0;
    blank.minRunwayFt = 0;
    return resolve(blank, tables);
}

QStringList differencesFromSim(const Aircraft& planned, const SimAircraft& sim) {
    constexpr double kMaxCrewShare = 0.15; // of the BOW, with catering and bags; the plugin has the same limit
    constexpr double kSameWeight = 0.02;
    const QString type = planned.icaoType.trimmed().toUpper();
    if (!sim.type.isEmpty() && !type.isEmpty() && sim.type != type) {
        return {tl("X-Plane has a %1 loaded, planned is a %2.").arg(sim.type, type)}; // its weights say nothing then
    }
    QStringList out;
    const WeightBalanceSpec& wb = planned.wb;
    if (sim.emptyLbs > 0 && wb.bowLbs > 0) {
        const int crew = wb.bowLbs - sim.emptyLbs;
        if (crew <= 0) out << tl("BOW %1 leaves no room for a crew: empty in X-Plane is %2.").arg(weightText(wb.bowLbs)).arg(weightText(sim.emptyLbs));
        else if (crew > wb.bowLbs * kMaxCrewShare) out << tl("BOW %1 is %2 over empty in X-Plane, too much for a crew.").arg(weightText(wb.bowLbs)).arg(weightText(crew));
    }
    if (sim.maxLbs > 0 && wb.mtowLbs > 0 && std::abs(sim.maxLbs - wb.mtowLbs) > wb.mtowLbs * kSameWeight) {
        out << tl("MTOW is %1 in X-Plane, planned with %2.").arg(weightText(sim.maxLbs)).arg(weightText(wb.mtowLbs));
    }
    return out;
}

} // namespace apron
