#include "Economy.h"
#include "FuelPlanner.h"
#include "PostFlight.h"

#include <QLocale>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
QString grouped(int amount) { return QLocale(QLocale::English, QLocale::UnitedKingdom).toString(amount); }

FlightMoney moneyFor(const EconomySettings& set, const Mission& m, const MissionInputs& in, int plannedMinutes, int minutes, int burnedLbs, int landings) {
    FlightMoney out;
    const double hours = minutes / 60.0;
    const auto rounded = [](double v) { return static_cast<int>(std::lround(v)); };
    const bool paidByTheHour = m.flightType != "Owner Flight" && m.flightType != "Ferry / Positioning";
    out.income = m.agreedPrice > 0 ? m.agreedPrice : paidByTheHour && in.ac ? rounded(in.ac->charterPricePerHour * plannedMinutes / 60.0) : 0;
    out.fuel = rounded(burnedLbs / fuelLbsPerGallon(in.tables) * fuelPriceAt(set, in.dep));
    out.aircraft = in.ac ? rounded(in.ac->costPerHour * hours) : 0;
    out.crew = rounded(set.crewCostPerHour * hours);
    out.fees = set.airportFee * landings;
    return out;
}
} // namespace

double fuelPriceAt(const EconomySettings& set, const Airport* airport) {
    return airport && airport->fuelPricePerGal > 0.0 ? airport->fuelPricePerGal : set.fuelPricePerGal;
}

std::optional<FlightMoney> plannedMoney(const EconomySettings& set, const Mission& m, const MissionInputs& in, const MissionMetrics& met) {
    if (!set.enabled || !in.ac || !met.fuel.available || met.estimatedMinutes <= 0) return std::nullopt;
    return moneyFor(set, m, in, met.estimatedMinutes, met.estimatedMinutes, met.fuel.taxiFuelLbs + met.fuel.tripFuelLbs, 1);
}

std::optional<FlightMoney> flownMoney(const EconomySettings& set, const Mission& m, const MissionInputs& in, const MissionMetrics& met) {
    const auto block = blockMinutes(m.postFlight);
    if (!set.enabled || !in.ac || !m.postFlight.recorded || !block) return std::nullopt;
    return moneyFor(set, m, in, met.estimatedMinutes, *block, fuelUsedLbs(m.postFlight), std::max(1, m.postFlight.landings));
}

std::optional<TankeringOffer> tankeringOffer(const EconomySettings& set, const MissionInputs& in, const MissionMetrics& met) {
    constexpr double kBurnedPerHour = 0.04; // of the extra weight, a usual figure for jets
    constexpr int kStepLbs = 100, kLeastLbs = 200, kLeastSaving = 20;
    if (!set.enabled || !in.dep || !in.arr || in.dep->id == in.arr->id || !met.fuel.available || !met.wb.available) return std::nullopt;
    const double here = fuelPriceAt(set, in.dep), there = fuelPriceAt(set, in.arr);
    if (here <= 0.0 || there <= here) return std::nullopt;
    const double kept = std::max(0.0, 1.0 - kBurnedPerHour * met.estimatedMinutes / 60.0);

    double room = met.fuel.marginLbs;
    for (const WbCondition* c : {&met.wb.ramp, &met.wb.takeoff}) if (c->limitLbs > 0) room = std::min<double>(room, c->marginLbs());
    for (const WeightLimit& l : met.takeoffLimits) room = std::min<double>(room, l.lbs - met.wb.takeoff.weightLbs);
    if (met.wb.landing.limitLbs > 0) room = std::min(room, met.wb.landing.marginLbs() / std::max(kept, 0.1));
    if (met.landing && met.landing->weightLimitLbs) room = std::min(room, (*met.landing->weightLimitLbs - met.wb.landing.weightLbs) / std::max(kept, 0.1));
    TankeringOffer offer;
    offer.extraLbs = static_cast<int>(std::floor(room / kStepLbs)) * kStepLbs;
    offer.saving = static_cast<int>(std::lround(offer.extraLbs / fuelLbsPerGallon(in.tables) * (there * kept - here)));
    if (offer.extraLbs < kLeastLbs || offer.saving < kLeastSaving) return std::nullopt;
    return offer;
}

QString moneyText(int amount, const QString& currency) { return grouped(amount) + " " + currency; }

QString describeMoney(const FlightMoney& m, const QString& currency) {
    return QString("%1%2: %3 less fuel %4, aircraft %5, crew %6 and fees %7")
        .arg(m.result() > 0 ? "+" : "", moneyText(m.result(), currency), moneyText(m.income, currency), grouped(m.fuel), grouped(m.aircraft), grouped(m.crew),
             grouped(m.fees));
}

} // namespace apron
