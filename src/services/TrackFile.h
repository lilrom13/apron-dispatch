#pragma once

#include "domain/FlightTracking.h"

#include <QList>
#include <QString>

namespace apron {

// The flown track of one mission, in a small JSON file of its own next to the data file.
bool saveTrackFile(const QString& path, const QList<TrackPoint>& track, QString* error = nullptr);
QList<TrackPoint> loadTrackFile(const QString& path); // by time; empty when there is none or it is damaged
QList<TrackPoint> parseTrack(const QByteArray& json);

} // namespace apron
