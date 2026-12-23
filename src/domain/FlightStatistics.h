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
    std::optional<int> passengerPoints;   // of the debrief, 0 to 100
    bool placed = false; // both airports are in the directory
    double departureLat = 0.0, departureLon = 0.0, arrivalLat = 0.0, arrivalLon = 0.0;
};

// Two airports with flights between them, in either direction. The same one twice for local flights.
struct FlownRoute {
    QString icaoA, icaoB; // in alphabetical order
    double latA = 0.0, lonA = 0.0, latB = 0.0, lonB = 0.0;
    int flights = 0;
};
QList<FlownRoute> routesOf(const QList<FlownFlight>& flights); // the most flown first

struct FlightTotals {
    int flights = 0;
    int blockMinutes = 0;
    int distanceNm = 0;
    int fuelUsedLbs = 0;
    int airports = 0;
    std::optional<int> onTimePct;     // landed no later than 15 minutes after the plan
    std::optional<int> usualLandingFpm; // the middle one
    std::optional<int> usualFuelPct;
    std::optional<int> passengerPoints; // on average
    std::optional<int> result;
};
FlightTotals totalsOf(const QList<FlownFlight>& flights);

// What customers think of the airline: the average of its newest flights with passengers. Nothing with fewer than three.
std::optional<int> reputationOf(const QList<FlownFlight>& flights);
// What they pay for it, in per cent of the usual price
int pricePercentFor(int reputation);

struct MonthHours {
    QDate month; // its first day
    int minutes = 0;
    int flights = 0;
    int result = 0;
};
// The months up to and with `last`, also those without a flight.
QList<MonthHours> hoursByMonth(const QList<FlownFlight>& flights, int months, const QDate& last);

} // namespace apron
