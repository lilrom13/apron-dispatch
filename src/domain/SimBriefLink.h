#pragma once

#include "AviationCalc.h"
#include "Models.h"

#include <QString>
#include <QUrl>

namespace apron {

extern const QString kSimBriefDispatchUrl;

// What a SimBrief flight plan is made from. Empty fields are not sent, so SimBrief keeps its own choice.
struct SimBriefRequest {
    QString orig, dest, altn;      // ICAO codes
    QString type;                  // ICAO type
    QString reg;
    QString departureUtc;          // yyyy-MM-ddTHH:mm
    QString route;                 // without the airports; empty = SimBrief's recommended route
    int cruiseAltFt = 0;           // 0 = SimBrief's choice
    QString origRwy, destRwy;      // runway numbers only, never "AUTO"
    int pax = 0;
    double cargoKg = 0;            // not sent with zeroFuelLbs: SimBrief would ignore it
    int zeroFuelLbs = 0;           // 0 = SimBrief works it out
    QString captain;
    QString staticId;              // letters, digits and _ only
};

// The request for a mission: airports, aircraft, time, the route and level of its flight plan, the planned
// runways, passengers, and the zero-fuel weight of its weight and balance (else the cargo). `metrics` may be null.
SimBriefRequest simBriefRequestFor(const Mission& mission, const Airport* dep, const Airport* arr, const Airport* altn,
                                   const Aircraft* aircraft, const MissionMetrics* metrics);

// SimBrief's dispatch page with the request filled in; the pilot checks it and generates the plan there.
// Empty when the departure, the destination or the type is missing (`error` says which).
QUrl simBriefDispatchUrl(const SimBriefRequest& request, QString* error = nullptr);

} // namespace apron
