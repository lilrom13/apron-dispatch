#pragma once

#include "AviationCalc.h"
#include "Daylight.h"

#include <functional>

namespace apron {

// A mission worked out for one time of departure
struct DepartureChoice {
    QDateTime etdUtc;
    QDateTime etaUtc;
    bool planned = false;       // the time the mission has now
    LocalTimes departure;
    LocalTimes arrival;
    QStringList forecast;       // "LFPB VFR", from the TAF where it covers the time
    QList<MissionAlert> alerts; // dangers and warnings, without those that every time has
    int dangers = 0;
    int warnings = 0;
};

struct DepartureComparison {
    QList<DepartureChoice> choices;
    QStringList always; // the titles of the alerts that every time has
    int best = -1;      // the fewest dangers, then the fewest warnings, then the nearest to the planned time
};

// The planned time and those before and after it in steps
QList<QDateTime> departureTimesAround(const QDateTime& planned, int hoursBefore, int hoursAfter, int stepMin);
DepartureComparison compareDepartures(const Mission& mission, const Airport* dep, const Airport* arr, const QList<QDateTime>& times,
                                      const std::function<MissionMetrics(const Mission&)>& workOut);

} // namespace apron
