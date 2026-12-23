#include "Scheduling.h"

#include "Daylight.h"
#include "Debrief.h"
#include "PostFlight.h"

#include <QSet>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

constexpr int kExpirySoonDays = 30;
constexpr int kCurrencyDays = 90;
constexpr int kCurrencyLandings = 3;
constexpr int kReportMin = 60;   // on duty before the first flight
constexpr int kDebriefMin = 30;  // and after the last
constexpr int kFlightHoursDays = 28;

QString pilotKey(const QString& name) { return name.trimmed().toLower(); }

// "VA-2612-003 (2026-12-15 08:30Z to 10:15Z)"
QString describe(const ScheduledFlight& f) {
    return QString("%1 (%2Z to %3)").arg(f.missionCode, f.from.toString("yyyy-MM-dd HH:mm"), formatUtcTimeOnly(f.to));
}

} // namespace

Schedule::Schedule(const AppData& data, const QHash<QString, QDateTime>& arrivals)
    : m_limits(data.settings.crewLimits), m_minTurnaroundMin(data.settings.minTurnaroundMin) {
    for (const Airport& a : data.airports) {
        m_icao.insert(a.id, a.icao);
        m_positions.insert(a.id, {a.latitude, a.longitude});
    }
    for (const CrewMember& c : data.crew) {
        m_papers.insert(pilotKey(c.name), {QDate::fromString(c.licenceExpiry, Qt::ISODate), QDate::fromString(c.medicalExpiry, Qt::ISODate)});
    }
    for (const LogbookEntry& e : buildLogbook(data)) {
        m_landings[pilotKey(e.pilot)].append({QDate::fromString(e.dateUtc, Qt::ISODate), e.landings, e.nightLandings});
    }
    for (const Mission& m : data.missions) {
        const QDateTime from = parseUtcDateTime(m.departureDateTimeUtc);
        const QDateTime to = arrivals.value(m.id);
        if (m.status == MissionStatus::Cancelled || !from.isValid() || !to.isValid()) continue;
        // A late arrival counts; a flight that was flown on another day or at another time of it does not
        const QDateTime flown = m.postFlight.recorded ? parseUtcDateTime(m.postFlight.onBlockUtc) : QDateTime();
        const bool sameTime = flown.isValid() && std::abs(to.secsTo(flown)) < 3 * 3600;
        m_flights.append({m.id, m.missionCode, m.aircraftId, m.departureAirportId, endAirportId(m), m.captainName.trimmed(),
                          m.firstOfficerName.trimmed(), m.status, from, to, tripKey(m), sameTime ? flown : to});
    }
    for (const Mission& m : data.missions) {
        if (m.status == MissionStatus::Cancelled || m.status == MissionStatus::Draft) continue;
        const PostFlightRecord& r = m.postFlight;
        const Flown f{m.id, parseUtcDateTime(r.recorded ? r.offBlockUtc : m.departureDateTimeUtc), r.recorded ? parseUtcDateTime(r.onBlockUtc) : arrivals.value(m.id),
                      m.missionCode, endAirportId(m), r.recorded || m.status == MissionStatus::InFlight || m.status == MissionStatus::Completed, m.status == MissionStatus::InFlight};
        if (!f.from.isValid() || !f.to.isValid()) continue;
        const auto flownBy = [&](const QString& actual, const QString& planned) { return pilotKey(r.recorded && !actual.trimmed().isEmpty() ? actual : planned); };
        for (const QString& pilot : QSet<QString>{flownBy(r.actualPic, m.captainName), flownBy(r.actualSic, m.firstOfficerName)}) {
            if (!pilot.isEmpty()) m_flown[pilot].append(f);
        }
    }
    for (QList<Flown>& list : m_flown) {
        std::stable_sort(list.begin(), list.end(), [](const Flown& a, const Flown& b) { return a.from < b.from; });
    }
    std::stable_sort(m_flights.begin(), m_flights.end(), [](const ScheduledFlight& a, const ScheduledFlight& b) { return a.from < b.from; });
}

QList<MissionAlert> Schedule::alertsFor(const Mission& mission, const QDateTime& arrival) const {
    QList<MissionAlert> out;
    const QDateTime from = parseUtcDateTime(mission.departureDateTimeUtc);
    if (!isActiveStatus(mission.status) || !from.isValid()) return out;
    if (arrival.isValid()) checkOtherFlights(mission, from, arrival, out);
    if (arrival.isValid()) checkDuty(mission, from, arrival, out);
    checkCrew(mission, from.date(), arrival, out);
    return out;
}

PilotStatus Schedule::pilotStatus(const QString& pilot, const QDateTime& now) const {
    PilotStatus s;
    const QString key = pilotKey(pilot);
    const QDate today = now.toUTC().date();
    const auto minutesSince = [&](const Flown& f, const QDateTime& since) {
        return f.to <= since || f.from >= now ? 0 : static_cast<int>(std::max(f.from, since).secsTo(std::min(f.to, now)) / 60);
    };
    for (const Flown& f : m_flown.value(key)) { // by departure time
        if (!f.begun) {
            if (!s.nextFrom.isValid() && f.from > now.addDays(-1)) { // a little late is still to come
                s.nextCode = f.missionCode;
                s.nextFrom = f.from;
            }
            continue;
        }
        s.minutes7Days += minutesSince(f, now.addDays(-7));
        s.minutes28Days += minutesSince(f, now.addDays(-kFlightHoursDays));
        if (s.lastEnd.isValid() && f.to < s.lastEnd) continue;
        s.lastCode = f.missionCode;
        s.lastIcao = m_icao.value(f.endAirportId);
        s.lastEnd = f.to;
        s.inFlight = f.inTheAir;
    }
    if (s.lastEnd.isValid()) s.restedFrom = s.lastEnd.addSecs((kDebriefMin + m_limits.minRestHours * 60 + kReportMin) * 60);

    QList<Landings> landings = m_landings.value(key);
    std::sort(landings.begin(), landings.end(), [](const Landings& a, const Landings& b) { return a.day > b.day; });
    for (const Landings& l : landings) {
        const qint64 age = l.day.daysTo(today);
        if (!l.day.isValid() || age < 0 || age > kCurrencyDays) continue;
        s.landings += l.count;
        s.nightLandings += l.atNight;
        if (!s.currentUntil.isValid() && s.landings >= kCurrencyLandings) s.currentUntil = l.day.addDays(kCurrencyDays);
    }

    const Papers papers = m_papers.value(key);
    s.licence = papers.licence;
    s.medical = papers.medical;
    for (const auto& [what, expires] : {std::pair<const char*, QDate>{"licence", papers.licence}, {"medical", papers.medical}}) {
        if (!expires.isValid()) continue;
        if (expires < today) {
            s.grounded = true;
            s.attention << QString("the %1 has expired").arg(what);
        } else if (today.daysTo(expires) <= kExpirySoonDays) {
            s.attention << QString("the %1 expires in %2 day(s)").arg(what).arg(today.daysTo(expires));
        }
    }
    if (m_limits.maxFlightHours28Days > 0 && s.minutes28Days > m_limits.maxFlightHours28Days * 54) {
        s.attention << QString(s.minutes28Days > m_limits.maxFlightHours28Days * 60 ? "over the flight hours of %1 days" : "near the flight hours of %1 days").arg(kFlightHoursDays);
    }
    // The logbook gives the landings to the captain: nothing can be said of somebody who never was one
    const bool lands = std::any_of(landings.cbegin(), landings.cend(), [](const Landings& l) { return l.count > 0; });
    if (lands && !s.currentUntil.isValid()) s.attention << QString("fewer than %1 landings in %2 days").arg(kCurrencyLandings).arg(kCurrencyDays);
    return s;
}

QList<TripLeg> Schedule::tripOf(const Mission& mission) const {
    QList<TripLeg> legs;
    const QString key = tripKey(mission);
    if (key.isEmpty()) return legs;
    const auto icao = [this](const QString& id) { return m_icao.value(id, "----"); };
    for (const ScheduledFlight& f : m_flights) {
        if (f.tripKey == key) legs.append({f.missionId, f.missionCode, icao(f.departureAirportId), icao(f.arrivalAirportId), f.from, f.to});
    }
    if (legs.size() < 2) legs.clear();
    return legs;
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

const ScheduledFlight* Schedule::nextOf(const Mission& mission) const {
    const QDateTime from = parseUtcDateTime(mission.departureDateTimeUtc);
    if (mission.aircraftId.isEmpty() || !from.isValid()) return nullptr;
    for (const ScheduledFlight& f : m_flights) { // sorted by time
        if (f.from > from && f.aircraftId == mission.aircraftId && f.missionId != mission.id && isActiveStatus(f.status) &&
            f.status != MissionStatus::Draft && f.status != MissionStatus::InFlight) return &f;
    }
    return nullptr;
}

std::optional<Schedule::ArrivalOutlook> Schedule::arrivalOutlook(const Mission& mission, const QDateTime& landing) const {
    const auto own = std::find_if(m_flights.cbegin(), m_flights.cend(), [&](const ScheduledFlight& f) { return f.missionId == mission.id; });
    if (own == m_flights.cend() || !landing.isValid()) return std::nullopt;
    ArrivalOutlook out;
    out.delayMin = static_cast<int>(std::lround(own->to.secsTo(landing) / 60.0));
    if (std::abs(out.delayMin) > Debrief::kSameFlightMinutes) return std::nullopt;
    const ScheduledFlight* next = nextOf(mission);
    if (!next || next->from > landing.addDays(1)) return out;
    const int ground = static_cast<int>(landing.secsTo(next->from) / 60);
    out.nextIsLate = ground < m_minTurnaroundMin || ground < 0;
    out.next = QString("%1 leaves at %2: ").arg(next->missionCode, formatUtcTimeOnly(next->from));
    if (ground < 0) out.next += QString("%1 before this one lands").arg(formatDuration(-ground));
    else out.next += formatDuration(ground) + " on the ground" + (out.nextIsLate ? QString(", the airline plans %1 min").arg(m_minTurnaroundMin) : QString());
    return out;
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
    if (before && m_minTurnaroundMin > 0) {
        const qint64 minutes = before->onBlock.secsTo(from) / 60;
        if (minutes < m_minTurnaroundMin) {
            const QString when = QString("%1 arrives at %2").arg(before->missionCode, formatUtcTimeOnly(before->onBlock));
            out.append({AlertLevel::Warning, "SHORT TURNAROUND",
                        minutes < 0 ? QString("%1, after this flight is to leave. Move it by %2 minutes or more.").arg(when).arg(m_minTurnaroundMin - minutes)
                                    : QString("%1: %2 minutes on the ground, the airline plans %3.").arg(when).arg(minutes).arg(m_minTurnaroundMin)});
        }
    }
}

void Schedule::checkDuty(const Mission& mission, const QDateTime& from, const QDateTime& to, QList<MissionAlert>& out) const {
    QStringList names;
    for (const QString& name : {mission.captainName.trimmed(), mission.firstOfficerName.trimmed()}) {
        if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive)) names << name;
    }
    // One alert for both pilots when it says the same of them
    struct Finding { QString title, one, both, rest; QStringList names; };
    QList<Finding> findings;
    const auto found = [&findings](const QString& name, const QString& title, const QString& one, const QString& both, const QString& rest) {
        for (Finding& f : findings) {
            if (f.title == title && f.rest == rest) { f.names << name; return; }
        }
        findings.append({title, one, both, rest, {name}});
    };
    for (const QString& name : names) {
        const QList<Flown> flown = m_flown.value(pilotKey(name));
        // Flights without a full rest between them are one duty
        QDateTime first = from;
        int flights = 1;
        for (auto it = flown.crbegin(); it != flown.crend(); ++it) {
            if (it->missionId == mission.id || it->from >= from) continue;
            if (it->to.addSecs((kDebriefMin + m_limits.minRestHours * 60 + kReportMin) * 60) <= first) break;
            first = it->from;
            ++flights;
        }
        const QDateTime begin = first.addSecs(-kReportMin * 60), end = to.addSecs(kDebriefMin * 60);
        const int duty = static_cast<int>(begin.secsTo(end) / 60);
        if (m_limits.maxDutyHours > 0 && duty > m_limits.maxDutyHours * 60) {
            const QString rest = flights > 1 ? QString(" over %1 flights without %2 h of rest in between").arg(flights).arg(m_limits.minRestHours) : QString();
            found(name, "CREW DUTY TOO LONG", "is", "are",
                  QString("on duty from %1Z to %2Z, %3%4. The limit is %5 h.")
                      .arg(begin.toString("yyyy-MM-dd HH:mm"), end.toString("yyyy-MM-dd HH:mm"), formatDuration(duty), rest)
                      .arg(m_limits.maxDutyHours));
        }
        qint64 seconds = from.secsTo(to);
        const QDateTime since = to.addDays(-kFlightHoursDays);
        for (const Flown& f : flown) {
            if (f.missionId != mission.id && f.from < from && f.to > since) seconds += std::max(f.from, since).secsTo(f.to);
        }
        if (m_limits.maxFlightHours28Days > 0 && seconds > m_limits.maxFlightHours28Days * 3600LL) {
            found(name, "CREW FLIGHT HOURS", "has", "have",
                  QString("%1 of flight in the %2 days up to the end of this flight. The limit is %3 h.")
                      .arg(formatDuration(static_cast<int>(seconds / 60))).arg(kFlightHoursDays).arg(m_limits.maxFlightHours28Days));
        }
    }
    for (const Finding& f : findings) {
        out.append({AlertLevel::Warning, f.title, f.names.join(" and ") + " " + (f.names.size() > 1 ? f.both : f.one) + " " + f.rest});
    }
}

void Schedule::checkCrew(const Mission& mission, const QDate& day, const QDateTime& arrival, QList<MissionAlert>& out) const {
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
        int landings = 0, atNight = 0;
        for (const Landings& l : *flown) {
            const qint64 age = l.day.daysTo(day);
            if (age < 0 || age > kCurrencyDays) continue;
            landings += l.count;
            atNight += l.atNight;
        }
        const auto to = m_positions.constFind(mission.arrivalAirportId);
        if (atNight == 0 && to != m_positions.constEnd() && isNight(to->first, to->second, arrival)) {
            out.append({AlertLevel::Info, "NIGHT CURRENCY",
                        QString("This flight lands at night, and %1 has no night landing in the logbook in the %2 days before.").arg(name).arg(kCurrencyDays)});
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

Mission nextLegOf(const Mission& mission, const QDateTime& arrival, int turnaroundMin) {
    Mission next;
    next.tripId = tripKey(mission);
    next.flightType = mission.flightType;
    next.departureAirportId = endAirportId(mission);
    if (!isDiverted(mission)) next.departureFbo = mission.arrivalFbo;
    next.aircraftId = mission.aircraftId;
    next.captainName = mission.captainName;
    next.firstOfficerName = mission.firstOfficerName;
    if (arrival.isValid()) {
        const qint64 ready = arrival.toSecsSinceEpoch() + turnaroundMin * 60;
        constexpr qint64 kStepSec = 300; // full five minutes
        next.departureDateTimeUtc =
            QDateTime::fromSecsSinceEpoch((ready + kStepSec - 1) / kStepSec * kStepSec, QTimeZone::utc()).toString("yyyy-MM-ddTHH:mm");
    }
    return next;
}

FuelInTanks fuelInTanksBefore(const QList<Mission>& missions, const Mission& mission) {
    if (mission.aircraftId.isEmpty() || mission.postFlight.recorded || !isActiveStatus(mission.status)) return {};
    const Mission* last = nullptr;
    for (const Mission& m : missions) { // the times are ISO texts, so they sort as they are
        if (m.id == mission.id || m.aircraftId != mission.aircraftId || m.status == MissionStatus::Cancelled ||
            m.departureDateTimeUtc >= mission.departureDateTimeUtc) continue;
        if (!last || m.departureDateTimeUtc > last->departureDateTimeUtc) last = &m;
    }
    if (!last || !last->postFlight.recorded || last->postFlight.fuelInLbs <= 0) return {};
    return {last->postFlight.fuelInLbs, last->missionCode};
}

QStringList knownTerminals(const QList<Mission>& missions, const QString& airportId) {
    QHash<QString, std::pair<int, QString>> used; // by the name in lower case
    const auto count = [&](const QString& name) {
        if (const QString clean = name.simplified(); !clean.isEmpty()) {
            auto& entry = used[clean.toLower()];
            ++entry.first;
            entry.second = clean;
        }
    };
    if (airportId.isEmpty()) return {};
    for (const Mission& m : missions) {
        if (m.departureAirportId == airportId) count(m.departureFbo);
        if (m.arrivalAirportId == airportId) count(m.arrivalFbo);
    }
    QList<std::pair<int, QString>> list = used.values();
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    QStringList out;
    for (const auto& entry : list) out << entry.second;
    return out;
}

} // namespace apron
