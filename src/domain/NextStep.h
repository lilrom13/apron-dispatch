#pragma once

#include "AviationCalc.h"

namespace apron {

// What a mission needs next on its way from a draft to the logbook.
struct NextStep {
    enum Action { Nothing, Edit, FetchWeather, ChangeStatus, PostFlight, Debrief };
    Action action = Nothing;
    MissionStatus status = MissionStatus::Draft; // for ChangeStatus
    QString text;   // "Attach a route: the fuel is for the straight line."
    QString button; // "Edit..."; empty without an action
};

NextStep nextStepOf(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics, const QDateTime& nowUtc);

} // namespace apron
