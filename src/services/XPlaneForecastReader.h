#pragma once

#include "domain/WeatherForecast.h"
#include "domain/WeatherLayers.h"

#include <QDateTime>
#include <QCache>
#include <QSharedPointer>
#include <QString>

namespace apron {

using WeatherForecastPtr = QSharedPointer<const WeatherForecast>;

// Valid time in a name like "GRIB-2026-12-15-21.00-ZULU-prcp.grib"; invalid for other names.
QDateTime forecastFileTime(const QString& fileName);

/**
 * Reads the world-wide rain and cloud forecast X-Plane 12 downloads for its real weather
 * ("Output/real weather/GRIB-*.grib", one set every three hours). It covers the whole route, where
 * X-Plane's live radar only reaches about 120 NM around the aircraft.
 */
class XPlaneForecastReader {
public:
    // The forecast closest to nowUtc, or null when there is none within three hours. The last one is
    // kept in memory until a closer or newer file appears.
    WeatherForecastPtr load(const QString& xplaneFolder, const QDateTime& nowUtc);

    // One map layer of the same forecast, or null when its file is missing. Not for the two rain layers,
    // which are drawn from load(). Read once, then kept until the forecast changes.
    WeatherFieldPtr loadField(const QString& xplaneFolder, const QDateTime& nowUtc, WeatherLayer layer, int level);

private:
    QString m_cachedKey;
    QString m_cachedFiles; // path of the forecast's files up to "-ZULU-"
    // Layer and level. Each takes megabytes, so only the last ones used stay in memory:
    // enough for one on the desktop, some on tablets and going back and forth.
    QCache<QPair<int, int>, WeatherFieldPtr> m_fields{4};
    WeatherForecastPtr m_cached;
};

} // namespace apron
