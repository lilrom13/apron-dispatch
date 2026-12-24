#include "BurnHistory.h"
#include "PostFlight.h"
#include "Language.h"

#include <algorithm>
#include <cmath>

namespace apron {

std::optional<BurnSample> burnSample(const Mission& m, const MissionMetrics* plan) {
    constexpr int kShortestTripLbs = 100; // below, the taxi and the rounding say more than the flight
    const PostFlightRecord& r = m.postFlight;
    if (m.status != MissionStatus::Completed || !r.recorded || isDiverted(m)) return std::nullopt;
    if (!plan || !plan->fuel.available || plan->fuel.tripFuelLbs < kShortestTripLbs || r.fuelInLbs <= 0) return std::nullopt;
    BurnSample s{m.missionCode, plan->fuel.tripFuelLbs, fuelUsedLbs(r) - plan->fuel.taxiFuelLbs, 0};
    const double factor = (1.0 + r.burnCorrectionPct / 100.0) * s.burnedLbs / s.plannedLbs;
    s.correctionPct = static_cast<int>(std::lround((factor - 1.0) * 100.0));
    if (s.correctionPct < BurnHistory::kLowestPct || s.correctionPct > BurnHistory::kHighestPct) return std::nullopt;
    return s;
}

BurnHistory burnHistory(const QString& aircraftId, const QList<Mission>& missions, const MetricsOf& metricsOf) {
    QList<const Mission*> flown;
    for (const Mission& m : missions) {
        if (m.aircraftId == aircraftId && m.postFlight.recorded) flown << &m;
    }
    std::sort(flown.begin(), flown.end(), [](const Mission* a, const Mission* b) {
        return a->postFlight.offBlockUtc > b->postFlight.offBlockUtc;
    });

    BurnHistory h;
    for (const Mission* m : flown) {
        if (h.flights.size() == BurnHistory::kFlights) break;
        if (const auto sample = burnSample(*m, metricsOf(m->id))) h.flights << *sample;
    }
    if (h.flights.isEmpty()) return h;
    QList<int> sorted;
    for (const BurnSample& s : h.flights) sorted << s.correctionPct;
    std::sort(sorted.begin(), sorted.end());
    const qsizetype middle = sorted.size() / 2;
    h.measuredPct = sorted.size() % 2 ? sorted[middle] : static_cast<int>(std::lround((sorted[middle - 1] + sorted[middle]) / 2.0));
    return h;
}

QString describeBurn(const BurnHistory& h) {
    if (!h.enough()) return {};
    const QString flights = tl("The last %1 flights burned ").arg(h.flights.size());
    if (h.measuredPct == 0) return flights + tl("what the plan says without a correction.");
    return flights + tl("%1 % %2 than the plan says without a correction.")
                         .arg(std::abs(h.measuredPct)).arg(h.measuredPct > 0 ? tl("more") : tl("less"));
}

PerformanceTables withBurnCorrection(PerformanceTables t, int pct) {
    if (pct == 0) return t;
    t.burnCorrectionPct = pct;
    const double f = 1.0 + pct / 100.0;
    const auto fuel = [f](int& v) { v = static_cast<int>(std::lround(v * f)); };
    for (ClimbRow& r : t.climb) fuel(r.fuelLbs);
    for (CruiseRow& r : t.cruise) {
        fuel(r.fuelFlowLph);
        r.nmPer100LbHw50 /= f;
        r.nmPer100Lb /= f;
        r.nmPer100LbTw50 /= f;
    }
    for (DescentRow& r : t.descent) fuel(r.fuelLbs);
    for (HoldingRow& r : t.holding) fuel(r.fuelFlowLph);
    t.alternateFuelFlowLph *= f;
    return t;
}

} // namespace apron
