#pragma once

#include "AviationCalc.h"

#include <QRandomGenerator>

// Made-up customers with flights that suit the fleet: for the days without an idea where to fly.

namespace apron {

struct OfferRequest {
    QString aircraftId;  // empty = any
    int maxMinutes = 0;  // 0 = any
    quint32 seed = 0;    // the same seed gives the same offers
    int count = 12;
    QDateTime nowUtc;
};

// Where an aircraft is after its last flight, planned ones included, or its home base. Null when that is not in the directory.
struct AircraftPlace {
    const Airport* airport = nullptr;
    QDateTime freeFrom; // invalid = now
};
AircraftPlace placeOf(const AppData& data, const Aircraft& aircraft, const QHash<QString, QDateTime>& arrivals);

// One flight from there to an airport in reach with a runway that is long enough. `aircraft` is with the values of its
// file. The mission is not saved and has no code; its price is without a meaning until the caller sets it.
std::optional<Mission> makeOffer(const AppData& data, const Aircraft& aircraft, const AircraftPlace& place, const OfferRequest& request,
                                 QRandomGenerator& random);

} // namespace apron
