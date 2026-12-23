#include "Units.h"

namespace apron {

namespace {
LoadUnit g_unit = LoadUnit::Kilograms; // read by the screen thread and the briefing, set with the settings
WeightUnit g_weightUnit = WeightUnit::Pounds;
}

LoadUnit loadUnit() { return g_unit; }
void setLoadUnit(LoadUnit unit) { g_unit = unit; }
QString loadUnitName() { return g_unit == LoadUnit::Pounds ? "lb" : "kg"; }

int shownLoad(double kg) {
    return g_unit == LoadUnit::Pounds ? kgToLbs(kg) : static_cast<int>(std::lround(kg));
}

QString loadText(double kg) { return QString("%1 %2").arg(shownLoad(kg)).arg(loadUnitName()); }

QString loadInBothUnits(double kg) {
    const QString metric = QString("%1 kg").arg(std::lround(kg)), imperial = QString("%1 lb").arg(kgToLbs(kg));
    return g_unit == LoadUnit::Pounds ? QString("%1 (%2)").arg(imperial, metric) : QString("%1 (%2)").arg(metric, imperial);
}

double enteredLoad(int shown, double before) {
    if (shown == shownLoad(before)) return before;
    return g_unit == LoadUnit::Pounds ? lbsToExactKg(shown) : shown;
}

WeightUnit weightUnit() { return g_weightUnit; }
void setWeightUnit(WeightUnit unit) { g_weightUnit = unit; }
QString weightUnitName() { return g_weightUnit == WeightUnit::Pounds ? "lb" : "kg"; }

int shownWeight(double lbs) {
    return static_cast<int>(std::lround(g_weightUnit == WeightUnit::Pounds ? lbs : lbs / kLbsPerKg));
}

QString weightText(double lbs) { return QString("%1 %2").arg(shownWeight(lbs)).arg(weightUnitName()); }

QString signedWeight(double lbs) { return (shownWeight(lbs) > 0 ? "+" : "") + weightText(lbs); }

QString weightInBothUnits(double lbs) {
    const QString imperial = QString("%1 lb").arg(std::lround(lbs)), metric = QString("%1 kg").arg(std::lround(lbs / kLbsPerKg));
    return g_weightUnit == WeightUnit::Pounds ? QString("%1 (%2)").arg(imperial, metric) : QString("%1 (%2)").arg(metric, imperial);
}

QString flowText(double lbsPerHour) { return weightText(lbsPerHour) + "/h"; }

QString volumeText(double gallons) {
    return g_weightUnit == WeightUnit::Pounds ? QString("%1 gal").arg(std::lround(gallons)) : QString("%1 l").arg(std::lround(gallons * 3.785411784));
}

int enteredWeight(int shown, int before) {
    if (shown == shownWeight(before)) return before;
    return g_weightUnit == WeightUnit::Pounds ? shown : kgToLbs(shown);
}

} // namespace apron
