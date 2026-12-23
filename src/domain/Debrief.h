#pragma once

#include "AviationCalc.h"
#include "FlightTracking.h"

#include <QList>
#include <QString>
#include <optional>

namespace apron {

enum class DebriefTone { Plain, Good, Bad };

// One line of the comparison; an empty text means that there is nothing to say.
struct DebriefRow {
    QString item;
    QString planned;
    QString flown;
    QString difference;
    DebriefTone tone = DebriefTone::Plain;
};

struct DebriefSection {
    QString title;
    QList<DebriefRow> rows;
    QString note;
};

struct DebriefPhase {
    QString name;
    qint64 fromSec = 0; // the PC's clock, as in the track
    qint64 toSec = 0;
    double nm = 0.0;
    std::optional<int> fuelLbs;
    int minutes() const { return static_cast<int>((toSec - fromSec + 30) / 60); }
};

QString lateOrEarly(int minutes); // "12 min LATE", "ON TIME"

// How the passengers liked the flight, 0 to 100, with what they noticed
struct PassengerRating {
    struct Remark {
        QString what, how;
        int points = 0; // taken away, or given
    };
    int points = 0;
    QList<Remark> remarks;
};
QString starsText(double points); // "4.5 of 5"

struct Debrief {
    static constexpr int kOnTimeMinutes = 15;     // as airlines count punctuality
    static constexpr int kSameFlightMinutes = 180; // further from the ETD it was flown at another time on purpose

    bool available = false;
    bool measured = false; // the flight was recorded with the figures of this version
    QString headline;
    std::optional<int> departureDelayMin; // positive = late; empty when flown at another time
    std::optional<int> arrivalDelayMin;
    std::optional<int> landingFpm;
    std::optional<PassengerRating> passengers; // with passengers, when the flight was followed
    QList<DebriefSection> sections;
    QList<DebriefPhase> phases;
    QString phaseNote;
    int reserveLbs = 0; // the plan's final reserve, 0 = no fuel plan
};

// Compares a completed mission with its plan. An older or a hand-written record gives what it has.
// `departure` and `arrival` can be null. `arrival` is where it landed; after a diversion `plannedArrivalIcao` says where
// it was to land.
Debrief buildDebrief(const Mission& mission, const MissionMetrics& plan, const Airport* departure, const Airport* arrival,
                     const QList<TrackPoint>& track, const FlightLog& log, const QString& plannedArrivalIcao = {});
QString debriefText(const Debrief& debrief);

// Climb, cruise and descent between takeoff and landing. No cruise when the flight never levelled off high up.
QList<DebriefPhase> flightPhases(const QList<TrackPoint>& track, qint64 takeoffSec, qint64 landingSec);
// `arrivalDelayMin` as in the debrief. Nothing without passengers or without a landing that was measured.
std::optional<PassengerRating> ratePassengers(const Mission& mission, const FlightLog& log, std::optional<int> arrivalDelayMin, bool diverted);
// Transport aircraft are built for 10 ft/s at the highest landing weight and 6 ft/s above it (CS 25.473).
inline constexpr double kFirmLandingFpm = 360.0, kHardLandingFpm = 600.0;
// "SMOOTH", "NORMAL", "FIRM" or "HARD". Heavier than the landing limit, an aircraft is built for less.
QString describeLanding(double rateFpm, bool overLandingWeight = false);

} // namespace apron
