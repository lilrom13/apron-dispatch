#include "domain/ArrivalBrief.h"

#include "domain/PerformanceTables.h"
#include "Language.h"

#include <algorithm>
#include <cmath>

namespace apron {

namespace {
constexpr double kLowestDescentFt = 2000.0; // above the field; below it is the approach
constexpr double kDescendingFpm = -300.0;
constexpr int kTailwindKts = 3;             // on the planned runway, before another one is named

void planDescent(ArrivalBrief& b, const Airport& arr, const MissionMetrics& plan, const RouteProgress& progress, const XPlaneAircraftState& state) {
    const double field = arr.elevationFt.value_or(0);
    const FlightPath& path = plan.path;
    // Still climbing: from the planned level
    const bool climbing = progress.phase == FlightPhase::Takeoff || progress.phase == FlightPhase::Climb;
    const double from = climbing ? std::max<double>(state.altitudeMslFt, path.cruiseFt) : state.altitudeMslFt;
    const double height = from - field;
    const double left = progress.distanceRemainingNm;
    if (height < kLowestDescentFt || left <= 0.0 || state.groundSpeedKts < 50.0 || path.cruiseFt - field < kLowestDescentFt || path.descentNm <= 0.0) return;
    const double needed = path.descentNm * height / (path.cruiseFt - field);
    b.descendInNm = std::max(0.0, left - needed);
    b.descendInMin = static_cast<int>(std::lround(*b.descendInNm / state.groundSpeedKts * 60.0));
    b.descentFpm = static_cast<int>(std::lround(height / (std::min(left, needed) / state.groundSpeedKts * 60.0) / 100.0)) * 100;
    b.descending = !climbing && state.verticalSpeedFpm < kDescendingFpm;
}
} // namespace

std::optional<ArrivalBrief> arrivalBrief(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& plan,
                                         const RouteProgress& progress, const XPlaneAircraftState& state,
                                         const std::optional<StationWeather>& arrivalWeather) {
    if (!inputs.arr || !state.valid || state.onGround || state.simReplay || !progress.hasRoute) return std::nullopt;
    ArrivalBrief b;
    planDescent(b, *inputs.arr, plan, progress, state);

    Mission now = mission;
    if (arrivalWeather) {
        auto& stations = now.weather.stations;
        stations.removeIf([&](const StationWeather& w) { return w.icao.compare(inputs.arr->icao, Qt::CaseInsensitive) == 0; });
        stations.append(*arrivalWeather);
        stations.last().icao = inputs.arr->icao;
    }
    const MissionMetrics m = computeMissionMetrics(now, inputs);
    b.runway = m.arrRunway;
    if (b.runway.end && b.runway.wind && b.runway.wind->tailwindKts() >= kTailwindKts) {
        const RunwaySelection best = selectRunway(*inputs.arr, {}, {}, now.weather.find(inputs.arr->icao), inputs.ac ? inputs.ac->minRunwayFt : 0, true);
        if (best.end && best.source == RunwaySource::BestWind && best.end->ident != b.runway.end->ident) b.betterRunway = best.end->ident;
    }

    if (const auto fuel = fuelOutlook(plan, progress, state); fuel && state.grossWeightLbs > 0.0) {
        b.weightLbs = static_cast<int>(std::lround(state.grossWeightLbs - state.fuelTotalLbs)) + std::max(0, fuel->atLandingLbs);
    }
    if (inputs.tables && m.landing && m.landing->valid) {
        b.landing = b.weightLbs <= 0 ? *m.landing
            : computeLanding(*inputs.tables, b.weightLbs, m.landingConditions.pressureAltFt, m.landingConditions.oatC, now.landingFlaps,
                             m.landing->runway, m.arrRunway.availableFt, inputs.landingFactor);
    }
    return b;
}

QString describeDescent(const ArrivalBrief& b) {
    if (!b.descendInNm) return {};
    if (b.descending) return tl("Descent: %1 ft/min down to the airport").arg(b.descentFpm);
    if (*b.descendInNm < 1.0) return tl("Descend now, %1 ft/min").arg(b.descentFpm);
    return tl("Descend in %1 NM (%2 min), %3 ft/min").arg(std::lround(*b.descendInNm)).arg(b.descendInMin).arg(b.descentFpm);
}

QString describeLanding(const ArrivalBrief& b) {
    QStringList parts;
    if (b.landing) {
        const LandingResult& l = *b.landing;
        if (!l.hasFigures()) parts << tl("no landing figures");
        else {
            parts << QString("VREF %1").arg(l.vrefKias) << QString("VAPP %1").arg(l.vappKias);
            QString needs = tl("needs %1").arg(l.planningDistanceFt);
            if (l.runwayAvailableFt > 0) needs += tl(" of %1").arg(l.runwayAvailableFt);
            parts << needs + " ft" + (l.tooLong() || l.overPlanning() ? tl(" - TOO SHORT") : "");
        }
    }
    if (b.runway.wind) {
        const WindComponents& w = *b.runway.wind;
        parts << QString("%1 %2 kt").arg(w.isTailwind() ? tl("tailwind") : tl("headwind")).arg(std::abs(w.headwindKts));
        if (w.crosswindKts >= 5) parts << tl("crosswind %1").arg(w.crosswindKts);
    }
    if (!b.betterRunway.isEmpty()) parts << tl("wind favours ") + b.betterRunway;
    if (parts.isEmpty()) return {};
    return b.runway.airportIcao + (b.runway.end ? " " + b.runway.end->ident : QString()) + tl(": ") + parts.join(", ");
}

} // namespace apron
