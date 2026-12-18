#pragma once

#include "app/RouteProfilePainter.h"
#include "domain/FlightTracking.h"
#include "domain/Models.h"
#include "domain/RouteWeather.h"
#include "domain/SignificantWeather.h"
#include "domain/WeatherLayers.h"

#include <QDateTime>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <optional>

class QPainter;

namespace apron {

// Shared context for briefing weather charts (Route, SIGWX, UAD Wind/Temp, Vertical Profile).
struct WeatherChartView {
    ChartArea area;
    QString missionCode;
    QList<RouteNode> route;
    std::optional<Airport> alternate;
    QString departureIcao;
    QString arrivalIcao;
    int departureElevFt = 0;
    int arrivalElevFt = 0;
    int cruiseAltitudeFt = 0;
    QDateTime validUtc;
    std::optional<QPointF> aircraftLatLon; // x = lon, y = lat
    double aircraftHeadingDeg = 0.0;
    QString note; // in red on every chart, for example that the forecast is for another time
};

// Frames a route (and optional alternate) in a padded Web Mercator area matching aspectRatio (width / height).
// Keeps routes crossing the date line in one contiguous west..east span.
ChartArea chartAreaForRoute(const QList<RouteNode>& route, const Airport* alternate = nullptr, double aspectRatio = 1.65);

// The part of the world that such a chart can show in a window or on a page of another shape. Weather is looked for in all of it.
ChartArea chartAreaWithMargins(const ChartArea& area);

// Returns up to 3 standard wind/temperature flight-level indices around cruiseFt (below, cruise, above).
QList<int> uadLevelsAroundCruise(int cruiseFt);

// route map (cream land, sky-blue water, borders, degree pills, route & ICAO boxes).
void paintRouteChart(QPainter& p, const QRectF& area, const WeatherChartView& view);

// SIGWX chart (scalloped CB storm areas + boxes, dashed CAT contours + numbered legend, icing).
void paintSignificantWeatherChart(QPainter& p, const QRectF& area, const SignificantWeather& wx, const WeatherChartView& view);

// Upper Air Data (UAD) chart (pure monochrome wind barbs & temperatures at one flight level).
void paintWindTempChart(QPainter& p, const QRectF& area, const WeatherField* wind, const WeatherField* temp,
                        int altitudeFt, const WeatherChartView& view);

// vertical profile (Flightlevel left, hPa right, wind barbs & temps, red flight path & waypoints).
void paintVerticalProfileChart(QPainter& p, const QRectF& area, const RouteCrossSection& section,
                               const RouteProfileView& profile, const WeatherChartView& view,
                               bool showWeatherOverlay = true);

// Interactive cursor tooltips (empty outside the chart plot).
QString describeRouteChart(const QPointF& at, const QRectF& area, const WeatherChartView& view);
QString describeSignificantWeatherChart(const QPointF& at, const QRectF& area, const SignificantWeather& wx,
                                        const WeatherChartView& view);
QString describeWindTempChart(const QPointF& at, const QRectF& area, const WeatherField* wind, const WeatherField* temp,
                              int altitudeFt, const WeatherChartView& view);
QString describeVerticalProfileChart(const QPointF& at, const QRectF& area, const RouteCrossSection& section);

} // namespace apron
