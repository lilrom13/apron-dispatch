#pragma once

#include "Models.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

namespace apron {

// Block / flight time from a post-flight record. Minutes; nullopt when times are missing
// or inconsistent (end before start, or longer than 24 h).
std::optional<int> blockMinutes(const PostFlightRecord& rec);
std::optional<int> airborneMinutes(const PostFlightRecord& rec);
int fuelUsedLbs(const PostFlightRecord& rec);

// Problems that block saving a post-flight record ("Landing before takeoff", ...).
// Where the flight ended: the planned arrival, unless a record says that it diverted.
const QString& endAirportId(const Mission& mission);
bool isDiverted(const Mission& mission);
QStringList validatePostFlight(const PostFlightRecord& rec);

// ---- Pilot logbook ------------------------------------------------------------------

struct LogbookEntry {
    QString missionId;
    QString missionCode;
    QString dateUtc;          // yyyy-MM-dd of off-block
    QString departureIcao;
    QString arrivalIcao;
    QString aircraftTail;
    QString aircraftType;
    QString pilot;
    QString role;             // "PIC" or "SIC"
    int blockMinutes = 0;
    int airborneMinutes = 0;
    int landings = 0;
    QDateTime offBlockUtc;
    QString plannedArrivalIcao; // only of a flight that landed somewhere else
    int nightMinutes = 0;       // of the block time, on the shortest way at a steady speed
    int nightLandings = 0;
};

struct PilotTotals {
    QString pilot;
    int flights = 0;
    int blockMinutes = 0;
    int airborneMinutes = 0;
    int picMinutes = 0;
    int sicMinutes = 0;
    int landings = 0;
    QString lastFlightUtc;
    int nightMinutes = 0;
    int nightLandings = 0;
};

// One entry per pilot per completed flight with recorded actuals, newest first.
QList<LogbookEntry> buildLogbook(const AppData& data);
QList<PilotTotals> pilotTotals(const QList<LogbookEntry>& entries);

// ---- Airframe hours & maintenance --------------------------------------------------

struct AirframeTotals {
    double hours = 0.0;     // base hours + recorded airborne time
    int cycles = 0;         // base cycles + recorded landings
    int trackedFlights = 0;
};

AirframeTotals airframeTotals(const Aircraft& ac, const QList<Mission>& missions);

enum class MaintenanceState { Ok, DueSoon, Overdue, NotTracked };
QString toString(MaintenanceState state);

struct MaintenanceStatus {
    QString itemId;
    QString name;
    MaintenanceState state = MaintenanceState::NotTracked;
    std::optional<double> hoursRemaining;
    std::optional<int> cyclesRemaining;
    std::optional<int> daysRemaining;
    QDate dueDate; // only for items with an interval in days
    QString summary; // "12.4 h / 30 cyc / 41 d remaining"
};

// "Due soon" thresholds: 10 % of the interval, or 10 h / 10 cycles / 30 days, whichever is smaller.
MaintenanceStatus maintenanceStatus(const MaintenanceItem& item, const AirframeTotals& totals, const QDate& today);
QList<MaintenanceStatus> maintenanceStatuses(const Aircraft& ac, const QList<Mission>& missions, const QDate& today);

} // namespace apron
