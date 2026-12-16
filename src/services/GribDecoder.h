#pragma once

#include "domain/WeatherForecast.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <functional>

namespace apron {

struct GribField {
    int discipline = 0;
    int category = 0;
    int parameter = 0;
    int levelType = 0;    // WMO code table 4.5
    double level = 0.0;   // pressure in Pa, height in m, ...
    bool average = false; // over the hours before validUtc, not at that moment
    QDateTime validUtc;
    ForecastGrid grid;
};

/**
 * Decodes the WMO GRIB2 messages of one file. `wanted` sees each field before its values are unpacked;
 * refusing the ones that are not needed saves most of the time.
 *
 * Covers what X-Plane's weather files use: regular lat/lon grids (template 3.0), forecasts at a
 * point in time or over a period (4.0, 4.8), complex packing with spatial differencing (5.3), JPEG 2000
 * (5.40, the turbulence and storm files) and bitmaps (points without a value become NaN). Other messages
 * are skipped. Damaged or truncated files yield the messages before the damage.
 */
QList<GribField> decodeGribFile(const QByteArray& bytes, const std::function<bool(const GribField&)>& wanted = {});

} // namespace apron
