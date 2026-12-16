#include "WeightBalance.h"

#include <algorithm>
#include <cmath>

namespace apron {

namespace {
int kgToLbsInt(int kg) { return static_cast<int>(std::lround(kg * 2.20462)); }
} // namespace

WeightBalanceSpec effectiveWeightSpec(const Aircraft& ac, const PerformanceTables* tables) {
    if (ac.wb.hasWeights()) return ac.wb;
    if (tables) {
        WeightBalanceSpec s = tables->weights;
        // Keep any stations / envelope the user entered even if weights are blank.
        s.stations = ac.wb.stations;
        s.envelope = ac.wb.envelope;
        s.bowArmIn = ac.wb.bowArmIn;
        s.fuelArmIn = ac.wb.fuelArmIn;
        return s;
    }
    return ac.wb;
}

bool WbCondition::cgOutOfLimits() const {
    if (!cgArmIn.has_value()) return false;
    if (!fwdLimitIn.has_value() || !aftLimitIn.has_value()) return true; // outside envelope weight range
    return *cgArmIn < *fwdLimitIn - 1e-6 || *cgArmIn > *aftLimitIn + 1e-6;
}

std::optional<std::pair<double, double>> cgLimitsAt(const QList<CgLimitPoint>& envelope, int weightLbs) {
    if (envelope.isEmpty()) return std::nullopt;
    QList<CgLimitPoint> pts = envelope;
    std::sort(pts.begin(), pts.end(), [](const CgLimitPoint& a, const CgLimitPoint& b) {
        return a.weightLbs < b.weightLbs;
    });
    if (weightLbs < pts.first().weightLbs || weightLbs > pts.last().weightLbs) return std::nullopt;
    if (pts.size() == 1) return std::make_pair(pts.first().fwdArmIn, pts.first().aftArmIn);
    for (int i = 1; i < pts.size(); ++i) {
        const auto& a = pts[i - 1];
        const auto& b = pts[i];
        if (weightLbs >= a.weightLbs && weightLbs <= b.weightLbs) {
            const double span = std::max(1, b.weightLbs - a.weightLbs);
            const double t = (weightLbs - a.weightLbs) / span;
            return std::make_pair(a.fwdArmIn + (b.fwdArmIn - a.fwdArmIn) * t,
                                  a.aftArmIn + (b.aftArmIn - a.aftArmIn) * t);
        }
    }
    return std::make_pair(pts.last().fwdArmIn, pts.last().aftArmIn);
}

WeightBalanceResult computeWeightBalance(const WeightBalanceSpec& spec, const WeightBalanceInput& in) {
    WeightBalanceResult r;
    r.spec = spec;
    if (!spec.hasWeights()) return r;
    r.available = true;

    // --- Distribute load onto stations ---------------------------------------------
    QList<StationLoad> loads;
    for (const auto& s : spec.stations) {
        loads.append({s.name, s.kind, s.armIn, 0, s.maxLbs});
    }

    QList<int> paxStations, bagStations, cargoStations;
    for (int i = 0; i < spec.stations.size(); ++i) {
        const QString k = spec.stations[i].kind;
        if (k.compare("Pax", Qt::CaseInsensitive) == 0) paxStations << i;
        else if (k.compare("Baggage", Qt::CaseInsensitive) == 0) bagStations << i;
        else if (k.compare("Cargo", Qt::CaseInsensitive) == 0) cargoStations << i;
    }

    // Passengers fill seat rows in order; overflow stays on the last row.
    int unplacedLbs = 0;
    {
        int stationPos = 0;
        int seatsUsed = 0;
        for (const auto& p : in.passengers) {
            const int lbs = kgToLbsInt(p.weightKg > 0 ? p.weightKg : kStandardPaxWeightKg);
            r.paxLbs += lbs;
            if (paxStations.isEmpty()) {
                unplacedLbs += lbs;
                continue;
            }
            while (stationPos < paxStations.size() - 1) {
                const int seats = spec.stations[paxStations[stationPos]].seats;
                if (seats <= 0 || seatsUsed < seats) break;
                ++stationPos;
                seatsUsed = 0;
            }
            loads[paxStations[stationPos]].lbs += lbs;
            ++seatsUsed;
        }
    }

    // Fill compartments in order up to their limit; the remainder goes to the last one.
    auto fillCompartments = [&](int lbs, const QList<int>& primary, const QList<int>& fallback) {
        const QList<int>& targets = !primary.isEmpty() ? primary : fallback;
        if (targets.isEmpty()) {
            unplacedLbs += lbs;
            return;
        }
        int remaining = lbs;
        for (int idx : targets) {
            if (remaining <= 0) break;
            auto& load = loads[idx];
            const int room = load.maxLbs > 0 ? std::max(0, load.maxLbs - load.lbs) : remaining;
            const int put = std::min(room, remaining);
            load.lbs += put;
            remaining -= put;
        }
        if (remaining > 0) loads[targets.last()].lbs += remaining;
    };

    r.baggageLbs = kgToLbsInt(std::max(0, in.baggageKg));
    r.cargoLbs = kgToLbsInt(std::max(0, in.cargoKg));
    fillCompartments(r.baggageLbs, bagStations, cargoStations);
    fillCompartments(r.cargoLbs, cargoStations, bagStations);
    r.payloadLbs = r.paxLbs + r.baggageLbs + r.cargoLbs;
    r.loads = loads;

    // --- Weights & moments ---------------------------------------------------------
    const bool cgPossible = spec.hasCg() && unplacedLbs == 0;
    r.cgComputed = cgPossible;
    double zfMoment = spec.bowLbs * spec.bowArmIn;
    for (const auto& l : loads) zfMoment += l.lbs * l.armIn;

    const int zfw = spec.bowLbs + r.payloadLbs;
    const int rampFuel = std::max(0, in.rampFuelLbs);
    const int toFuel = std::max(0, rampFuel - in.taxiFuelLbs);
    const int ldgFuel = std::max(0, toFuel - in.tripFuelLbs);

    auto makeCondition = [&](const QString& label, int fuelLbs, int limit) {
        WbCondition c;
        c.label = label;
        c.weightLbs = zfw + fuelLbs;
        c.limitLbs = limit;
        if (cgPossible && c.weightLbs > 0) {
            c.cgArmIn = (zfMoment + fuelLbs * spec.fuelArmIn) / c.weightLbs;
            if (const auto lim = cgLimitsAt(spec.envelope, c.weightLbs)) {
                c.fwdLimitIn = lim->first;
                c.aftLimitIn = lim->second;
            }
        }
        return c;
    };

    r.zeroFuel = makeCondition("ZERO FUEL", 0, spec.mzfwLbs);
    r.ramp = makeCondition("RAMP", rampFuel, spec.maxRampLbs);
    r.takeoff = makeCondition("TAKEOFF", toFuel, spec.mtowLbs);
    r.landing = makeCondition("LANDING", ldgFuel, spec.mlwLbs);

    // Payload headroom: the tightest of MZFW, MTOW (at this fuel) and MLW (at landing fuel).
    int headroom = spec.mtowLbs - (spec.bowLbs + toFuel);
    if (spec.mzfwLbs > 0) headroom = std::min(headroom, spec.mzfwLbs - spec.bowLbs);
    if (spec.mlwLbs > 0) headroom = std::min(headroom, spec.mlwLbs - (spec.bowLbs + ldgFuel));
    if (spec.maxRampLbs > 0) headroom = std::min(headroom, spec.maxRampLbs - (spec.bowLbs + rampFuel));
    r.maxPayloadLbs = std::max(0, headroom);
    return r;
}

} // namespace apron
