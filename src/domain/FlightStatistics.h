#pragma once

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

// What the completed flights say together: hours, punctuality, landings and fuel.

namespace apron {

struct FlownFlight {
    QString missionId;
    QString missionCode;
    QString departureIcao;
    QString arrivalIcao;
    QString aircraftId;
    QString pic;
    QString sic;
    QDateTime offBlockUtc;
    int blockMinutes = 0;
    int distanceNm = 0;
    int fuelUsedLbs = 0;
    std::optional<int> arrivalDelayMin;   // positive = late; not when flown at another time than planned
    std::optional<int> fuelDifferencePct; // against the plan, taxi not counted
    std::optional<int> result;            // money, when the airline counts it
    std::optional<int> landingFpm;        // only when it was followed in X-Plane
};

struct FlightTotals {
    int flights = 0;
    int blockMinutes = 0;
    int distanceNm = 0;
    int fuelUsedLbs = 0;
    int airports = 0;
    std::optional<int> onTimePct;     // landed no later than 15 minutes after the plan
    std::optional<int> usualLandingFpm; // the middle one
    std::optional<int> usualFuelPct;
    std::optional<int> result;
};
FlightTotals totalsOf(const QList<FlownFlight>& flights);

struct MonthHours {
    QDate month; // its first day
    int minutes = 0;
    int flights = 0;
    int result = 0;
};
// The months up to and with `last`, also those without a flight.
QList<MonthHours> hoursByMonth(const QList<FlownFlight>& flights, int months, const QDate& last);

} // namespace apron
