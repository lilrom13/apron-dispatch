#pragma once

#include "Models.h"

// Where an aircraft could land from here: for an alternate in the planning, and for a diversion in flight.

namespace apron {

struct Airfield {
    QString icao;
    double latitude = 0.0;
    double longitude = 0.0;
    int longestPavedFt = 0;
    std::optional<int> elevationFt;
};

struct NearbyAirport {
    Airfield field;
    QString name;      // empty when it is not in the directory
    QString airportId; // the same
    double distanceNm = 0.0;
    double bearingTrueDeg = 0.0;
    int minutes = 0;                 // these two only for an aircraft
    std::optional<int> fuelLeftLbs;
    StationWeather weather;          // no metarRaw = not known
};

struct NearbyRequest {
    double latitude = 0.0;
    double longitude = 0.0;
    int minRunwayFt = 0;
    double fromNm = 0.0;
    double toNm = 400.0;
    int count = 10;
    QStringList without; // ICAO codes
};

// The nearest ones first. An airport of the directory counts with the runway that is known there.
QList<NearbyAirport> nearbyAirports(const QList<Airfield>& world, const QList<Airport>& directory, const NearbyRequest& request);

// For the directory, when it is not in there yet. `why`: "as an alternate"
Airport airportFromField(const Airfield& field, const QString& why);

// The order for an alternate: instrument weather after the others, below 500 ft or 1 SM last, else as it was
void badWeatherLast(QList<NearbyAirport>& airports);

} // namespace apron
