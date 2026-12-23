#pragma once

#include "NearbyAirports.h"

// Where to land between two airports that are too far apart for the aircraft.

namespace apron {

struct FuelStopPlace {
    Airfield field;
    QString name;      // empty when it is not in the directory
    QString airportId; // the same
    double firstNm = 0.0;
    double secondNm = 0.0;
    double detourNm = 0.0; // more than flying direct
};

struct FuelStopRequest {
    Airfield from;
    Airfield to;
    int minRunwayFt = 0;
    double longestLegNm = 0.0; // 0 = any
    int count = 20;
};

// The best places first: little detour, and legs of about the same length. The runways count as for nearbyAirports.
QList<FuelStopPlace> fuelStopPlaces(const QList<Airfield>& world, const QList<Airport>& directory, const FuelStopRequest& request);

// The mission as two legs with this stop; the second one has no code and no departure time yet. What belongs to the
// arrival goes to the second leg, and a route is not kept.
struct SplitMission {
    Mission first;
    Mission second;
};
SplitMission splitAt(const Mission& mission, const QString& stopAirportId, double firstShare);

} // namespace apron
