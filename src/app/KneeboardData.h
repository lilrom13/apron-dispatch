#pragma once

#include "domain/AviationCalc.h"

#include <QJsonObject>

namespace apron {

/**
 * The plan of a mission as short cards for the tablet: {cards: [{title, rows: [[name, value], ...], note?}],
 * alerts: [[level, title, detail], ...], sheet?}. Crew and passengers are only in the sheet, the text of the
 * whole briefing, which is left out unless it is asked for.
 */
QJsonObject kneeboardJson(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics, bool withSheet);

} // namespace apron
