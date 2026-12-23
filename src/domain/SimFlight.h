#pragma once

#include "Models.h"

#include <QByteArray>
#include <QDateTime>
#include <optional>

namespace apron {

// A flight as X-Plane 12.4 and later can be asked to start it (its "Flight Initialization API"). It has more settings,
// for the fuel and the weather among others; what is not said here X-Plane chooses. The cockpit plugin loads the rest.
struct SimFlight {
    QString aircraftFile; // "Aircraft/Laminar Research/.../C510.acf", from the X-Plane folder
    QString airport;
    QString stand;        // by the name it has in X-Plane; empty = on the runway
    QString runway;       // "25"
    std::optional<QDateTime> localTime; // at the airport; none = the time of the computer
};
QByteArray simFlightJson(const SimFlight& flight);

// The clock at the airport at this time, by the longitude when its time zone is not known
QDateTime airportClock(const Airport& airport, const QDateTime& when);

} // namespace apron
