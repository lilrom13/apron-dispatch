#pragma once

#include "domain/FlightTracking.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace apron {

// A flown track for other programs: GPX for map programs and flight log sites, KML for Google Earth.
QByteArray trackAsGpx(const QList<TrackPoint>& track, const QString& name);
QByteArray trackAsKml(const QList<TrackPoint>& track, const QString& name, const QString& description);

// The format is that of the file name's ending: .kml, else GPX.
bool exportTrack(const QString& path, const QList<TrackPoint>& track, const QString& name, const QString& description, QString* error = nullptr);

} // namespace apron
