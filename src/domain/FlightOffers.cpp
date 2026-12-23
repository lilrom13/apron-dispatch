#include "FlightOffers.h"
#include "PostFlight.h"

#include <algorithm>

namespace apron {

namespace {
struct Customer {
    const char* title;
    const char* type;
    int fewest; // passengers
    int most;
    const char* cargo; // empty = none
    const char* notes;
};
constexpr Customer kCustomers[] = {
    {"Board meeting", "Charter", 2, 6, "", "Back in the office tomorrow: the arrival time counts."},
    {"Weekend trip", "Charter", 2, 8, "", "Golf bags on board."},
    {"Concert tour", "Charter", 3, 9, "Instruments", "Keep the instruments warm."},
    {"Football team staff", "Charter", 4, 12, "Sports equipment", ""},
    {"Wedding guests", "Charter", 3, 10, "", "The dress travels hanging."},
    {"Factory visit", "Charter", 2, 7, "Samples", ""},
    {"Film crew", "Charter", 3, 8, "Cameras and lights", ""},
    {"Lawyers to a hearing", "Charter", 1, 4, "", "The hearing begins an hour after the arrival."},
    {"Press flight", "Charter", 2, 8, "", ""},
    {"Doctors to a congress", "Charter", 2, 8, "", ""},
    {"Family holiday", "Owner Flight", 2, 6, "", "A child seat is needed."},
    {"Owner to the holiday house", "Owner Flight", 1, 4, "", "The dog flies along."},
    {"Spare parts for a grounded airliner", "Cargo / Payload", 0, 1, "Aircraft parts", "Urgent: an airliner waits for them."},
    {"Car prototype parts", "Cargo / Payload", 0, 2, "Car parts", "Confidential, do not open."},
    {"Laboratory samples", "Cargo / Payload", 0, 1, "Cooled samples", "Keep between 2 and 8 degrees."},
    {"Art for an auction", "Cargo / Payload", 1, 2, "Paintings in crates", "No turbulence, please."},
    {"Organ transport", "Medical / Evac", 1, 3, "Transport box", "Every minute counts."},
    {"Patient going home", "Medical / Evac", 2, 4, "Stretcher and oxygen", "A slow climb and descent for the patient."},
};
constexpr const char* kFirstNames[] = {"Anna", "Bruno", "Carla", "David", "Elena", "Farid", "Greta", "Hugo", "Ines", "Jonas", "Karim", "Laura",
                                       "Mateo", "Nora", "Oscar", "Paula", "Quentin", "Rosa", "Samir", "Tilda", "Uwe", "Vera", "Willem", "Yara"};
constexpr const char* kLastNames[] = {"Almeida", "Berg", "Costa", "Dubois", "Eriksen", "Fischer", "Garnier", "Haddad", "Ivanov", "Jansen", "Keller", "Lindqvist",
                                      "Moreau", "Novak", "Olsen", "Petit", "Quinn", "Rossi", "Santos", "Tanaka", "Urban", "Vogel", "Weber", "Zeman"};
constexpr int kShortestNm = 60;

template <class T, size_t N>
const T& anyOf(const T (&list)[N], QRandomGenerator& random) { return list[random.bounded(static_cast<int>(N))]; }

int longestRunway(const Airport& a) {
    int best = a.longestRunwayFt.value_or(0);
    for (const Runway& r : a.runways) if (!r.closed) best = std::max(best, r.lengthFt);
    return best;
}

QDateTime nextQuarter(const QDateTime& t) {
    const qint64 s = t.toSecsSinceEpoch();
    return QDateTime::fromSecsSinceEpoch((s + 899) / 900 * 900, QTimeZone::utc());
}
} // namespace

AircraftPlace placeOf(const AppData& data, const Aircraft& aircraft, const QHash<QString, QDateTime>& arrivals) {
    QString at;
    AircraftPlace place;
    for (const Mission& m : data.missions) {
        const bool counts = m.status != MissionStatus::Cancelled && (m.status != MissionStatus::Draft || m.postFlight.recorded);
        if (!counts || m.aircraftId != aircraft.id) continue;
        QDateTime end = m.postFlight.recorded ? parseUtcDateTime(m.postFlight.onBlockUtc) : arrivals.value(m.id);
        if (!end.isValid()) end = parseUtcDateTime(m.departureDateTimeUtc);
        if (!end.isValid() || (place.freeFrom.isValid() && end <= place.freeFrom)) continue;
        place.freeFrom = end;
        at = endAirportId(m);
    }
    for (const Airport& a : data.airports) {
        if (at.isEmpty() ? !aircraft.homeBaseIcao.isEmpty() && a.icao.compare(aircraft.homeBaseIcao, Qt::CaseInsensitive) == 0 : a.id == at) place.airport = &a;
    }
    return place;
}

std::optional<Mission> makeOffer(const AppData& data, const Aircraft& aircraft, const AircraftPlace& place, const OfferRequest& request,
                                 QRandomGenerator& random) {
    if (!place.airport) return std::nullopt;
    const int speed = std::max(80, aircraft.cruiseSpeedKts);
    int farthest = aircraft.maxRangeNm > 0 ? aircraft.maxRangeNm * 8 / 10 : 800;
    if (request.maxMinutes > 0) farthest = std::min(farthest, speed * std::max(15, request.maxMinutes - 15) / 60);
    QList<const Airport*> inReach;
    for (const Airport& a : data.airports) {
        if (a.id == place.airport->id) continue;
        const int nm = calculateDistanceNm(*place.airport, a);
        const int runway = longestRunway(a);
        if (nm >= kShortestNm && nm <= farthest && (runway == 0 || runway >= aircraft.minRunwayFt)) inReach.append(&a);
    }
    if (inReach.isEmpty()) return std::nullopt;

    const Airport& to = *inReach[random.bounded(static_cast<int>(inReach.size()))];
    const Customer& customer = anyOf(kCustomers, random);
    Mission m;
    m.title = customer.title;
    m.flightType = customer.type;
    m.operationalNotes = customer.notes;
    m.aircraftId = aircraft.id;
    m.departureAirportId = place.airport->id;
    m.arrivalAirportId = to.id;
    const int seats = aircraft.maxPassengers > 0 ? aircraft.maxPassengers : 4;
    const int most = std::min(customer.most, seats), fewest = std::min(customer.fewest, most);
    const int people = fewest + random.bounded(most - fewest + 1);
    int room = aircraft.maxPayloadKg > 0 ? aircraft.maxPayloadKg : 400;
    for (int i = 0; i < people; ++i) {
        Passenger p;
        p.fullName = QString("%1 %2").arg(anyOf(kFirstNames, random), anyOf(kLastNames, random));
        p.baggageKg = 5 + random.bounded(16);
        if (room < p.weightKg + p.baggageKg) break;
        room -= p.weightKg + p.baggageKg;
        m.passengers.append(p);
    }
    if (*customer.cargo && room >= 20) {
        m.payload.hasPayload = true;
        m.payload.description = customer.cargo;
        m.payload.weightKg = 10 + random.bounded(std::min(room, 300) - 9);
    }
    // Soon, as the weather is for today, but with time for the planning
    QDateTime earliest = request.nowUtc.addSecs(45 * 60);
    if (place.freeFrom.isValid()) earliest = std::max(earliest, place.freeFrom.addSecs(45 * 60));
    m.departureDateTimeUtc = nextQuarter(earliest.addSecs(random.bounded(9) * 900)).toString("yyyy-MM-ddTHH:mm");
    return m;
}

} // namespace apron
