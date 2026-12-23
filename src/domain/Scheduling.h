#pragma once

#include "AviationCalc.h"
#include "Models.h"

#include <QDateTime>
#include <QHash>
#include <QList>

namespace apron {

struct ScheduledFlight {
    QString missionId;
    QString missionCode;
    QString aircraftId;
    QString departureAirportId;
    QString arrivalAirportId;
    QString captain;
    QString firstOfficer;
    MissionStatus status = MissionStatus::Draft;
    QDateTime from;
    QDateTime to;
    QString tripKey;
    QDateTime onBlock; // as flown when it was recorded, else `to`
};

// A pilot at one moment: what a dispatcher asks before giving out a flight
struct PilotStatus {
    QString lastCode;     // the last flight that has begun
    QString lastIcao;     // where it ended or will end
    QDateTime lastEnd;
    bool inFlight = false;
    QDateTime restedFrom; // the earliest departure after a full rest
    QString nextCode;     // the next flight that is planned, drafts left out
    QDateTime nextFrom;
    int minutes7Days = 0;
    int minutes28Days = 0;
    int landings = 0;     // in the logbook, last 90 days
    int nightLandings = 0;
    QDate currentUntil;   // with three landings, until the oldest of the last three is 90 days old
    QDate licence;        // expiry, invalid when not entered
    QDate medical;
    bool grounded = false;  // papers expired
    QStringList attention;
};
struct CrewStatusRow {
    QString name;
    QString position; // empty for a pilot who is not in the crew list
    PilotStatus status;
};

// What depends on the other missions and on the crew list: two flights at once for an aircraft or a pilot, an aircraft
// that is somewhere else or has too little time on the ground, expired papers, landing currency and too much work.
class Schedule {
public:
    Schedule() = default;
    // Arrival time of every mission, by mission id. Missions without both times are left out.
    Schedule(const AppData& data, const QHash<QString, QDateTime>& arrivals);

    const QList<ScheduledFlight>& flights() const { return m_flights; } // by departure time, without cancelled ones

    // Alerts for one planned mission. Drafts are checked, but they do not block other missions.
    QList<MissionAlert> alertsFor(const Mission& mission, const QDateTime& arrival) const;

    // All legs of the trip of this mission by departure time, empty when it is the only one.
    QList<TripLeg> tripOf(const Mission& mission) const;

    // The flights of its aircraft that leave before it and are not in the logbook yet. Drafts do not count.
    AircraftUse usedBefore(const Mission& mission) const;

    // The next flight of its aircraft that has not left yet; null without one. Drafts do not count.
    const ScheduledFlight* nextOf(const Mission& mission) const;

    PilotStatus pilotStatus(const QString& pilot, const QDateTime& nowUtc) const;

    // For a flight in the air that lands at this time: how late it is, and what that does to the next flight of the
    // aircraft. Empty when it is flown at another time than planned.
    struct ArrivalOutlook {
        int delayMin = 0;
        QString next;             // "VA-2612-006 leaves at 11:30Z: 25 min on the ground, the airline plans 30"
        bool nextIsLate = false;
    };
    std::optional<ArrivalOutlook> arrivalOutlook(const Mission& mission, const QDateTime& landing) const;

private:
    struct Papers {
        QDate licence;
        QDate medical;
    };
    struct Landings {
        QDate day;
        int count = 0;
        int atNight = 0;
    };
    struct Flown {
        QString missionId;
        QDateTime from;
        QDateTime to;
        QString missionCode;
        QString endAirportId;
        bool begun = false;    // or over
        bool inTheAir = false;
    };
    void checkDuty(const Mission& mission, const QDateTime& from, const QDateTime& to, QList<MissionAlert>& out) const;
    void checkOtherFlights(const Mission& mission, const QDateTime& from, const QDateTime& to, QList<MissionAlert>& out) const;
    void checkCrew(const Mission& mission, const QDate& day, const QDateTime& arrival, QList<MissionAlert>& out) const;

    QList<ScheduledFlight> m_flights;
    QHash<QString, QString> m_icao;             // by airport id
    QHash<QString, std::pair<double, double>> m_positions; // the same: latitude and longitude
    QHash<QString, Papers> m_papers;            // by pilot name in lower case
    QHash<QString, QList<Flown>> m_flown;       // the same: flights without drafts, by departure time, as flown when recorded
    CrewLimits m_limits;
    int m_minTurnaroundMin = 0;
    QHash<QString, QList<Landings>> m_landings; // the same; only pilots with flights in the logbook
};

// Reasons to think again before a release that are not alerts of the plan itself: old or missing weather and missing
// runways.
QStringList releaseConcerns(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics,
                            const QDateTime& nowUtc);

// The terminals (FBO) used at this airport in the missions, the most used first
QStringList knownTerminals(const QList<Mission>& missions, const QString& airportId);

// Left by the last flight of the aircraft before this one. Not known when that one was not recorded, or when another
// flight is still to come in between.
FuelInTanks fuelInTanksBefore(const QList<Mission>& missions, const Mission& mission);

inline constexpr int kTurnaroundMin = 45;

// A mission from where this one ends, with the same aircraft and crew, as soon as the aircraft is ready again. It is in
// the same trip.
Mission nextLegOf(const Mission& mission, const QDateTime& arrival, int turnaroundMin = kTurnaroundMin);

} // namespace apron
