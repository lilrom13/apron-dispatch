#pragma once

#include "domain/Models.h"

namespace apron {

struct FmsPlanFile {
    QString path;                 // empty when only built
    QString text;
    QString name;                 // to choose in the cockpit
    QStringList leftOutProcedures; // X-Plane does not know them
};

// The route of the mission, with the procedures that X-Plane knows. It also works without the X-Plane folder, then without them.
std::optional<FmsPlanFile> buildFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut);
// Writes the route into X-Plane's folder of flight plans, over an earlier one of the same mission.
std::optional<FmsPlanFile> writeFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut);

} // namespace apron
