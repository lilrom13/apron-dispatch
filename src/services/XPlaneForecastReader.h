#pragma once

#include "domain/WeatherForecast.h"
#include "domain/WeatherLayers.h"

#include <QCache>
#include <QDateTime>
#include <QSharedPointer>
#include <QString>

namespace apron {

using WeatherForecastPtr = QSharedPointer<const WeatherForecast>;

// Valid time in a name like "GRIB-2026-12-15-21.00-ZULU-prcp.grib"; invalid for other names.
QDateTime forecastFileTime(const QString& fileName);

// One loaded X-Plane GRIB forecast snapshot, together with its file prefix and freshness key.
struct ForecastEntry {
    WeatherForecastPtr forecast;
    QString filePrefix; // path up to "-ZULU-"
    QString key;        // file path + mtimes; changes when X-Plane rewrites the file

    bool isValid() const { return forecast != nullptr; }
};

// The forecasts immediately before (T0 <= nowUtc) and after (T1 > nowUtc) a given time.
struct ForecastPair {
    ForecastEntry before;        // F0 (valid at T0 <= nowUtc), or empty
    ForecastEntry after;         // F1 (valid at T1 > nowUtc), or empty
    bool partialFileSeen = false; // a closer file existed on disk but could not be read yet

    bool hasAny() const { return before.isValid() || after.isValid(); }
    bool hasBoth() const { return before.isValid() && after.isValid(); }
};

/**
 * Reads the world-wide rain, cloud, storm, turbulence, wind and temperature forecasts X-Plane 12
 * downloads for its real weather ("Output/real weather/GRIB-*.grib", one set every three hours).
 * Also accepts a directory containing GRIB-*.grib directly (for recorded-flight replay).
 */
class XPlaneForecastReader {
public:
    // The forecast closest to nowUtc, or null when there is none within three hours.
    WeatherForecastPtr load(const QString& xplaneFolder, const QDateTime& nowUtc);

    // The times there are files for, within a day of nowUtc, in order.
    static QList<QDateTime> times(const QString& xplaneFolder, const QDateTime& nowUtc);

    // One map layer of the closest forecast, or null when its file is missing.
    WeatherFieldPtr loadField(const QString& xplaneFolder, const QDateTime& nowUtc, WeatherLayer layer, int level);

    // The forecasts before and after nowUtc (within 6 hours), for time-interpolated weather watch.
    ForecastPair loadPair(const QString& xplaneFolder, const QDateTime& nowUtc);

    // One layer of a specific forecast entry (from loadPair), cached across both forecasts.
    WeatherFieldPtr loadField(const ForecastEntry& entry, WeatherLayer layer, int level);

private:
    ForecastEntry loadEntry(const QString& rainPath, const QString& cloudPath, const QDateTime& validUtc,
                            const QString& key);

    ForecastEntry m_lastClosest;
    QCache<QString, ForecastEntry> m_forecasts{6};
    // Keyed by "<entry.key>|<layer>|<level>"; large enough to hold layers from both F0 and F1 at once.
    QCache<QString, WeatherFieldPtr> m_fields{64};
};

} // namespace apron
