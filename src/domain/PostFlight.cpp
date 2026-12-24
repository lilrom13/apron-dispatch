#include "PostFlight.h"
#include "Daylight.h"
#include "AviationCalc.h"
#include "Language.h"

#include <QHash>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

std::optional<int> minutesBetween(const QString& startUtc, const QString& endUtc) {
    if (startUtc.trimmed().isEmpty() || endUtc.trimmed().isEmpty()) return std::nullopt;
    const QDateTime a = parseUtcDateTime(startUtc);
    const QDateTime b = parseUtcDateTime(endUtc);
    if (!a.isValid() || !b.isValid()) return std::nullopt;
    const qint64 mins = a.secsTo(b) / 60;
    if (mins < 0 || mins > 24 * 60) return std::nullopt;
    return static_cast<int>(mins);
}

} // namespace

std::optional<int> blockMinutes(const PostFlightRecord& rec) {
    return minutesBetween(rec.offBlockUtc, rec.onBlockUtc);
}

std::optional<int> airborneMinutes(const PostFlightRecord& rec) {
    return minutesBetween(rec.takeoffUtc, rec.landingUtc);
}

int fuelUsedLbs(const PostFlightRecord& rec) {
    return std::max(0, rec.fuelOutLbs - rec.fuelInLbs);
}

bool isDiverted(const Mission& m) {
    return m.postFlight.recorded && !m.postFlight.landedAirportId.isEmpty() && m.postFlight.landedAirportId != m.arrivalAirportId;
}

const QString& endAirportId(const Mission& m) { return isDiverted(m) ? m.postFlight.landedAirportId : m.arrivalAirportId; }

QStringList validatePostFlight(const PostFlightRecord& rec) {
    QStringList errors;
    const QList<std::pair<QString, QString>> times = {
        {tl("Off-block", "moment"), rec.offBlockUtc},
        {tl("Takeoff", "moment"), rec.takeoffUtc},
        {tl("Landing", "moment"), rec.landingUtc},
        {tl("On-block", "moment"), rec.onBlockUtc},
    };
    QDateTime prev;
    QString prevName;
    for (const auto& [name, text] : times) {
        const QDateTime t = parseUtcDateTime(text);
        if (!t.isValid()) {
            errors << tl("%1 time is missing or invalid.").arg(name);
            continue;
        }
        if (prev.isValid() && t < prev) {
            errors << tl("%1 time is before %2 time.").arg(name, prevName.toLower());
        }
        prev = t;
        prevName = name;
    }
    if (errors.isEmpty()) {
        if (auto b = blockMinutes(rec); !b.has_value()) {
            errors << tl("Block time is longer than 24 hours.");
        }
    }
    if (rec.fuelInLbs > rec.fuelOutLbs) errors << tl("Fuel remaining at on-block exceeds fuel at off-block.");
    if (rec.landings < 1) errors << tl("At least one landing must be logged.");
    if (rec.actualPic.trimmed().isEmpty()) errors << tl("Pilot in command is required.");
    return errors;
}

// ---- Logbook ------------------------------------------------------------------------

QList<LogbookEntry> buildLogbook(const AppData& data) {
    QHash<QString, const Airport*> airports;
    for (const auto& a : data.airports) airports.insert(a.id, &a);
    QHash<QString, const Aircraft*> fleet;
    for (const auto& ac : data.aircraft) fleet.insert(ac.id, &ac);

    QList<LogbookEntry> out;
    for (const auto& m : data.missions) {
        if (m.status != MissionStatus::Completed || !m.postFlight.recorded) continue;
        const auto block = blockMinutes(m.postFlight);
        const auto air = airborneMinutes(m.postFlight);
        if (!block.has_value()) continue;

        LogbookEntry base;
        base.missionId = m.id;
        base.missionCode = m.missionCode;
        base.offBlockUtc = parseUtcDateTime(m.postFlight.offBlockUtc);
        base.dateUtc = base.offBlockUtc.date().toString(Qt::ISODate);
        const auto icao = [&airports](const QString& id) { return airports.value(id) ? airports.value(id)->icao : QStringLiteral("????"); };
        base.departureIcao = icao(m.departureAirportId);
        base.arrivalIcao = icao(endAirportId(m));
        if (isDiverted(m)) base.plannedArrivalIcao = icao(m.arrivalAirportId);
        if (const Aircraft* ac = fleet.value(m.aircraftId)) {
            base.aircraftTail = ac->tailNumber;
            base.aircraftType = ac->icaoType.isEmpty() ? ac->model : ac->icaoType;
        }
        base.blockMinutes = *block;
        base.airborneMinutes = air.value_or(0);
        const QDateTime onBlock = parseUtcDateTime(m.postFlight.onBlockUtc), landing = parseUtcDateTime(m.postFlight.landingUtc);
        const Airport *from = airports.value(m.departureAirportId), *to = airports.value(endAirportId(m));
        if (from && to) base.nightMinutes = nightMinutes(*from, *to, base.offBlockUtc, onBlock);
        const bool landedAtNight = to && isNight(to->latitude, to->longitude, landing.isValid() ? landing : onBlock);

        const QString pic = m.postFlight.actualPic.trimmed().isEmpty() ? m.captainName.trimmed()
                                                                       : m.postFlight.actualPic.trimmed();
        const QString sic = m.postFlight.actualSic.trimmed();
        if (!pic.isEmpty()) {
            LogbookEntry e = base;
            e.pilot = pic;
            e.role = "PIC";
            e.landings = m.postFlight.landings;
            e.nightLandings = landedAtNight ? e.landings : 0;
            out.append(e);
        }
        if (!sic.isEmpty() && sic.compare(pic, Qt::CaseInsensitive) != 0) {
            LogbookEntry e = base;
            e.pilot = sic;
            e.role = "SIC";
            e.landings = 0;
            out.append(e);
        }
    }
    std::sort(out.begin(), out.end(), [](const LogbookEntry& a, const LogbookEntry& b) {
        if (a.offBlockUtc != b.offBlockUtc) return a.offBlockUtc > b.offBlockUtc;
        return a.missionCode > b.missionCode;
    });
    return out;
}

QList<PilotTotals> pilotTotals(const QList<LogbookEntry>& entries) {
    QList<PilotTotals> out;
    QHash<QString, int> index; // lower-case name -> position
    for (const auto& e : entries) {
        const QString key = e.pilot.toLower();
        if (!index.contains(key)) {
            index.insert(key, out.size());
            PilotTotals t;
            t.pilot = e.pilot;
            out.append(t);
        }
        PilotTotals& t = out[index.value(key)];
        t.flights += 1;
        t.blockMinutes += e.blockMinutes;
        t.airborneMinutes += e.airborneMinutes;
        if (e.role == "PIC") t.picMinutes += e.blockMinutes;
        else t.sicMinutes += e.blockMinutes;
        t.landings += e.landings;
        t.nightMinutes += e.nightMinutes;
        t.nightLandings += e.nightLandings;
        if (e.dateUtc > t.lastFlightUtc) t.lastFlightUtc = e.dateUtc;
    }
    std::sort(out.begin(), out.end(), [](const PilotTotals& a, const PilotTotals& b) {
        return a.blockMinutes > b.blockMinutes;
    });
    return out;
}

// ---- Maintenance --------------------------------------------------------------------

AirframeTotals airframeTotals(const Aircraft& ac, const QList<Mission>& missions) {
    AirframeTotals t;
    t.hours = ac.baseAirframeHours;
    t.cycles = ac.baseCycles;
    for (const auto& m : missions) {
        if (m.aircraftId != ac.id || m.status != MissionStatus::Completed || !m.postFlight.recorded) continue;
        const auto air = airborneMinutes(m.postFlight);
        const auto block = blockMinutes(m.postFlight);
        // Airframe time is flight time; fall back to block time when takeoff/landing are missing.
        const int mins = air.value_or(block.value_or(0));
        t.hours += mins / 60.0;
        t.cycles += std::max(1, m.postFlight.landings);
        t.trackedFlights += 1;
    }
    return t;
}

QString toString(MaintenanceState state) {
    switch (state) {
        case MaintenanceState::Ok: return "OK";
        case MaintenanceState::DueSoon: return tl("DUE SOON");
        case MaintenanceState::Overdue: return tl("OVERDUE");
        case MaintenanceState::NotTracked: return tl("NOT TRACKED");
    }
    return tl("NOT TRACKED");
}

MaintenanceStatus maintenanceStatus(const MaintenanceItem& item, const AirframeTotals& totals, const QDate& today) {
    MaintenanceStatus s;
    s.itemId = item.id;
    s.name = item.name;

    bool overdue = false;
    bool dueSoon = false;
    bool tracked = false;
    QStringList parts;

    if (item.intervalHours > 0.0) {
        tracked = true;
        const double rem = item.lastDoneHours + item.intervalHours - totals.hours;
        s.hoursRemaining = rem;
        const double soon = std::min(10.0, item.intervalHours * 0.10);
        if (rem < 0.0) overdue = true;
        else if (rem <= soon) dueSoon = true;
        parts << QString("%1 h").arg(rem, 0, 'f', 1);
    }
    if (item.intervalCycles > 0) {
        tracked = true;
        const int rem = item.lastDoneCycles + item.intervalCycles - totals.cycles;
        s.cyclesRemaining = rem;
        const int soon = std::min(10, std::max(1, static_cast<int>(std::lround(item.intervalCycles * 0.10))));
        if (rem < 0) overdue = true;
        else if (rem <= soon) dueSoon = true;
        parts << tl("%1 cyc").arg(rem);
    }
    if (item.intervalDays > 0) {
        const QDate last = QDate::fromString(item.lastDoneDate, Qt::ISODate);
        if (last.isValid()) {
            tracked = true;
            s.dueDate = last.addDays(item.intervalDays);
            const int rem = static_cast<int>(today.daysTo(s.dueDate));
            s.daysRemaining = rem;
            const int soon = std::min(30, std::max(1, static_cast<int>(std::lround(item.intervalDays * 0.10))));
            if (rem < 0) overdue = true;
            else if (rem <= soon) dueSoon = true;
            parts << tl("%1 d").arg(rem);
        }
    }

    if (!tracked) {
        s.state = MaintenanceState::NotTracked;
        s.summary = tl("No interval or last-done date");
        return s;
    }
    s.state = overdue ? MaintenanceState::Overdue : (dueSoon ? MaintenanceState::DueSoon : MaintenanceState::Ok);
    s.summary = parts.join(" / ") + tl(" remaining");
    return s;
}

QList<MaintenanceStatus> maintenanceStatuses(const Aircraft& ac, const QList<Mission>& missions, const QDate& today) {
    const AirframeTotals totals = airframeTotals(ac, missions);
    QList<MaintenanceStatus> out;
    for (const auto& item : ac.maintenance) out.append(maintenanceStatus(item, totals, today));
    return out;
}

} // namespace apron
