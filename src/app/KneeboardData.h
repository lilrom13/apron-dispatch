#pragma once

#include "domain/AviationCalc.h"
#include "domain/NavLog.h"

#include <QJsonObject>

namespace apron {

/**
 * The plan of a mission as short cards for the tablet: {cards: [{title, rows: [[name, value], ...], note?}],
 * alerts: [[level, title, detail], ...], sheet?}. Crew and passengers are only in the sheet, the text of the
 * whole briefing, which is left out unless it is asked for. checklists?: [{title, items: [[text, answer], ...]}].
 * emergencies?: the emergency procedures of the aircraft, in the same form.
 */
// flownPoints: of the nav log, while the flight is followed.
// checklists: the text for parseChecklists(), checklistNote: whose they are when not the aircraft's own.
QJsonObject kneeboardJson(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics, bool withSheet,
                          const QString& checklists = {}, const QString& checklistNote = {}, const QList<FlownPoint>& flownPoints = {},
                          const QString& emergencies = {}, const QString& emergencyNote = {});

} // namespace apron
