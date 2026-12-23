#include "Units.h"

namespace apron {

namespace {
LoadUnit g_unit = LoadUnit::Kilograms; // read by the screen thread and the briefing, set with the settings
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

} // namespace apron
