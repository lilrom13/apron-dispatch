#pragma once

#include <QString>

#include <cmath>

namespace apron {

inline constexpr double kLbsPerKg = 2.2046226218;

inline int kgToLbs(double kg) { return static_cast<int>(std::lround(kg * kLbsPerKg)); }
inline int lbsToKg(int lbs) { return static_cast<int>(std::lround(lbs / kLbsPerKg)); }
// To the gram, so that whole pounds come back as they were entered
inline double lbsToExactKg(int lbs) { return std::round(lbs / kLbsPerKg * 1000.0) / 1000.0; }

// How the weights of passengers, bags and cargo are shown and entered, as the user chose. They are kept in kilograms.
enum class LoadUnit { Kilograms, Pounds };
LoadUnit loadUnit();
void setLoadUnit(LoadUnit unit);
QString loadUnitName();                    // "kg" or "lb"
int shownLoad(double kg);                  // the number in that unit
QString loadText(double kg);               // "84 kg", "185 lb"
QString loadInBothUnits(double kg);        // "84 kg (185 lb)", "185 lb (84 kg)"
// What was typed, in kilograms. One that still shows the same number stays exactly as it was.
double enteredLoad(int shown, double before = 0.0);


// The same for fuel and aircraft weights, which are kept in whole pounds
enum class WeightUnit { Pounds, Kilograms };
WeightUnit weightUnit();
void setWeightUnit(WeightUnit unit);
QString weightUnitName();                  // "lb" or "kg"
int shownWeight(double lbs);               // the number in that unit
QString weightText(double lbs);            // "1200 lb", "544 kg"
QString signedWeight(double lbs);          // "+120 lb", "-54 kg", "0 lb"
QString weightInBothUnits(double lbs);     // "1200 lb (544 kg)", "544 kg (1200 lb)"
QString flowText(double lbsPerHour);       // "600 lb/h", "272 kg/h"
QString volumeText(double gallons);        // "142 gal"; "538 l" with kilograms
int enteredWeight(int shown, int before = 0);

} // namespace apron
