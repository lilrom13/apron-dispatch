#include "domain/DepartureCheck.h"

#include "domain/AircraftSpec.h"
#include "domain/Geo.h"
#include "Language.h"

#include <algorithm>
#include <cmath>

namespace apron {

namespace {
constexpr double kAtAirportNm = 5.0;

// The fuel gauge and the scales are never exact to the pound
int tolerance(int lbs, int least) {
    return std::max(least, lbs / 100);
}
} // namespace

std::optional<QStringList> departureProblems(const MissionMetrics& plan, const Airport* dep, const Aircraft* planned,
                                             const XPlaneAircraftState& state) {
    if (!state.valid || !state.onGround || state.simReplay) return std::nullopt;
    QStringList problems;
    if (dep && (dep->latitude != 0.0 || dep->longitude != 0.0)) {
        const double away = geo::greatCircleNm(state.latitude, state.longitude, dep->latitude, dep->longitude);
        if (away > kAtAirportNm) problems << tl("The aircraft is %1 NM away from %2.").arg(std::lround(away)).arg(dep->icao);
    }

    const int fuel = static_cast<int>(std::lround(state.fuelTotalLbs));
    const int gross = static_cast<int>(std::lround(state.grossWeightLbs));
    const FuelPlan& f = plan.fuel;
    const int taxi = f.available ? f.taxiFuelLbs : 0;
    if (f.available && f.totalRequiredLbs > 0) {
        const int needed = f.totalRequiredLbs - (state.engineRunning ? taxi : 0); // a part of it is gone on the way to the runway
        if (fuel < needed - tolerance(needed, 20)) problems << tl("Fuel %1: %2 less than planned.").arg(weightText(fuel)).arg(weightText(needed - fuel));
    }
    if (plan.wb.available && gross > 0) {
        const int takeoff = gross - (state.engineRunning ? 0 : taxi);
        const int over = takeoff - plan.wb.takeoff.limitLbs;
        const int overLanding = takeoff - (f.available ? f.tripFuelLbs : 0) - plan.wb.landing.limitLbs;
        if (plan.wb.takeoff.limitLbs > 0 && over > 0) problems << tl("%1 over the max takeoff weight.").arg(weightText(over));
        else if (plan.wb.landing.limitLbs > 0 && overLanding > 0) problems << tl("%1 over the max landing weight on arrival.").arg(weightText(overLanding));
        const int load = gross - fuel - plan.wb.zeroFuel.weightLbs;
        if (std::abs(load) > tolerance(plan.wb.zeroFuel.weightLbs, 60)) {
            problems << tl("Loaded %1 %2 than planned (without fuel).").arg(weightText(std::abs(load))).arg(load > 0 ? tl("more") : tl("less"));
        }
    }
    if (planned) problems << differencesFromSim(*planned, state.simAircraft);
    return problems;
}

} // namespace apron
