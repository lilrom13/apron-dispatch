#include "FuelStops.h"
#include "Geo.h"
#include "Scheduling.h"

#include <algorithm>
#include <cmath>

namespace apron {

QList<FuelStopPlace> fuelStopPlaces(const QList<Airfield>& world, const QList<Airport>& directory, const FuelStopRequest& r) {
    const double direct = geo::greatCircleNm(r.from.latitude, r.from.longitude, r.to.latitude, r.to.longitude);
    if (direct < 1.0) return {};
    const double mostDetour = std::max(40.0, direct * 0.15), shortestLeg = direct * 0.2;
    NearbyRequest around; // everything in reach of the departure, then the ones that are on the way
    around.latitude = r.from.latitude;
    around.longitude = r.from.longitude;
    around.minRunwayFt = r.minRunwayFt;
    around.fromNm = shortestLeg;
    around.toNm = r.longestLegNm > 0.0 ? std::min(r.longestLegNm, direct) : direct;
    around.count = 1'000'000;
    around.without = {r.from.icao, r.to.icao};
    QList<FuelStopPlace> out;
    for (const NearbyAirport& a : nearbyAirports(world, directory, around)) {
        FuelStopPlace p{a.field, a.name, a.airportId, a.distanceNm, geo::greatCircleNm(a.field.latitude, a.field.longitude, r.to.latitude, r.to.longitude), 0.0};
        p.detourNm = p.firstNm + p.secondNm - direct;
        if (p.detourNm > mostDetour || p.secondNm < shortestLeg || (r.longestLegNm > 0.0 && p.secondNm > r.longestLegNm)) continue;
        out.append(p);
    }
    // An airport of the directory is known to handle such flights: worth 20 NM
    const auto cost = [](const FuelStopPlace& p) { return p.detourNm + 0.15 * std::abs(p.firstNm - p.secondNm) - (p.airportId.isEmpty() ? 0.0 : 20.0); };
    std::stable_sort(out.begin(), out.end(), [&](const FuelStopPlace& a, const FuelStopPlace& b) { return cost(a) < cost(b); });
    if (out.size() > r.count) out.resize(r.count);
    return out;
}

SplitMission splitAt(const Mission& mission, const QString& stopAirportId, double firstShare) {
    SplitMission s{mission, nextLegOf(mission, {})};
    Mission &a = s.first, &b = s.second;
    b.title = mission.title;
    b.departureAirportId = stopAirportId;
    b.departureFbo.clear();
    b.arrivalAirportId = mission.arrivalAirportId;
    b.alternateAirportId = mission.alternateAirportId;
    b.arrivalFbo = mission.arrivalFbo;
    b.arrivalRunway = mission.arrivalRunway;
    b.arrivalParking = mission.arrivalParking;
    b.arrivalSurface = mission.arrivalSurface;
    b.landingFlaps = mission.landingFlaps;
    b.takeoffFlaps = mission.takeoffFlaps;
    b.antiIce = mission.antiIce;
    b.extraFuelLbs = mission.extraFuelLbs;
    b.passengers = mission.passengers;
    for (Passenger& p : b.passengers) p.id.clear();
    b.passengerNotes = mission.passengerNotes;
    b.payload = mission.payload;
    b.groundTransportNotes = mission.groundTransportNotes;
    b.operationalNotes = mission.operationalNotes;
    b.agreedPrice = static_cast<int>(std::lround(mission.agreedPrice * (1.0 - firstShare)));

    a.arrivalAirportId = stopAirportId;
    a.alternateAirportId.clear();
    a.arrivalFbo.clear();
    a.arrivalRunway.clear();
    a.arrivalParking.clear();
    a.arrivalSurface.clear();
    a.groundTransportNotes.clear();
    a.proposedRoute = {};
    a.estimatedFlightMinutes.reset();
    a.weather = {};
    a.agreedPrice = mission.agreedPrice - b.agreedPrice;
    return s;
}

} // namespace apron
