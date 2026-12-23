#pragma once

#include "domain/AviationCalc.h"
#include "domain/FlightTracking.h"
#include "domain/NavLog.h"

#include <optional>

namespace apron {

// The descent and the landing as they look from the aircraft now: its height, its weight and the weather of this moment.
struct ArrivalBrief {
    std::optional<double> descendInNm; // to the top of descent; 0 when it is there or behind; empty close to the field
    int descendInMin = 0;
    int descentFpm = 0;                // down to the field over what is left from there
    bool descending = false;
    RunwayPlan runway;                 // the planned one, else the one the wind favours
    QString betterRunway;              // the wind favours this one, the planned one has a tailwind
    int weightLbs = 0;                 // at the landing; 0 = not known
    std::optional<LandingResult> landing; // with an aircraft file
};

// `arrivalWeather`: the newest report of the arrival; without it the one of the briefing counts. Nothing on the ground
// and without a route.
std::optional<ArrivalBrief> arrivalBrief(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& plan,
                                         const RouteProgress& progress, const XPlaneAircraftState& state,
                                         const std::optional<StationWeather>& arrivalWeather);

QString describeDescent(const ArrivalBrief& brief); // "Descend in 34 NM (5 min), 1900 ft/min"; empty close to the field
QString describeLanding(const ArrivalBrief& brief); // "LFMN 04R: VREF 97, VAPP 104, needs 4410 of 9721 ft, headwind 7 kt"

} // namespace apron
