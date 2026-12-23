#pragma once

#include "Models.h"

#include <QDate>
#include <QStringList>

namespace apron {

// What is wrong with an aircraft. A new defect keeps it on the ground until it is fixed, or put off to a date
// ("deferred", as a minimum equipment list allows).
enum class DefectState { Open, Deferred, PastItsDate, Fixed };

DefectState defectState(const Defect& defect, const QDate& on);
QString toString(DefectState state);
bool isOnTheGround(DefectState state); // not to be flown with

// "Weather radar inoperative | DEFERRED TO 2026-12-31 | NOT ABOVE FL280 | Not into known storms"
QString defectText(const Defect& defect, const QDate& on);
QList<Defect> unfixedDefects(const Aircraft& aircraft);

// The usual repair intervals, counted from the day after the report
struct RepairInterval {
    const char* name;
    int days;
};
inline constexpr RepairInterval kRepairIntervals[] = {{"B (3 days)", 3}, {"C (10 days)", 10}, {"D (120 days)", 120}};

} // namespace apron
