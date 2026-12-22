#include "SimBriefLink.h"
#include "RunwayPlanning.h"

#include <QLocale>
#include <QRegularExpression>
#include <QStringList>
#include <QUrlQuery>
#include <cmath>

namespace apron {

const QString kSimBriefDispatchUrl = "https://dispatch.simbrief.com/options/custom";

namespace {

constexpr double kKgPerLb = 0.45359237;

QString runwayNumber(const QString& ident) {
    static const QRegularExpression number("^(0[1-9]|[12]\\d|3[0-6])[LCR]?$");
    const QString r = normalizeRunwayIdent(ident);
    return number.match(r).hasMatch() ? r : QString();
}

// "LFML SID1 MTL UN852 LFPO" -> "SID1 MTL UN852"; a route that is only DCT is no route.
QString routeBetween(const QString& route, const QString& orig, const QString& dest) {
    QStringList parts = route.toUpper().split(' ', Qt::SkipEmptyParts);
    if (!parts.isEmpty() && parts.first() == orig) parts.removeFirst();
    if (!parts.isEmpty() && parts.last() == dest) parts.removeLast();
    if (parts.size() == 1 && parts.first() == "DCT") parts.clear();
    return parts.join(' ');
}

// SimBrief reads weights in thousands of the unit: 2,500 kg is "2.5".
QString thousands(int kg) {
    return QString::number(kg / 1000.0, 'f', 3).remove(QRegularExpression("\\.?0+$"));
}

} // namespace

SimBriefRequest simBriefRequestFor(const Mission& mission, const Airport* dep, const Airport* arr, const Airport* altn,
                                   const Aircraft* aircraft, const MissionMetrics* metrics) {
    SimBriefRequest r;
    if (dep) r.orig = dep->icao.trimmed().toUpper();
    if (arr) r.dest = arr->icao.trimmed().toUpper();
    if (altn) r.altn = altn->icao.trimmed().toUpper();
    if (aircraft) {
        r.type = aircraft->icaoType.trimmed().toUpper();
        r.reg = aircraft->tailNumber.trimmed().toUpper();
    }
    r.departureUtc = mission.departureDateTimeUtc;
    const ProposedRoute& plan = mission.proposedRoute;
    if (plan.hasRoute) {
        r.route = routeBetween(plan.routeString, r.orig, r.dest);
        r.cruiseAltFt = std::max(0, plan.cruisingAltFt);
    }
    r.origRwy = runwayNumber(mission.departureRunway);
    r.destRwy = runwayNumber(mission.arrivalRunway);
    r.pax = static_cast<int>(mission.passengers.size());
    if (metrics) {
        r.pax = metrics->paxCount;
        if (metrics->wb.available && metrics->wb.zeroFuel.weightLbs > 0) {
            r.zeroFuelKg = static_cast<int>(std::lround(metrics->wb.zeroFuel.weightLbs * kKgPerLb));
        } else {
            r.cargoKg = std::max(0, metrics->cargoWeightKg);
        }
    }
    r.captain = mission.captainName.trimmed();
    QString id = mission.id;
    r.staticId = "AD_" + id.replace(QRegularExpression("[^A-Za-z0-9_]"), "_");
    return r;
}

QUrl simBriefDispatchUrl(const SimBriefRequest& request, QString* error) {
    QStringList missing;
    if (request.orig.isEmpty()) missing << "departure airport";
    if (request.dest.isEmpty()) missing << "destination";
    if (request.type.isEmpty()) missing << "aircraft type";
    if (!missing.isEmpty()) {
        if (error) *error = "SimBrief needs the " + missing.join(" and the ") + ".";
        return {};
    }

    QUrlQuery q;
    const auto add = [&q](const char* key, const QString& value) {
        if (!value.isEmpty()) q.addQueryItem(QLatin1String(key), QString::fromLatin1(QUrl::toPercentEncoding(value)));
    };
    add("orig", request.orig);
    add("dest", request.dest);
    add("altn", request.altn);
    add("type", request.type);
    add("reg", request.reg);
    const QDateTime at = parseUtcDateTime(request.departureUtc);
    if (at.isValid()) {
        const QDateTime utc = at.toUTC();
        add("date", QLocale::c().toString(utc.date(), "ddMMMyy").toUpper());
        add("deph", QString::number(utc.time().hour()));
        add("depm", QString::number(utc.time().minute()));
    }
    add("route", request.route);
    if (request.cruiseAltFt > 0) add("fl", QString::number(request.cruiseAltFt));
    add("origrwy", request.origRwy);
    add("destrwy", request.destRwy);
    if (request.pax > 0) add("pax", QString::number(request.pax));
    if (request.zeroFuelKg > 0) add("manualzfw", thousands(request.zeroFuelKg));
    else if (request.cargoKg > 0) add("cargo", thousands(request.cargoKg));
    add("units", "KGS");
    add("cpt", request.captain);
    add("static_id", request.staticId);

    QUrl url(kSimBriefDispatchUrl);
    url.setQuery(q);
    return url;
}

} // namespace apron
