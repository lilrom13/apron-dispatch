#pragma once

#include "domain/FlightTracking.h"
#include "domain/Models.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

namespace apron {

// ---- Pure raw METAR parsers for X-Plane 12 "Output/real weather/METAR-*.txt" & METAR.rwx ----

// Parses a single ICAO raw METAR line into StationWeather (wind, vis, ceiling, temp/dew, QNH, category).
// The report gives only the day of the month; month and year come from the time the reports are for.
StationWeather parseRawMetarLine(const QString& rawLine,
                                 const QDateTime& aroundUtc = QDateTime::currentDateTimeUtc());

// Parses an entire X-Plane real-weather METAR file. When filterIcaos is non-empty, only keeps
// stations in filterIcaos (fast scan over 8,000+ global stations).
QHash<QString, StationWeather> parseXPlaneMetarFile(
    const QByteArray& content,
    const QSet<QString>& filterIcaos = {},
    const QDateTime& aroundUtc = QDateTime::currentDateTimeUtc()
);

struct XPlaneRouteWeatherReport {
    QString sourceDescription;     // e.g. "X-Plane real weather, 15 Dec 2026 18:00Z"
    QString metarFilePath;
    QDateTime reportsUtc;          // the time the METAR file is for
    bool simulatorOwnWeather = false; // preset, controlpad or plugin weather: the real METARs do not apply
    QList<RouteWeatherStation> stations;
};

/**
 * Locates X-Plane 12 / 11 on disk (auto-detected via x-plane_install_12.txt or configured path)
 * and reads X-Plane's own downloaded METAR cache for airports along the route and around the aircraft.
 */
class XPlaneWeatherReader {
public:
    static QString detectXPlaneFolder(const QString& configuredFolder = {});
    // The METAR file for a moment: the last one before it, or else the first one after it, at most two
    // hours away. X-Plane also keeps files of other days, flown with the simulator's clock changed.
    static QString findXPlaneMetarFile(const QString& xplaneFolder, const QDateTime& whenUtc,
                                       QDateTime* fileTimeUtc = nullptr);

    // While connected every airport gets X-Plane's weather or none. Otherwise airports without a current
    // X-Plane report show the weather fetched for the mission.
    XPlaneRouteWeatherReport resolveRouteAndVicinityWeather(
        const QString& configuredXPlaneFolder,
        const Mission* mission,
        const QList<Airport>& directoryAirports,
        const XPlaneAircraftState* aircraft,
        bool connected,
        const QDateTime& weatherTimeUtc
    );

    // X-Plane's reports for these airports at a moment; without those that have none
    QHash<QString, StationWeather> reportsFor(const QString& configuredXPlaneFolder, const QSet<QString>& icaos, const QDateTime& weatherTimeUtc);

private:
    void readFile(const QString& metarFile);
    QString m_cachedFilePath;
    QDateTime m_cachedMtime;
    QByteArray m_cachedBytes;
};

} // namespace apron
