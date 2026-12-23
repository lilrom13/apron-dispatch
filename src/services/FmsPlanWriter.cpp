#include "FmsPlanWriter.h"
#include "NavDataFiles.h"
#include "XPlaneWeatherReader.h"
#include "domain/FmsPlan.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace apron {

std::optional<FmsPlanFile> writeFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<FmsPlanFile> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    const ProposedRoute& route = mission.proposedRoute;
    if (!route.hasRoute || route.waypoints.size() < 2) return fail("The mission has no route yet. Find one in the second step of the mission form.");
    const QString xplane = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xplane.isEmpty()) return fail("X-Plane was not found. Choose its folder in File > Settings.");

    FmsPlanFile out;
    out.name = fmsPlanName(mission.missionCode);
    FmsPlanOptions options;
    options.cycle = navDataCycle(readNavDataFile(xplane, "earth_nav.dat", 400));
    // A SimBrief plan has the fixes of the procedures among its points
    if (!route.sourceFilePath.isEmpty() || route.origin == kOwnRoute) {
        if (!route.sid.isEmpty()) {
            options.withSid = !route.departureRunway.isEmpty() &&
                              hasProcedure(readCifp(xplane, route.departureIdent), "SID", route.sid);
            if (!options.withSid) out.leftOutProcedures << route.sid;
        }
        if (!route.star.isEmpty()) {
            options.withStar = hasProcedure(readCifp(xplane, route.destinationIdent), "STAR", route.star);
            if (!options.withStar) out.leftOutProcedures << route.star;
        }
    }

    const QString folder = xplane + "/Output/FMS plans";
    if (!QDir().mkpath(folder)) return fail("The folder cannot be made: " + folder);
    out.path = folder + "/" + out.name + ".fms";
    QSaveFile file(out.path);
    if (!file.open(QIODevice::WriteOnly) || file.write(fmsPlanText(route, options).toLatin1()) < 0 || !file.commit()) {
        return fail(QString("%1 cannot be written: %2").arg(out.path, file.errorString()));
    }
    return out;
}

} // namespace apron
