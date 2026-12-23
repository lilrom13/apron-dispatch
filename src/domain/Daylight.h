#pragma once

#include "Models.h"

#include <QDateTime>
#include <QString>
#include <QTimeZone>
#include <optional>

namespace apron {

// Height of the sun over the horizon in degrees, without refraction. Good to a tenth of a degree.
double sunHeightDeg(double latDeg, double lonDeg, const QDateTime& when);
// Night as in the logbook: after the end of the civil twilight in the evening, before its start in the morning
bool isNight(double latDeg, double lonDeg, const QDateTime& when);

struct SunTimes {
    QDateTime riseUtc; // both empty where the sun does not rise or set that day
    QDateTime setUtc;
    bool upAllDay = false; // only then of use
};
// Of the day around the noon that is nearest to this time
SunTimes sunTimes(double latDeg, double lonDeg, const QDateTime& when);

// Minutes at night of a flight along the shortest way at a steady speed
int nightMinutes(const Airport& from, const Airport& to, const QDateTime& start, const QDateTime& end);

struct LocalZone {
    QTimeZone zone;
    bool guessed = false; // the country has several times: the one that fits the longitude
};
// The one entered for the airport, else from its country; none when that is not known
std::optional<LocalZone> localZone(const Airport& airport);

struct LocalTimes {
    QString time;  // "09:00 (UTC+1)", "ABOUT 09:00 (UTC-5)", empty when the zone is not known
    QString sun;   // "SUN 08:41-16:55 LOCAL" or "...Z", "NO SUNRISE TODAY"
    bool night = false;
};
LocalTimes localTimes(const Airport& airport, const QDateTime& when);
// "NIGHT, 21:40 (UTC+1), SUN 08:41-16:55 LOCAL"
QString localTimesText(const LocalTimes& times);

} // namespace apron
