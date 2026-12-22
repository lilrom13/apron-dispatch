#pragma once

#include "AviationCalc.h"
#include "Models.h"

#include <QString>
#include <QStringList>

namespace apron {

// Little Navmap's route description for a mission, as its "-d" start option reads it: "LFML/31R MTL UN852 LFPO/06".
// The runways are those of the briefing: planned, from the flight plan, else the best one for the wind. The route
// between the airports is the mission's own; without one, Little Navmap calculates it. Empty without both airports.
QString littleNavmapRouteDescription(const Mission& mission, const Airport* dep, const Airport* arr,
                                     const MissionMetrics* metrics);

// The command line that opens it in Little Navmap (also in a Little Navmap that is already running).
QStringList littleNavmapArguments(const QString& routeDescription);

// Where Little Navmap is usually installed on this system; empty when not found there.
QString defaultLittleNavmapPath();

} // namespace apron
