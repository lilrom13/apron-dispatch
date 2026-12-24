#include "FmsPlanWriter.h"
#include "NavDataFiles.h"
#include "XPlaneWeatherReader.h"
#include "domain/FmsPlan.h"
#include "domain/Language.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace apron {

std::optional<FmsPlanFile> buildFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut) {
    const ProposedRoute& route = mission.proposedRoute;
    if (!route.hasRoute || route.waypoints.size() < 2) {
        if (errorOut) *errorOut = tl("The mission has no route yet. Find one in the second step of the mission form.");
        return std::nullopt;
    }
    const QString xplane = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);

    FmsPlanFile out;
    out.name = fmsPlanName(mission.missionCode);
    FmsPlanOptions options;
    if (!xplane.isEmpty()) options.cycle = navDataCycle(readNavDataFile(xplane, "earth_nav.dat", 400));
    // A SimBrief plan has the fixes of the procedures among its points
    if (!route.sourceFilePath.isEmpty() || route.origin == kOwnRoute) {
        if (!route.sid.isEmpty()) {
            options.withSid = !xplane.isEmpty() && !route.departureRunway.isEmpty() &&
                              hasProcedure(readCifp(xplane, route.departureIdent), "SID", route.sid);
            if (!options.withSid) out.leftOutProcedures << route.sid;
        }
        if (!route.star.isEmpty()) {
            options.withStar = !xplane.isEmpty() && hasProcedure(readCifp(xplane, route.destinationIdent), "STAR", route.star);
            if (!options.withStar) out.leftOutProcedures << route.star;
        }
    }
    out.text = fmsPlanText(route, options);
    return out;
}

std::optional<FmsPlanFile> writeFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<FmsPlanFile> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    auto out = buildFmsPlan(mission, configuredXPlaneFolder, errorOut);
    if (!out) return out;
    const QString xplane = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xplane.isEmpty()) return fail(tl("X-Plane was not found. Choose its folder in File > Settings."));
    const QString folder = xplane + "/Output/FMS plans";
    if (!QDir().mkpath(folder)) return fail(tl("The folder cannot be made: ") + folder);
    out->path = folder + "/" + out->name + ".fms";
    QSaveFile file(out->path);
    if (!file.open(QIODevice::WriteOnly) || file.write(out->text.toLatin1()) < 0 || !file.commit()) {
        return fail(tl("%1 cannot be written: %2").arg(out->path, file.errorString()));
    }
    return out;
}

} // namespace apron
