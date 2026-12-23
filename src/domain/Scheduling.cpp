#include "Scheduling.h"

#include "PostFlight.h"

#include <QTimeZone>
#include <algorithm>

namespace apron {

namespace {

constexpr int kExpirySoonDays = 30;
constexpr int kCurrencyDays = 90;
constexpr int kCurrencyLandings = 3;
constexpr int kTurnaroundMin = 45;

QString pilotKey(const QString& name) { return name.trimmed().toLower(); }

// "VA-2612-003 (2026-12-15 08:30Z to 10:15Z)"
QString describe(const ScheduledFlight& f) {
    return QString("%1 (%2Z to %3)").arg(f.missionCode, f.from.toString("yyyy-MM-dd HH:mm"), formatUtcTimeOnly(f.to));
}

} // namespace

Schedule::Schedule(const AppData& data, const QHash<QString, QDateTime>& arrivals) {
    for (const Airport& a : data.airports) m_icao.insert(a.id, a.icao);
    for (const CrewMember& c : data.crew) {
        m_papers.insert(pilotKey(c.name), {QDate::fromString(c.licenceExpiry, Qt::ISODate), QDate::fromString(c.medicalExpiry, Qt::ISODate)});
    }
    for (const LogbookEntry& e : buildLogbook(data)) {
        m_landings[pilotKey(e.pilot)].append({QDate::fromString(e.dateUtc, Qt::ISODate), e.landings});
    }
    for (const Mission& m : data.missions) {
        const QDateTime from = parseUtcDateTime(m.departureDateTimeUtc);
        const QDateTime to = arrivals.value(m.id);
        if (m.status == MissionStatus::Cancelled || !from.isValid() || !to.isValid()) continue;
        m_flights.append({m.id, m.missionCode, m.aircraftId, m.departureAirportId, endAirportId(m), m.captainName.trimmed(),
                          m.firstOfficerName.trimmed(), m.status, from, to});
    }
    std::stable_sort(m_flights.begin(), m_flights.end(), [](const ScheduledFlight& a, const ScheduledFlight& b) { return a.from < b.from; });
}

QList<MissionAlert> Schedule::alertsFor(const Mission& mission, const QDateTime& arrival) const {
    QList<MissionAlert> out;
    const QDateTime from = parseUtcDateTime(mission.departureDateTimeUtc);
    if (!isActiveStatus(mission.status) || !from.isValid()) return out;
    if (arrival.isValid()) checkOtherFlights(mission, from, arrival, out);
    checkCrew(mission, from.date(), out);
    return out;
}

AircraftUse Schedule::usedBefore(const Mission& mission) const {
    AircraftUse use;
    const QDateTime from = parseUtcDateTime(mission.departureDateTimeUtc);
    if (mission.aircraftId.isEmpty() || !from.isValid()) return use;
    for (const ScheduledFlight& f : m_flights) {
        if (f.from >= from) break; // sorted by time
        if (f.aircraftId != mission.aircraftId || f.missionId == mission.id) continue;
        if (!isActiveStatus(f.status) || f.status == MissionStatus::Draft) continue;
        ++use.flights;
        use.minutes += static_cast<int>(f.from.secsTo(f.to) / 60);
    }
    return use;
}

void Schedule::checkOtherFlights(const Mission& mission, const QDateTime& from, const QDateTime& to, QList<MissionAlert>& out) const {
    const QString captain = mission.captainName.trimmed(), firstOfficer = mission.firstOfficerName.trimmed();
    const ScheduledFlight* before = nullptr; // the last flight of the aircraft before this one
    for (const ScheduledFlight& other : m_flights) {
        if (other.missionId == mission.id || other.status == MissionStatus::Draft) continue;
        const bool sameAircraft = !mission.aircraftId.isEmpty() && other.aircraftId == mission.aircraftId;
        if (!isActiveStatus(other.status) || other.from >= to || from >= other.to) {
            if (sameAircraft && other.from < from) before = &other; // sorted by time
            continue;
        }
        if (sameAircraft) out.append({AlertLevel::Danger, "AIRCRAFT DOUBLE BOOKED", QString("The aircraft also flies %1.").arg(describe(other))});
        for (const QString& name : {captain, firstOfficer}) {
            if (name.isEmpty()) continue;
            if (name.compare(other.captain, Qt::CaseInsensitive) == 0 || name.compare(other.firstOfficer, Qt::CaseInsensitive) == 0) {
                out.append({AlertLevel::Danger, "CREW DOUBLE BOOKED", QString("%1 also flies %2.").arg(name, describe(other))});
            }
        }
    }
    if (before && !before->arrivalAirportId.isEmpty() && !mission.departureAirportId.isEmpty() &&
        before->arrivalAirportId != mission.departureAirportId) {
        const auto icao = [this](const QString& id) { return m_icao.value(id, "another airport"); };
        out.append({AlertLevel::Warning, "AIRCRAFT NOT AT DEPARTURE",
                    QString("After %1 the aircraft is at %2, not at %3. Plan a positioning flight or another aircraft.")
                        .arg(before->missionCode, icao(before->arrivalAirportId), icao(mission.departureAirportId))});
    }
}

void Schedule::checkCrew(const Mission& mission, const QDate& day, QList<MissionAlert>& out) const {
    const auto checkExpiry = [&](const QString& name, const QString& what, const QDate& expires) {
        if (!expires.isValid()) return;
        const QString date = expires.toString(Qt::ISODate);
        if (expires < day) {
            out.append({AlertLevel::Danger, what.toUpper() + " EXPIRED",
                        QString("The %1 of %2 expires on %3, before this flight.").arg(what, name, date)});
        } else if (day.daysTo(expires) <= kExpirySoonDays) {
            out.append({AlertLevel::Info, what.toUpper() + " EXPIRES SOON", QString("The %1 of %2 expires on %3.").arg(what, name, date)});
        }
    };
    for (const QString& name : {mission.captainName.trimmed(), mission.firstOfficerName.trimmed()}) {
        if (name.isEmpty()) continue;
        const Papers papers = m_papers.value(pilotKey(name));
        checkExpiry(name, "licence", papers.licence);
        checkExpiry(name, "medical", papers.medical);

        // The logbook gives the landings of a flight to its captain, so nothing can be said about a first officer.
        if (pilotKey(name) != pilotKey(mission.captainName)) continue;
        const auto flown = m_landings.constFind(pilotKey(name));
        if (mission.passengers.isEmpty() || flown == m_landings.constEnd()) continue;
        int landings = 0;
        for (const Landings& l : *flown) {
            const qint64 age = l.day.daysTo(day);
            if (age >= 0 && age <= kCurrencyDays) landings += l.count;
        }
        if (landings < kCurrencyLandings) {
            out.append({AlertLevel::Info, "LANDING CURRENCY",
                        QString("%1 has %2 landing(s) in the logbook in the %3 days before this flight. %4 are usual for carrying passengers.")
                            .arg(name).arg(landings).arg(kCurrencyDays).arg(kCurrencyLandings)});
        }
    }
}

QStringList releaseConcerns(const Mission& mission, const MissionInputs& in, const MissionMetrics& m, const QDateTime& nowUtc) {
    QStringList out;
    if (mission.weather.stations.isEmpty()) {
        out << "The weather has not been fetched.";
    } else if (isWeatherStale(mission.weather, nowUtc)) {
        out << QString("The weather is old: fetched %1.").arg(weatherFetchShort(mission.weather, nowUtc).toLower());
    } else {
        for (const Airport* a : {in.dep, in.arr}) {
            const StationWeather* wx = a ? mission.weather.find(a->icao) : nullptr;
            if (a && (!wx || wx->metarRaw.isEmpty())) out << QString("There is no weather report for %1.").arg(a->icao);
        }
    }
    if (in.dep && !m.depRunway.hasRunwayData) out << QString("%1 has no runway data: length and wind are not checked.").arg(in.dep->icao);
    if (in.arr && !m.arrRunway.hasRunwayData) out << QString("%1 has no runway data: length and wind are not checked.").arg(in.arr->icao);
    return out;
}

Mission nextLegOf(const Mission& mission, const QDateTime& arrival) {
    Mission next;
    next.flightType = mission.flightType;
    next.departureAirportId = endAirportId(mission);
    if (!isDiverted(mission)) next.departureFbo = mission.arrivalFbo;
    next.aircraftId = mission.aircraftId;
    next.captainName = mission.captainName;
    next.firstOfficerName = mission.firstOfficerName;
    if (arrival.isValid()) {
        const qint64 ready = arrival.toSecsSinceEpoch() + kTurnaroundMin * 60;
        constexpr qint64 kStepSec = 300; // full five minutes
        next.departureDateTimeUtc =
            QDateTime::fromSecsSinceEpoch((ready + kStepSec - 1) / kStepSec * kStepSec, QTimeZone::utc()).toString("yyyy-MM-ddTHH:mm");
    }
    return next;
}

} // namespace apron
