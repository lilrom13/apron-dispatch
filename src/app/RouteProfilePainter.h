#pragma once

#include "domain/RouteWeather.h"

#include <QRectF>
#include <QString>
#include <optional>

class QPainter;

namespace apron {

// What is drawn over the weather.
struct RouteProfileView {
    QString departure; // for the two ends of the scale
    QString arrival;
    int cruiseAltitudeFt = 0; // 0: no flight path
    int climbNm = 0;
    int descentNm = 0;
    std::optional<double> aircraftNm; // along the route
    double aircraftFt = 0.0;
    bool dark = false;
};

// The weather along a route seen from the side: clouds, icing, storms, turbulence, rain, the freezing level and the
// headwind at each altitude. Used by the window on the PC and, as a picture, by the web view.
void paintRouteProfile(QPainter& p, const QRectF& area, const RouteCrossSection& section, const RouteProfileView& view);

// What is at one place of the picture, for a tooltip. Empty outside the drawing.
QString describeRouteProfile(const QPointF& at, const QRectF& area, const RouteCrossSection& section);

} // namespace apron
