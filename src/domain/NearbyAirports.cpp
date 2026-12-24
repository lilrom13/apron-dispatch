#include "NearbyAirports.h"
#include "Geo.h"
#include "RunwayPlanning.h"
#include "Language.h"

#include <QSet>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
int longestPaved(const Airport& a) {
    if (a.runways.isEmpty()) return a.longestRunwayFt.value_or(0);
    int best = 0;
    for (const Runway& r : a.runways) if (!r.closed && isPavedRunway(r.surface)) best = std::max(best, r.lengthFt);
    return best;
}
} // namespace

QList<NearbyAirport> nearbyAirports(const QList<Airfield>& world, const QList<Airport>& directory, const NearbyRequest& request) {
    QList<NearbyAirport> out;
    const auto add = [&](const Airfield& f, const Airport* known) {
        if (f.longestPavedFt <= 0 || f.longestPavedFt < request.minRunwayFt || request.without.contains(f.icao)) return;
        if (std::abs(f.latitude - request.latitude) * 60.0 > request.toNm + 1.0) return; // most of the world, without a sine
        const double nm = geo::greatCircleNm(request.latitude, request.longitude, f.latitude, f.longitude);
        if (nm < request.fromNm || nm > request.toNm) return;
        NearbyAirport a;
        a.field = f;
        a.distanceNm = nm;
        a.bearingTrueDeg = geo::initialBearingDeg(request.latitude, request.longitude, f.latitude, f.longitude);
        if (known) {
            a.name = known->name;
            a.airportId = known->id;
        }
        out.append(a);
    };
    QSet<QString> inDirectory;
    for (const Airport& a : directory) {
        inDirectory.insert(a.icao.toUpper());
        add({a.icao.toUpper(), a.latitude, a.longitude, longestPaved(a), a.elevationFt}, &a);
    }
    for (const Airfield& f : world) if (!inDirectory.contains(f.icao)) add(f, nullptr);
    std::sort(out.begin(), out.end(), [](const NearbyAirport& a, const NearbyAirport& b) { return a.distanceNm < b.distanceNm; });
    if (out.size() > request.count) out.resize(request.count);
    return out;
}

Airport airportFromField(const Airfield& field, const QString& why) {
    Airport a;
    a.icao = field.icao;
    a.name = a.icao + tl(" Airport");
    a.city = a.icao;
    a.country = tl("Not entered");
    a.latitude = field.latitude;
    a.longitude = field.longitude;
    a.elevationFt = field.elevationFt;
    a.longestRunwayFt = field.longestPavedFt;
    a.notes = tl("Added %1 from the runway list. Look it up in its window for the name and the city.").arg(why);
    return a;
}

void badWeatherLast(QList<NearbyAirport>& airports) {
    const auto rank = [](const NearbyAirport& a) {
        const QString category = a.weather.flightCategory.toUpper();
        return category == "LIFR" ? 2 : category == "IFR" ? 1 : 0;
    };
    std::stable_sort(airports.begin(), airports.end(), [&](const NearbyAirport& a, const NearbyAirport& b) { return rank(a) < rank(b); });
}

} // namespace apron
