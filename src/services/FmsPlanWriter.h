#pragma once

#include "domain/Models.h"

namespace apron {

struct FmsPlanFile {
    QString path;
    QString name;                 // to choose in the cockpit
    QStringList leftOutProcedures; // X-Plane does not know them
};

// Writes the route into X-Plane's folder of flight plans, over an earlier one of the same mission.
std::optional<FmsPlanFile> writeFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut);

} // namespace apron
