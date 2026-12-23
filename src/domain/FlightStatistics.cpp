#include "FlightStatistics.h"
#include "Debrief.h"

#include <QSet>
#include <QMap>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
std::optional<int> middleOf(QList<int> values) {
    if (values.isEmpty()) return std::nullopt;
    std::sort(values.begin(), values.end());
    const qsizetype half = values.size() / 2;
    return values.size() % 2 ? values[half] : static_cast<int>(std::lround((values[half - 1] + values[half]) / 2.0));
}
} // namespace

QList<FlownRoute> routesOf(const QList<FlownFlight>& flights) {
    QMap<QPair<QString, QString>, FlownRoute> routes;
    for (const FlownFlight& f : flights) {
        if (!f.placed) continue;
        FlownRoute r{f.departureIcao, f.arrivalIcao, f.departureLat, f.departureLon, f.arrivalLat, f.arrivalLon, 0};
        if (r.icaoB < r.icaoA) {
            std::swap(r.icaoA, r.icaoB);
            std::swap(r.latA, r.latB);
            std::swap(r.lonA, r.lonB);
        }
        auto it = routes.find({r.icaoA, r.icaoB});
        if (it == routes.end()) it = routes.insert({r.icaoA, r.icaoB}, r);
        ++it->flights;
    }
    QList<FlownRoute> out = routes.values();
    std::stable_sort(out.begin(), out.end(), [](const FlownRoute& a, const FlownRoute& b) { return a.flights > b.flights; });
    return out;
}

FlightTotals totalsOf(const QList<FlownFlight>& flights) {
    FlightTotals t;
    QSet<QString> airports;
    QList<int> landings, fuel;
    int timed = 0, onTime = 0, rated = 0, points = 0;
    for (const FlownFlight& f : flights) {
        ++t.flights;
        t.blockMinutes += f.blockMinutes;
        t.distanceNm += f.distanceNm;
        t.fuelUsedLbs += f.fuelUsedLbs;
        airports << f.departureIcao << f.arrivalIcao;
        if (f.result) t.result = t.result.value_or(0) + *f.result;
        if (f.landingFpm) landings << *f.landingFpm;
        if (f.passengerPoints) {
            ++rated;
            points += *f.passengerPoints;
        }
        if (f.fuelDifferencePct) fuel << *f.fuelDifferencePct;
        if (f.arrivalDelayMin) {
            ++timed;
            if (*f.arrivalDelayMin <= Debrief::kOnTimeMinutes) ++onTime;
        }
    }
    t.airports = static_cast<int>(airports.size());
    if (timed > 0) t.onTimePct = static_cast<int>(std::lround(100.0 * onTime / timed));
    if (rated > 0) t.passengerPoints = static_cast<int>(std::lround(static_cast<double>(points) / rated));
    t.usualLandingFpm = middleOf(landings);
    t.usualFuelPct = middleOf(fuel);
    return t;
}

std::optional<int> reputationOf(const QList<FlownFlight>& flights) { // these are by time
    constexpr int kFewest = 3, kNewest = 20;
    int rated = 0, points = 0;
    for (auto f = flights.crbegin(); f != flights.crend() && rated < kNewest; ++f) {
        if (!f->passengerPoints) continue;
        ++rated;
        points += *f->passengerPoints;
    }
    return rated >= kFewest ? std::optional(static_cast<int>(std::lround(static_cast<double>(points) / rated))) : std::nullopt;
}

int pricePercentFor(int reputation) { // 4 stars are the usual price
    return std::clamp(100 + (reputation - 80) / 2, 75, 110);
}

QList<MonthHours> hoursByMonth(const QList<FlownFlight>& flights, int months, const QDate& last) {
    QList<MonthHours> out;
    const QDate end(last.year(), last.month(), 1);
    for (int i = months - 1; i >= 0; --i) out.append({end.addMonths(-i), 0, 0, 0});
    for (const FlownFlight& f : flights) {
        const QDate day = f.offBlockUtc.date();
        for (MonthHours& m : out) {
            if (m.month.year() != day.year() || m.month.month() != day.month()) continue;
            m.minutes += f.blockMinutes;
            ++m.flights;
            m.result += f.result.value_or(0);
        }
    }
    return out;
}

} // namespace apron
