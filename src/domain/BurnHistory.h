#pragma once

#include "AviationCalc.h"

#include <QList>
#include <QString>
#include <cstdlib>
#include <functional>
#include <optional>

namespace apron {

// One completed flight: the fuel of its plan and what was really burned, taxi not counted.
struct BurnSample {
    QString missionCode;
    int plannedLbs = 0;
    int burnedLbs = 0;
    int correctionPct = 0; // what would have made the plan right
};

// What the flights of one aircraft say about its fuel burn.
struct BurnHistory {
    static constexpr int kFlights = 10;   // the last ones count
    static constexpr int kFewest = 3;     // fewer say nothing
    static constexpr int kNotable = 5;    // percentage points from the correction in use
    static constexpr int kLowestPct = -30;
    static constexpr int kHighestPct = 60;

    QList<BurnSample> flights; // newest first
    int measuredPct = 0;       // the middle one, so that one strange flight does not count

    bool enough() const { return flights.size() >= kFewest; }
    bool differsFrom(int correctionPct) const { return enough() && std::abs(measuredPct - correctionPct) >= kNotable; }
};

using MetricsOf = std::function<const MissionMetrics*(const QString& missionId)>;
// Diversions, flights without both fuel figures and those with an impossible difference (refuelled on the way) are left out.
BurnHistory burnHistory(const QString& aircraftId, const QList<Mission>& missions, const MetricsOf& metricsOf);

// How much more (or less) one flight burned than its plan, taxi not counted, and what would have made the plan right.
// Nothing for the flights that burnHistory() leaves out.
std::optional<BurnSample> burnSample(const Mission& mission, const MissionMetrics* plan);

// "The last 6 flights burned 12 % more than the aircraft file says."; empty with too few flights.
QString describeBurn(const BurnHistory& history);

// All fuel figures of the file with the correction.
PerformanceTables withBurnCorrection(PerformanceTables tables, int correctionPct);

} // namespace apron
