#pragma once

#include "domain/Models.h"

#include <QHash>
#include <QIODevice>
#include <QList>
#include <QSet>
#include <QString>

namespace apron {

// What X-Plane knows about an airport and the directory does not
struct XPlaneAirport {
    QList<ParkingSpot> stands;
    QList<RadioFrequency> frequencies;
    QList<LandingAid> landingAids; // from the navigation data, the others from the scenery
};

// Parses X-Plane apt.dat: row 1300 (ramp starts / parking spots) with the optional row 1301 (wingspan code), and the
// radio frequencies (1050 to 1056, in older files 50 to 56), for the requested uppercase ICAO codes (or all airports
// if filterIcaos is empty). Airports without any of it are left out.
QHash<QString, XPlaneAirport> parseAptDat(QIODevice& device, const QSet<QString>& filterIcaos = {});

// The localizers in X-Plane's earth_nav.dat, by airport
QHash<QString, QList<LandingAid>> parseLandingAids(const QByteArray& earthNav, const QSet<QString>& icaos);

// Scans X-Plane 12 Custom Scenery/*/Earth nav data/apt.dat (first, so custom airports win)
// and Global Scenery/Global Airports/Earth nav data/apt.dat for the requested ICAOs.
QHash<QString, XPlaneAirport> loadXPlaneAirports(const QString& configuredXPlaneFolder, const QSet<QString>& icaos, QString* errorOut = nullptr);

} // namespace apron
