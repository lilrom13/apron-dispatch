#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"

#include <QImage>

class QPainter;
class QRectF;

namespace apron {

// The runways of an airport seen from above, north up: the planned one dark with its direction of use, and the
// wind blowing across it. False when the airport has no open runways to draw.
bool drawRunwayDiagram(QPainter& p, const QRectF& area, const Airport& airport, const RunwayPlan& plan, const StationWeather* weather);

// Departure and arrival side by side for the printed briefing; null when neither has runways.
QImage runwayDiagramStrip(const MissionInputs& inputs, const MissionMetrics& metrics, const WeatherBriefing& weather,
                          const QSize& size, double scale);

} // namespace apron
