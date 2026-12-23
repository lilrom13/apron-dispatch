#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"

#include <QList>
#include <QTextDocument>
#include <memory>

namespace apron {

struct TripSheetLeg {
    Mission mission;
    MissionInputs inputs;
    MissionMetrics metrics;
};

// What the passengers get: when and where in local time, the aircraft, the crew and the service on board. Nothing of the
// dispatch, no weights and no document numbers.
std::unique_ptr<QTextDocument> createTripSheet(const QList<TripSheetLeg>& legs);

} // namespace apron
