#pragma once

#include "domain/AviationCalc.h"
#include "domain/FlightTracking.h"

#include <QStringList>

#include <optional>

namespace apron {

// The aircraft as it stands in the simulator against the plan, before the takeoff: place, fuel, weights, load and type,
// the most important first. Empty when all is as planned; nothing in the air or without a plan. `dep` and `planned` can
// be null.
std::optional<QStringList> departureProblems(const MissionMetrics& plan, const Airport* dep, const Aircraft* planned,
                                             const XPlaneAircraftState& state);

} // namespace apron
