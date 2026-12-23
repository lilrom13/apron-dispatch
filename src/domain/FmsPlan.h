#pragma once

#include "Models.h"

// The route as a flight plan of X-Plane ("1100 Version", for the folder Output/FMS plans), which its FMC and GPS units load.

namespace apron {

struct FmsPlanOptions {
    QString cycle; // "2112", of X-Plane's navigation data
    // Little Navmap names the procedures and leaves out their fixes; only for one that X-Plane has too
    bool withSid = false;
    bool withStar = false;
};

QString fmsPlanText(const ProposedRoute& route, const FmsPlanOptions& options); // empty without two points
QString fmsPlanName(const QString& missionCode); // without the ending, short enough for the FMC: "VA2612005"

// In a CIFP file of X-Plane ("SID:010,5,NOVA1A,RW04L,...")
bool hasProcedure(const QByteArray& cifp, const QByteArray& kind, const QString& name);
// "2112" from the second line of earth_nav.dat
QString navDataCycle(const QByteArray& header);

} // namespace apron
