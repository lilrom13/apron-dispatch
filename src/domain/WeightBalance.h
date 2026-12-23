#pragma once

#include "AircraftSpec.h"
#include "Models.h"
#include "PerformanceTables.h"

#include <QList>
#include <QString>
#include <optional>

namespace apron {

// Weight & balance limits to use for an aircraft: its own data, or the weights of its
// performance tables when none were entered.
WeightBalanceSpec effectiveWeightSpec(const Aircraft& ac, const PerformanceTables* tables);

struct StationLoad {
    QString name;
    QString kind;
    double armIn = 0.0;
    int lbs = 0;
    int maxLbs = 0;
    bool overloaded() const { return maxLbs > 0 && lbs > maxLbs; }
};

struct WbCondition {
    QString label;          // "ZERO FUEL", "RAMP", "TAKEOFF", "LANDING"
    int weightLbs = 0;
    int limitLbs = 0;       // 0 = no limit entered
    std::optional<double> cgArmIn;
    std::optional<double> fwdLimitIn;
    std::optional<double> aftLimitIn;

    bool overWeight() const { return limitLbs > 0 && weightLbs > limitLbs; }
    int marginLbs() const { return limitLbs > 0 ? limitLbs - weightLbs : 0; }
    bool cgOutOfLimits() const;
};

struct WeightBalanceInput {
    QList<Passenger> passengers;
    double baggageKg = 0;
    double cargoKg = 0;
    int rampFuelLbs = 0;  // fuel loaded before taxi
    int taxiFuelLbs = 0;
    int tripFuelLbs = 0;
};

struct WeightBalanceResult {
    bool available = false; // false when the aircraft has no BOW / MTOW
    WeightBalanceSpec spec;
    int paxLbs = 0;
    int baggageLbs = 0;
    int cargoLbs = 0;
    int payloadLbs = 0;
    QList<StationLoad> loads;
    WbCondition zeroFuel;
    WbCondition ramp;
    WbCondition takeoff;
    WbCondition landing;
    int maxPayloadLbs = 0;  // payload headroom limited by MZFW / MTOW / MLW at this fuel load
    bool cgComputed = false;
};

WeightBalanceResult computeWeightBalance(const WeightBalanceSpec& spec, const WeightBalanceInput& in);

// Forward/aft CG limits at a weight, linearly interpolated along the envelope.
// Returns nullopt outside the envelope's weight range.
std::optional<std::pair<double, double>> cgLimitsAt(const QList<CgLimitPoint>& envelope, int weightLbs);

} // namespace apron
