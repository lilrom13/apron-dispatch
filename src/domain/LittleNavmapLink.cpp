#include "LittleNavmapLink.h"
#include "RunwayPlanning.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace apron {

namespace {

QString runwayNumber(const QString& ident) {
    static const QRegularExpression number("^(0[1-9]|[12]\\d|3[0-6])[LCR]?$");
    const QString r = normalizeRunwayIdent(ident);
    return number.match(r).hasMatch() ? r : QString();
}

QString runwayFor(const QString& planned, const RunwayPlan* plan) {
    if (const QString r = runwayNumber(planned); !r.isEmpty()) return r;
    return plan && plan->end ? runwayNumber(plan->end->ident) : QString();
}

} // namespace

QString littleNavmapRouteDescription(const Mission& mission, const Airport* dep, const Airport* arr,
                                     const MissionMetrics* metrics) {
    if (!dep || !arr || dep->icao.trimmed().isEmpty() || arr->icao.trimmed().isEmpty()) return {};
    const QString from = dep->icao.trimmed().toUpper(), to = arr->icao.trimmed().toUpper();
    const QString depRwy = runwayFor(mission.departureRunway, metrics ? &metrics->depRunway : nullptr);
    const QString arrRwy = runwayFor(mission.arrivalRunway, metrics ? &metrics->arrRunway : nullptr);

    QStringList parts{depRwy.isEmpty() ? from : from + "/" + depRwy};
    if (mission.proposedRoute.hasRoute) {
        QStringList middle = mission.proposedRoute.routeString.toUpper().split(' ', Qt::SkipEmptyParts);
        if (!middle.isEmpty() && middle.first() == from) middle.removeFirst();
        if (!middle.isEmpty() && middle.last() == to) middle.removeLast();
        middle.removeAll("DCT");
        parts << middle;
    }
    parts << (arrRwy.isEmpty() ? to : to + "/" + arrRwy);
    return parts.join(' ');
}

QStringList littleNavmapArguments(const QString& routeDescription) {
    // --force: an open Little Navmap would first ask, maybe behind other windows, to save the plan it shows
    return {"--force", "--flight-plan-descr", routeDescription};
}

QString defaultLittleNavmapPath() {
#ifdef Q_OS_WIN
    for (const char* var : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"}) {
        const QString base = qEnvironmentVariable(var);
        if (base.isEmpty()) continue;
        const QString exe = QDir(base).filePath("Little Navmap/littlenavmap.exe");
        if (QFileInfo(exe).isExecutable()) return QDir::toNativeSeparators(exe);
    }
#endif
    return {};
}

} // namespace apron
