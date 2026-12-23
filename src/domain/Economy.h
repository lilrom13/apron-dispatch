#pragma once

#include "AviationCalc.h"

#include <optional>

// What a flight brings in and what it costs, in whole units of the airline's currency.

namespace apron {

struct FlightMoney {
    int income = 0;
    int fuel = 0;
    int aircraft = 0; // maintenance, insurance, lease: by the hour
    int crew = 0;
    int fees = 0;     // landing and handling
    int costs() const { return fuel + aircraft + crew + fees; }
    int result() const { return income - costs(); }
};

double fuelPriceAt(const EconomySettings& set, const Airport* airport); // for a US gallon

// The price that was agreed, else the hours of the plan at the aircraft's rate. Owner and positioning flights bring in
// only what was agreed.
std::optional<FlightMoney> plannedMoney(const EconomySettings& set, const Mission& mission, const MissionInputs& in, const MissionMetrics& met);
// The same with the time and the fuel of the post-flight record.
std::optional<FlightMoney> flownMoney(const EconomySettings& set, const Mission& mission, const MissionInputs& in, const MissionMetrics& met);

// Fuel for the next flight, bought where it is cheaper
struct TankeringOffer {
    int extraLbs = 0; // the most that the tanks and the weight limits allow
    int saving = 0;   // what it burns to carry it is counted
};
std::optional<TankeringOffer> tankeringOffer(const EconomySettings& set, const MissionInputs& in, const MissionMetrics& met);

QString moneyText(int amount, const QString& currency); // "12,400 EUR"
// "+4,750 EUR: 9,800 EUR less fuel 1,700, aircraft 2,100, crew 450 and fees 800"
QString describeMoney(const FlightMoney& money, const QString& currency);

} // namespace apron
