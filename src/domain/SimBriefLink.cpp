#include "SimBriefLink.h"
#include "RunwayPlanning.h"
#include "Language.h"

#include <QLocale>
#include <QRegularExpression>
#include <QStringList>
#include <QUrlQuery>
#include <cmath>

namespace apron {

const QString kSimBriefDispatchUrl = "https://dispatch.simbrief.com/options/custom";

namespace {

// "LFML/31R SID1 MTL UN852 LFPO" -> "SID1 MTL UN852"; a route that is only DCT is no route.
QString routeBetween(const QString& route, const QString& orig, const QString& dest) {
    QStringList parts = routeWithoutAirports(route, orig, dest);
    if (parts.size() == 1 && parts.first() == "DCT") parts.clear();
    return parts.join(' ');
}

// SimBrief reads weights in thousands of the unit: 2,500 kg is "2.5".
QString thousands(int weight) {
    return QString::number(weight / 1000.0, 'f', 3).remove(QRegularExpression("\\.?0+$"));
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
    if (routeFitsAirports(plan, dep, arr)) {
        r.route = routeBetween(plan.routeString, r.orig, r.dest);
        r.cruiseAltFt = std::max(0, plan.cruisingAltFt);
    }
    r.origRwy = runwayNumber(mission.departureRunway);
    r.destRwy = runwayNumber(mission.arrivalRunway);
    r.pax = static_cast<int>(mission.passengers.size());
    if (metrics) {
        r.pax = metrics->paxCount;
        if (metrics->wb.available && metrics->wb.zeroFuel.weightLbs > 0) {
            r.zeroFuelLbs = metrics->wb.zeroFuel.weightLbs;
        } else {
            r.cargoKg = metrics->cargoWeightKg;
        }
    }
    r.captain = mission.captainName.trimmed();
    QString id = mission.id;
    r.staticId = "AD_" + id.replace(QRegularExpression("[^A-Za-z0-9_]"), "_");
    return r;
}

QUrl simBriefDispatchUrl(const SimBriefRequest& request, QString* error) {
    QStringList missing;
    if (request.orig.isEmpty()) missing << tl("departure airport");
    if (request.dest.isEmpty()) missing << tl("destination", "airport");
    if (request.type.isEmpty()) missing << tl("aircraft type");
    if (!missing.isEmpty()) {
        if (error) *error = tl("SimBrief needs the ") + missing.join(tl(" and the ")) + ".";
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
    const bool pounds = loadUnit() == LoadUnit::Pounds;
    if (request.zeroFuelLbs > 0) add("manualzfw", thousands(pounds ? request.zeroFuelLbs : lbsToKg(request.zeroFuelLbs)));
    else if (request.cargoKg > 0) add("cargo", thousands(shownLoad(request.cargoKg)));
    add("units", pounds ? "LBS" : "KGS");
    add("cpt", request.captain);
    add("static_id", request.staticId);

    QUrl url(kSimBriefDispatchUrl);
    url.setQuery(q);
    return url;
}

} // namespace apron
