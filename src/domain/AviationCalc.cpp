#include "AviationCalc.h"
#include "Geo.h"

#include <QCryptographicHash>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
constexpr double kNmToKm = 1.852;
constexpr double kKgToLbs = 2.20462;

} // namespace

// ---- Units & formatting -----------------------------------------------------------------

int calculateDistanceNm(const Airport& dep, const Airport& arr) {
    return static_cast<int>(std::lround(geo::greatCircleNm(dep.latitude, dep.longitude, arr.latitude, arr.longitude)));
}

bool routeFitsAirports(const ProposedRoute& route, const Airport* dep, const Airport* arr) {
    if (!route.hasRoute) return false;
    const auto fits = [&](const Airport* airport, const QString& ident, bool atTheStart) {
        constexpr double kSameAirportNm = 5.0;
        if (!airport || ident.compare(airport->icao, Qt::CaseInsensitive) == 0) return true;
        if (!route.waypoints.isEmpty()) {
            const RouteWaypoint& end = atTheStart ? route.waypoints.first() : route.waypoints.last();
            if (end.ident.compare(airport->icao, Qt::CaseInsensitive) == 0) return true;
            return geo::greatCircleNm(end.latitude, end.longitude, airport->latitude, airport->longitude) <= kSameAirportNm;
        }
        return ident.isEmpty();
    };
    return fits(dep, route.departureIdent, true) && fits(arr, route.destinationIdent, false);
}

int calculateInitialBearing(const Airport& dep, const Airport& arr) {
    const double brg = geo::initialBearingDeg(dep.latitude, dep.longitude, arr.latitude, arr.longitude);
    return static_cast<int>(std::lround(brg)) % 360;
}

int nmToKm(int nm) {
    return static_cast<int>(std::lround(nm * kNmToKm));
}

int kgToLbs(int kg) {
    return static_cast<int>(std::lround(kg * kKgToLbs));
}

int lbsToKg(int lbs) {
    return static_cast<int>(std::lround(lbs / kKgToLbs));
}

int estimateFlightMinutes(int distanceNm, int cruiseSpeedKts) {
    if (distanceNm <= 0) return 0;
    const int speed = std::max(cruiseSpeedKts, 60);
    const double cruiseMin = (static_cast<double>(distanceNm) / static_cast<double>(speed)) * 60.0;
    return static_cast<int>(std::lround(cruiseMin + 18.0));
}

QString formatDuration(int minutes) {
    if (minutes <= 0) return "0h 00m";
    const int hrs = minutes / 60;
    const int mins = minutes % 60;
    return QString("%1h %2m").arg(hrs).arg(mins, 2, 10, QChar('0'));
}

QString formatCoordinate(double value, bool isLatitude) {
    // Round to whole minutes first so 45.9999 becomes 46°00', not 45°60'.
    const long totalMinutes = std::lround(std::abs(value) * 60.0);
    const int deg = static_cast<int>(totalMinutes / 60);
    const int min = static_cast<int>(totalMinutes % 60);
    const QChar dir = isLatitude ? (value >= 0.0 ? 'N' : 'S') : (value >= 0.0 ? 'E' : 'W');
    const int width = isLatitude ? 2 : 3;
    return QString("%1°%2'%3")
        .arg(deg, width, 10, QChar('0'))
        .arg(min, 2, 10, QChar('0'))
        .arg(dir);
}

QDateTime parseUtcDateTime(const QString& isoStr) {
    const QString s = isoStr.trimmed();
    if (s.isEmpty()) return {};
    QDateTime dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid()) {
        dt = QDateTime::fromString(s, "yyyy-MM-ddTHH:mm");
    }
    if (!dt.isValid()) return {};
    if (dt.timeSpec() == Qt::LocalTime) {
        // No offset in the text: the app stores all times as UTC.
        dt.setTimeZone(QTimeZone::utc());
    } else {
        // "Z" or "+02:00": convert the instant instead of relabelling it.
        dt = dt.toUTC();
    }
    return dt;
}

QString formatUtcDateTime(const QString& isoStr) {
    const QDateTime dt = parseUtcDateTime(isoStr);
    if (!dt.isValid()) return isoStr.isEmpty() ? "TBD" : isoStr;
    return dt.toString("yyyy-MM-dd HH:mm") + "Z";
}

QString formatAgeMinutes(qint64 minutes) {
    if (minutes < 1) return "JUST NOW";
    if (minutes < 60) return QString("%1 MIN").arg(minutes);
    if (minutes < 48 * 60) {
        return QString("%1 H %2 MIN").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0'));
    }
    return QString("%1 DAYS").arg(minutes / (24 * 60));
}

QString formatAgeAgo(qint64 minutes) {
    return minutes < 1 ? formatAgeMinutes(minutes) : formatAgeMinutes(minutes) + " AGO";
}

std::optional<qint64> weatherAgeMinutes(const WeatherBriefing& wx, const QDateTime& nowUtc) {
    if (wx.stations.isEmpty()) return std::nullopt;
    const QDateTime fetched = parseUtcDateTime(wx.fetchedAtUtc);
    if (!fetched.isValid()) return std::nullopt;
    return std::max<qint64>(0, fetched.secsTo(nowUtc) / 60);
}

bool isWeatherStale(const WeatherBriefing& wx, const QDateTime& nowUtc) {
    const auto age = weatherAgeMinutes(wx, nowUtc);
    return age.has_value() && *age > kWeatherStaleMinutes;
}

QString weatherFetchStamp(const WeatherBriefing& wx, const QDateTime& nowUtc) {
    if (wx.stations.isEmpty()) return "NOT FETCHED";
    const auto age = weatherAgeMinutes(wx, nowUtc);
    if (!age.has_value()) return "FETCHED (TIME UNKNOWN)";
    return QString("FETCHED %1 (%2)").arg(formatUtcDateTime(wx.fetchedAtUtc), formatAgeAgo(*age)) +
           (wx.source.isEmpty() ? QString() : " FROM " + wx.source.toUpper());
}

QString weatherFetchShort(const WeatherBriefing& wx, const QDateTime& nowUtc) {
    if (wx.stations.isEmpty()) return "NOT FETCHED";
    const QDateTime fetched = parseUtcDateTime(wx.fetchedAtUtc);
    const auto age = weatherAgeMinutes(wx, nowUtc);
    if (!fetched.isValid() || !age.has_value()) return "FETCHED (TIME UNKNOWN)";
    const QDateTime f = fetched.toUTC();
    const QString when = f.date() == nowUtc.toUTC().date() ? f.toString("HH:mm") + "Z"
                                                           : f.toString("yyyy-MM-dd HH:mm") + "Z";
    return QString("%1, %2").arg(when, formatAgeAgo(*age)) + (wx.source.isEmpty() ? "" : " (X-PLANE)");
}

QString metarObservedLabel(const StationWeather& st) {
    const QDateTime obs = parseUtcDateTime(st.observedUtc);
    return obs.isValid() ? obs.toString("HH:mm") + "Z" : QString{};
}

QString formatUtcTimeOnly(const QDateTime& dt) {
    if (!dt.isValid()) return "--:--Z";
    return dt.toUTC().toString("HH:mm") + "Z";
}

QString formatWind(const StationWeather& wx) {
    const QString gust = wx.windGustKts.has_value() ? QString("G%1").arg(*wx.windGustKts, 2, 10, QChar('0')) : "";
    if (wx.windVariable) {
        return QString("VRB%1%2KT").arg(wx.windSpeedKts, 2, 10, QChar('0')).arg(gust);
    }
    if (!wx.windDirDegTrue.has_value()) return "N/A";
    if (wx.windSpeedKts == 0) return "CALM";
    return QString("%1/%2%3KT")
        .arg(*wx.windDirDegTrue, 3, 10, QChar('0'))
        .arg(wx.windSpeedKts, 2, 10, QChar('0'))
        .arg(gust);
}

QString formatWindComponents(const RunwayPlan& rwy) {
    if (!rwy.windKnown || !rwy.wind.has_value()) {
        if (rwy.windVariable) return QString("VARIABLE %1 KT").arg(rwy.windSpeedKts);
        return "N/A";
    }
    auto describe = [](const WindComponents& w) {
        const QString along = w.headwindKts >= 0 ? QString("HW %1").arg(w.headwindKts)
                                                 : QString("TW %1").arg(w.tailwindKts());
        const QString side = w.crosswindKts == 0 ? "" : (w.fromRight ? "R" : "L");
        return QString("%1 / XW %2%3").arg(along).arg(w.crosswindKts).arg(side);
    };
    QString s = describe(*rwy.wind);
    if (rwy.gustWind.has_value()) s += " (GUST " + describe(*rwy.gustWind) + ")";
    return s;
}

// ---- Runway & takeoff conditions -----------------------------------------------------------

QString RunwayPlan::label() const {
    if (end.has_value()) {
        return QString("%1 [%2]").arg(end->ident, toString(source));
    }
    if (availableFt > 0) return QString("LONGEST %1 FT").arg(availableFt);
    return "NO RUNWAY DATA";
}

QString TakeoffConditions::sourceLabel() const {
    if (tempFromMetar && qnhFromMetar) return "METAR";
    if (tempFromMetar) return "METAR OAT";
    if (qnhFromMetar) return "METAR QNH / ISA OAT";
    return "ISA";
}

int MissionMetrics::countAlerts(AlertLevel level) const {
    return static_cast<int>(std::count_if(alerts.begin(), alerts.end(),
                                          [level](const MissionAlert& a) { return a.level == level; }));
}

RunwayPlan planRunway(
    const Airport* airport,
    const QString& plannedIdent,
    const QString& flightPlanIdent,
    const StationWeather* weather,
    int preferMinLengthFt,
    bool forLanding
) {
    RunwayPlan p;
    if (!airport) return p;
    p.airportIcao = airport->icao;
    p.hasRunwayData = !runwayEnds(*airport).isEmpty();

    const RunwaySelection sel = selectRunway(*airport, plannedIdent, flightPlanIdent, weather,
                                             preferMinLengthFt, forLanding);
    p.end = sel.end;
    p.source = sel.source;
    if (p.end.has_value()) {
        p.availableFt = forLanding ? p.end->landingDistanceFt : p.end->lengthFt;
    } else {
        p.availableFt = longestRunwayFt(*airport).value_or(0);
    }

    if (weather) {
        p.windSpeedKts = weather->windSpeedKts;
        p.windVariable = weather->windVariable;
        if (weather->windDirDegTrue.has_value() && p.end.has_value()) {
            p.windKnown = true;
            p.wind = windComponents(p.end->headingTrue, *weather->windDirDegTrue, weather->windSpeedKts);
            if (weather->windGustKts.has_value()) {
                p.gustWind = windComponents(p.end->headingTrue, *weather->windDirDegTrue, *weather->windGustKts);
            }
        }
    }
    return p;
}

TakeoffConditions takeoffConditions(const Airport* dep, const RunwayPlan& rwy, const StationWeather* weather) {
    TakeoffConditions tc;
    // Highest of field and runway-end elevation (conservative).
    std::optional<int> elev;
    if (dep && dep->elevationFt.has_value()) elev = *dep->elevationFt;
    if (rwy.end.has_value() && rwy.end->elevationFt.has_value()) {
        elev = elev.has_value() ? std::max(*elev, *rwy.end->elevationFt) : *rwy.end->elevationFt;
    }
    tc.elevationFt = elev.value_or(0);

    if (weather && weather->qnhHpa.has_value() && *weather->qnhHpa > 800.0) {
        tc.qnhHpa = weather->qnhHpa;
        tc.qnhFromMetar = true;
        tc.pressureAltFt = static_cast<int>(std::lround(geo::pressureAltitudeFt(tc.elevationFt, *weather->qnhHpa)));
    } else {
        tc.pressureAltFt = tc.elevationFt;
    }

    if (weather && weather->tempC.has_value()) {
        tc.oatC = static_cast<int>(std::lround(*weather->tempC));
        tc.tempFromMetar = true;
    } else {
        tc.oatC = static_cast<int>(std::lround(geo::isaTempC(tc.pressureAltFt)));
    }
    return tc;
}

// ---- Mission metrics ------------------------------------------------------------------------

// ---- Sign-off & release fingerprint -----------------------------------------------------------

SignOffBlock signOffBlock(const Mission& mission, const QString& issuedUtc) {
    SignOffBlock b;
    b.isSigned = isSignedStatus(mission.status) || !mission.briefedAtUtc.isEmpty();
    b.dispatcher = mission.dispatcherName.isEmpty() ? "NOT RECORDED" : mission.dispatcherName;
    b.license = mission.dispatcherLicense.isEmpty() ? "NO LICENCE REF" : mission.dispatcherLicense;
    b.pic = !mission.picSignature.isEmpty()
        ? mission.picSignature
        : (mission.captainName.isEmpty() ? "NOT RECORDED" : mission.captainName);
    b.stampUtc = mission.briefedAtUtc.isEmpty() ? issuedUtc : mission.briefedAtUtc;
    b.releaseCode = mission.dispatchReleaseCode.isEmpty() ? "NOT ISSUED" : mission.dispatchReleaseCode;
    return b;
}

QString dispatchFingerprint(const Mission& m) {
    QStringList parts;
    parts << m.missionCode << m.flightType << m.departureAirportId << m.arrivalAirportId
          << m.alternateAirportId << m.aircraftId << m.departureDateTimeUtc
          << QString::number(m.estimatedFlightMinutes.value_or(0))
          << m.captainName.trimmed() << m.firstOfficerName.trimmed()
          << normalizeRunwayIdent(m.departureRunway) << normalizeRunwayIdent(m.arrivalRunway);
    for (const auto& p : m.passengers) {
        parts << QString("P|%1|%2|%3|%4|%5").arg(p.fullName.trimmed(), p.role)
                     .arg(p.weightKg).arg(p.baggageKg).arg(p.hasCarryOn ? 1 : 0);
    }
    const auto& pl = m.payload;
    parts << QString("L|%1|%2|%3|%4|%5").arg(pl.hasPayload ? 1 : 0).arg(pl.weightKg).arg(pl.baggageWeightKg)
                 .arg(pl.description.trimmed(), pl.specialHandling.trimmed());
    const auto& r = m.proposedRoute;
    parts << QString("R|%1|%2|%3|%4|%5|%6|%7").arg(r.hasRoute ? 1 : 0).arg(r.cruisingAltFt).arg(r.routeDistanceNm)
                 .arg(r.routeString, r.departureRunway, r.destinationRunway, r.flightRules);
    // Only when chosen, so that releases signed before these fields existed stay valid.
    if (!m.departureSurface.isEmpty() || !m.arrivalSurface.isEmpty()) {
        parts << QString("S|%1|%2").arg(m.departureSurface, m.arrivalSurface);
    }
    if (!m.takeoffFlaps.isEmpty() || !m.landingFlaps.isEmpty() || m.antiIce) {
        parts << QString("C|%1|%2|%3").arg(m.takeoffFlaps, m.landingFlaps).arg(m.antiIce ? 1 : 0);
    }
    if (m.extraFuelLbs > 0) parts << QString("X|%1").arg(m.extraFuelLbs);
    return QString::fromLatin1(
        QCryptographicHash::hash(parts.join('\x1f').toUtf8(), QCryptographicHash::Sha1).toHex());
}

// ---- Plain-text briefing -----------------------------------------------------------------------

QString tripPlace(const QList<TripLeg>& trip, const QString& missionId) {
    for (int i = 0; i < trip.size(); ++i) {
        if (trip[i].missionId == missionId) return QString("LEG %1 OF %2").arg(i + 1).arg(trip.size());
    }
    return {};
}

QString tripSummary(const QList<TripLeg>& trip) {
    if (trip.isEmpty()) return {};
    qint64 seconds = 0;
    for (const TripLeg& leg : trip) seconds += leg.from.secsTo(leg.to);
    const QDateTime end = trip.last().to;
    const bool sameDay = trip.first().from.date() == end.date();
    return QString("%1 legs, %2 of flight, %3Z to %4Z")
        .arg(trip.size()).arg(formatDuration(static_cast<int>(seconds / 60)), trip.first().from.toString("yyyy-MM-dd HH:mm"),
                              end.toString(sameDay ? "HH:mm" : "yyyy-MM-dd HH:mm"));
}

QString crewNameWithLicence(const QString& name, const QString& licence, const QString& ifUnnamed) {
    if (name.isEmpty()) return ifUnnamed;
    return licence.isEmpty() ? name : QString("%1 (LIC %2)").arg(name, licence);
}

} // namespace apron
