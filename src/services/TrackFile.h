#pragma once

#include "domain/FlightTracking.h"
#include "domain/WeatherWatch.h"

#include <QList>
#include <QString>
#include <optional>

namespace apron {

// The flown track of one mission, in a small JSON file of its own next to the data file.
bool saveTrackFile(const QString& path, const QList<TrackPoint>& track, QString* error = nullptr, const FlightLog& log = {});
QList<TrackPoint> loadTrackFile(const QString& path); // by time; empty when there is none or it is damaged
QList<TrackPoint> parseTrack(const QByteArray& json);
FlightLog loadFlightLog(const QString& path); // of the same file; not known() in one of an older version
FlightLog parseFlightLog(const QByteArray& json);

// The flight that is being followed, kept while it is flown so that it survives a crash or a restart.
struct LiveRecording {
    LiveFlightMilestones milestones;
    QList<TrackPoint> track;
    QDateTime savedUtc;
    WeatherWatchState weatherWatch;
    FlightLog log;
};
bool saveLiveRecording(const QString& path, const LiveRecording& recording, QString* error = nullptr);
std::optional<LiveRecording> loadLiveRecording(const QString& path); // nothing when there is none or it is damaged

} // namespace apron
