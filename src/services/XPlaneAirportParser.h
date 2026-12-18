#pragma once

#include "domain/Models.h"

#include <QHash>
#include <QIODevice>
#include <QList>
#include <QSet>
#include <QString>

namespace apron {

// Parses X-Plane apt.dat row 1300 (ramp starts / parking spots) and optional row 1301 (wingspan code)
// for the requested uppercase ICAO codes (or all airports if filterIcaos is empty).
QHash<QString, QList<ParkingSpot>> parseAptDatParkingSpots(QIODevice& device,
                                                           const QSet<QString>& filterIcaos = {});

// Scans X-Plane 12 Custom Scenery/*/Earth nav data/apt.dat (first, so custom airports win)
// and Global Scenery/Global Airports/Earth nav data/apt.dat for the requested ICAOs.
QHash<QString, QList<ParkingSpot>> loadXPlaneParkingSpots(const QString& configuredXPlaneFolder,
                                                          const QSet<QString>& icaos,
                                                          QString* errorOut = nullptr);

} // namespace apron
