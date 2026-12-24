#include "SimBriefImport.h"
#include "domain/AppInfo.h"
#include "domain/AviationCalc.h"
#include "domain/Geo.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

namespace apron {

const QString kSimBriefUrl = "https://www.simbrief.com/api/xml.fetcher.php";

namespace {

// Empty fields arrive as {} or [], everything else as text.
QString text(const QJsonObject& o, const char* key) {
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isDouble() ? QString::number(v.toDouble(), 'f', 10) : v.toString().trimmed();
}

double number(const QJsonObject& o, const char* key) {
    const double v = text(o, key).toDouble();
    return std::isfinite(v) ? v : 0.0;
}

int whole(const QJsonObject& o, const char* key, double factor = 1.0) {
    return static_cast<int>(std::lround(std::clamp(number(o, key) * factor, -1e8, 1e8)));
}

// A single entry is an object, several are a list.
QJsonArray listOf(const QJsonValue& v) {
    if (v.isArray()) return v.toArray();
    return v.isObject() && !v.toObject().isEmpty() ? QJsonArray{v} : QJsonArray{};
}

bool readPosition(const QJsonObject& o, RouteWaypoint& wp) {
    wp.latitude = number(o, "pos_lat");
    wp.longitude = number(o, "pos_long");
    return std::abs(wp.latitude) <= 90.0 && std::abs(wp.longitude) <= 180.0 && (wp.latitude != 0.0 || wp.longitude != 0.0);
}

std::optional<RouteWaypoint> airport(const QJsonObject& o) {
    RouteWaypoint wp;
    wp.ident = text(o, "icao_code").toUpper();
    if (wp.ident.isEmpty()) return std::nullopt;
    wp.name = text(o, "name");
    wp.type = "AIRPORT";
    if (!readPosition(o, wp)) return std::nullopt;
    wp.altitudeFt = whole(o, "elevation");
    return wp;
}

QString waypointType(const QString& type) {
    if (type == "vor") return "VOR";
    if (type == "ndb") return "NDB";
    return type == "ltlg" ? "USER" : "WAYPOINT";
}

// The fixes between the airports, with the names of the procedures at both ends.
void readNavlog(const QJsonObject& root, ProposedRoute& route) {
    const QJsonValue navlog = root.value("navlog");
    const QJsonArray fixes = navlog.isArray() ? navlog.toArray() : listOf(navlog.toObject().value("fix"));
    bool enroute = false;
    for (const QJsonValue& v : fixes) {
        const QJsonObject f = v.toObject();
        const QString type = text(f, "type").toLower();
        RouteWaypoint wp;
        wp.ident = text(f, "ident").toUpper();
        // The calculated top of climb and descent are not points of the route.
        if (!readPosition(f, wp) || wp.ident.isEmpty() || wp.ident == "TOC" || wp.ident == "TOD" || type == "apt") continue;
        wp.name = text(f, "name");
        wp.type = waypointType(type);
        wp.altitudeFt = whole(f, "altitude_feet");
        const QString via = text(f, "via_airway").toUpper();
        if (text(f, "is_sid_star") == "1") {
            (enroute ? route.star : route.sid) = via;
        } else {
            enroute = true;
            if (via != "DCT") wp.airway = via;
        }
        route.waypoints << wp;
    }
}

// The NOTAMs of an airport: the whole one in its usual form when it is there, else its text with the times beside it.
void readNotices(const QJsonObject& airport, QList<NoticeOf>& out) {
    static const QRegularExpression kTags("<[^>]{0,200}>");
    const QString icao = text(airport, "icao_code").toUpper();
    for (const QJsonValue& v : listOf(airport.value("notam"))) {
        const QJsonObject o = v.toObject();
        const auto plain = [&](const char* key) { return text(o, key).replace("<br>", "\n").remove(kTags); };
        QString what = plain("notam_text");
        const QString raw = plain("notam_raw");
        if (const QList<NoticeOf> whole = parseNotams(raw); whole.size() == 1) {
            out << NoticeOf{icao, whole.first().notice};
            if (out.last().notice.number.isEmpty()) out.last().notice.number = text(o, "notam_id").toUpper();
            continue;
        }
        if (what.isEmpty()) what = raw;
        what = what.simplified().left(1000);
        if (what.isEmpty()) continue;
        AirportNotice n;
        n.number = text(o, "notam_id").toUpper();
        n.text = what;
        n.fromUtc = noticeTime(text(o, "date_effective"));
        n.untilUtc = noticeTime(text(o, "date_expire"));
        n.closes = closedBy(what);
        out << NoticeOf{icao, n};
    }
}

} // namespace

QString SimBriefPlan::summary() const {
    QStringList parts;
    if (enrouteMinutes > 0) parts << "ETE " + formatDuration(enrouteMinutes);
    const auto weight = [&](const char* name, int lbs) {
        if (lbs > 0) parts << QString("%1 %2 LB").arg(name).arg(lbs);
    };
    weight("TRIP", tripFuelLbs);
    weight("BLOCK", blockFuelLbs);
    weight("ZFW", zeroFuelLbs);
    weight("TOW", takeoffLbs);
    return QString("SIMBRIEF%1: %2").arg(flightNumber.isEmpty() ? QString() : " " + flightNumber, parts.isEmpty() ? tl("NO FIGURES") : parts.join(", "));
}

std::optional<SimBriefPlan> parseSimBriefPlan(const QByteArray& json, QString* error) {
    const auto fail = [error](const QString& why) -> std::optional<SimBriefPlan> {
        if (error) *error = why;
        return std::nullopt;
    };
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.isEmpty()) return fail(tl("The answer is not a SimBrief flight plan."));
    if (const QString status = text(root.value("fetch").toObject(), "status"); !status.isEmpty() && status.compare("Success", Qt::CaseInsensitive) != 0) {
        return fail("SimBrief: " + status.left(200));
    }

    const QJsonObject general = root.value("general").toObject(), origin = root.value("origin").toObject(),
                      destination = root.value("destination").toObject(), aircraft = root.value("aircraft").toObject(),
                      fuel = root.value("fuel").toObject(), weights = root.value("weights").toObject(), times = root.value("times").toObject();
    SimBriefPlan out;
    out.plan.departureAirport = airport(origin);
    out.plan.destinationAirport = airport(destination);
    if (!out.plan.departureAirport || !out.plan.destinationAirport) return fail(tl("The SimBrief flight plan has no departure or destination."));
    const QJsonArray alternates = listOf(root.value("alternate"));
    if (!alternates.isEmpty()) out.plan.alternateAirport = airport(alternates.first().toObject());

    for (const QJsonObject& end : {origin, destination, alternates.isEmpty() ? QJsonObject() : alternates.first().toObject()}) readNotices(end, out.notices);

    ProposedRoute& r = out.plan.route;
    r.hasRoute = true;
    r.origin = "SimBrief";
    r.cruisingAltFt = whole(general, "initial_altitude");
    r.departureIdent = out.plan.departureAirport->ident;
    r.departureRunway = text(origin, "plan_rwy").toUpper();
    r.destinationIdent = out.plan.destinationAirport->ident;
    r.destinationRunway = text(destination, "plan_rwy").toUpper();
    if (out.plan.alternateAirport) r.alternateIdent = out.plan.alternateAirport->ident;
    r.routeDistanceNm = whole(general, "route_distance");
    r.waypoints << *out.plan.departureAirport;
    readNavlog(root, r);
    r.waypoints << *out.plan.destinationAirport;
    if (r.routeDistanceNm <= 0) {
        double nm = 0.0;
        for (qsizetype i = 1; i < r.waypoints.size(); ++i) {
            const RouteWaypoint &a = r.waypoints[i - 1], &b = r.waypoints[i];
            nm += geo::greatCircleNm(a.latitude, a.longitude, b.latitude, b.longitude);
        }
        r.routeDistanceNm = static_cast<int>(std::lround(nm));
    }
    const QString route = text(general, "route").toUpper();
    r.routeString = QString("%1 %2 %3").arg(r.departureIdent, route.isEmpty() ? "DCT" : route, r.destinationIdent);

    const QString airline = text(general, "icao_airline");
    out.flightNumber = (airline + text(general, "flight_number")).toUpper();
    out.aircraftReg = text(aircraft, "reg").toUpper();
    out.aircraftIcaoType = text(aircraft, "icaocode").toUpper();
    if (const auto at = static_cast<qint64>(number(times, "sched_out")); at > 0 && at < 32503680000LL) {
        out.departureTimeUtc = QDateTime::fromSecsSinceEpoch(at, QTimeZone::utc()).toString("yyyy-MM-ddTHH:mm");
    }
    out.enrouteMinutes = whole(times, "est_time_enroute", 1.0 / 60.0);
    const double toLbs = text(root.value("params").toObject(), "units").startsWith("kg", Qt::CaseInsensitive) ? kLbsPerKg : 1.0;
    out.tripFuelLbs = whole(fuel, "enroute_burn", toLbs);
    out.blockFuelLbs = whole(fuel, "plan_ramp", toLbs);
    out.zeroFuelLbs = whole(weights, "est_zfw", toLbs);
    out.takeoffLbs = whole(weights, "est_tow", toLbs);
    return out;
}

SimBriefClient::SimBriefClient(QObject* parent, const QString& url) : QObject(parent), m_nam(new QNetworkAccessManager(this)), m_url(url) {}

void SimBriefClient::fetch(const QString& pilot, std::function<void(const std::optional<SimBriefPlan>&, const QString&)> done) {
    const QString who = pilot.trimmed();
    static const QRegularExpression kDigits("^\\d+$");
    QUrl url(m_url);
    QUrlQuery q;
    q.addQueryItem(kDigits.match(who).hasMatch() ? "userid" : "username", QString::fromLatin1(QUrl::toPercentEncoding(who)));
    q.addQueryItem("json", "1");
    url.setQuery(q);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    request.setTransferTimeout(20000);
    QNetworkReply* reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done]() {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        QString error;
        const auto plan = parseSimBriefPlan(body, &error);
        if (plan) return done(plan, {});
        // An unknown pilot is answered with status 400 and a short XML or JSON text.
        static const QRegularExpression kStatus("<status>([^<]{1,200})</status>");
        if (const auto m = kStatus.match(QString::fromUtf8(body.left(4000))); m.hasMatch()) error = "SimBrief: " + m.captured(1);
        else if (reply->error() != QNetworkReply::NoError && !error.startsWith("SimBrief: ")) error = tl("SimBrief did not answer: ") + reply->errorString();
        done(std::nullopt, error);
    });
}

} // namespace apron
