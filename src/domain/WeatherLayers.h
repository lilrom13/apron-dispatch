#pragma once

#include "WeatherForecast.h"

#include <QDateTime>
#include <QList>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

namespace apron {

inline constexpr int kTurbulenceLowestFt = 10000; // the first level of X-Plane's turbulence forecast

// What the map can show from X-Plane's world-wide forecast files.
enum class WeatherLayer { RainAndClouds, Rain, CloudCover, CloudTops, CloudBase, Storms, Turbulence, Visibility, Wind, Temperature };

// Values from `from` up to the next band share one colour.
struct LayerBand {
    float from = 0.0f;
    quint32 argb = 0; // 0: nothing is drawn
    QString label;    // empty: not in the legend
};

struct WeatherLayerInfo {
    WeatherLayer layer = WeatherLayer::RainAndClouds;
    QString id;   // for the web view
    QString name;
    QString unit;
    QStringList levels;    // cloud layers or altitudes to choose from; empty when there is only one
    int defaultLevel = 0;
    QList<LayerBand> bands; // ascending
    bool smooth = true;     // false: neighbouring points are not blended (a cloud top between 5,000 and 35,000 ft is neither)

    // Rain layers continue the live radar picture; the others replace it.
    bool continuesRadar() const { return layer == WeatherLayer::RainAndClouds || layer == WeatherLayer::Rain; }
    const LayerBand* band(float value) const; // null below the first band and for "no value"
    QString fullName(int level) const;        // "Cloud cover (Low)"
};

const QList<WeatherLayerInfo>& weatherLayers();
const WeatherLayerInfo& weatherLayerInfo(WeatherLayer layer);

// One layer at one level for the whole world. Points without a value (no cloud) are NaN.
struct WeatherField {
    WeatherLayer layer = WeatherLayer::CloudCover;
    int level = 0;
    QDateTime validUtc;
    ForecastGrid values; // in the unit of the layer; wind: speed
    ForecastGrid windEast;  // kt, towards east and north; wind only
    ForecastGrid windNorth;
    ForecastGrid stormBaseFt;  // storms only; `values` are the tops
    ForecastGrid stormCoverPct;
};
using WeatherFieldPtr = QSharedPointer<const WeatherField>;

// Pressure of the level of the wind and temperature layers in Pa; 0 for the surface.
int altitudeLevelPa(int level);
int nearestAltitudeLevel(int altitudeFt); // the level of those two layers closest to an altitude, without the surface
double turbulenceLevelPa(int level); // FL100 to FL450 in steps of 1,000 ft
double isaPressureAltitudeFt(double pressurePa);
double isaPressurePa(double altitudeFt);

// The turbulence level closest to an altitude, or -1 below and above the forecast.
int nearestTurbulenceLevel(double altitudeFt);
// "moderate, EDR 0.24"; no word below light.
QString describeTurbulence(double edr);

// Value at a coordinate as text: "35,000 ft", "270 deg / 85 kt", "none".
QString describeFieldValue(const WeatherField& field, double latDeg, double lonDeg);

} // namespace apron
