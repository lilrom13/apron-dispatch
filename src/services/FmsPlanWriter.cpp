#include "FmsPlanWriter.h"
#include "XPlaneWeatherReader.h"
#include "domain/FmsPlan.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace apron {

namespace {
// Navigation data that the user has bought goes before X-Plane's own
QByteArray readNavData(const QString& xplane, const QString& file, qint64 maxBytes) {
    for (const char* folder : {"/Custom Data/", "/Resources/default data/"}) {
        QFile f(xplane + folder + file);
        if (f.open(QIODevice::ReadOnly)) return f.read(maxBytes);
    }
    return {};
}
} // namespace

std::optional<FmsPlanFile> writeFmsPlan(const Mission& mission, const QString& configuredXPlaneFolder, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<FmsPlanFile> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    const ProposedRoute& route = mission.proposedRoute;
    if (!route.hasRoute || route.waypoints.size() < 2) return fail("The mission has no route yet. Get one from Little Navmap or SimBrief in the second step of the mission form.");
    const QString xplane = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xplane.isEmpty()) return fail("X-Plane was not found. Choose its folder in File > Settings.");

    FmsPlanFile out;
    out.name = fmsPlanName(mission.missionCode);
    FmsPlanOptions options;
    options.cycle = navDataCycle(readNavData(xplane, "earth_nav.dat", 400));
    constexpr qint64 kLargestCifp = 20 * 1024 * 1024;
    // A SimBrief plan has the fixes of the procedures among its points
    if (!route.sourceFilePath.isEmpty()) {
        if (!route.sid.isEmpty()) {
            options.withSid = !route.departureRunway.isEmpty() &&
                              hasProcedure(readNavData(xplane, "CIFP/" + route.departureIdent.toUpper() + ".dat", kLargestCifp), "SID", route.sid);
            if (!options.withSid) out.leftOutProcedures << route.sid;
        }
        if (!route.star.isEmpty()) {
            options.withStar = hasProcedure(readNavData(xplane, "CIFP/" + route.destinationIdent.toUpper() + ".dat", kLargestCifp), "STAR", route.star);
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
