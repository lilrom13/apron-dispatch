#pragma once

#include "AviationCalc.h"

#include <QList>
#include <QString>

// Checklists of an aircraft, written as plain text and ticked off on the tablet.

namespace apron {

struct ChecklistItem {
    QString text;   // "Parking brake"
    QString answer; // "SET", may be empty
};

struct Checklist {
    QString title;
    QList<ChecklistItem> items;
};

/**
 * One item in a line, its answer after two or more dots, a bar or a tab: "Parking brake ... SET".
 * A line that starts with # begins a new list. Empty lines count for nothing, and a list without items is left out.
 */
QList<Checklist> parseChecklists(const QString& text);

// A start for any aircraft: nothing in it belongs to a real type.
QString standardChecklists();

// The names that a checklist can have in braces for figures of the mission: {V1}, {FUEL} ...
QStringList checklistFigures();

// The text with these figures filled in, "--" for one that the mission does not have. Other braces stay.
QString withMissionFigures(QString text, const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics);

} // namespace apron
