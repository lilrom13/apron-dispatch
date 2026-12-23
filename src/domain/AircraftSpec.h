#pragma once

#include "Models.h"
#include "PerformanceTables.h"

#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

// What an aircraft is planned with. One rule for every figure: the value entered for the tail wins; when it is
// 0 or empty, the aircraft file of its type gives it; when the file has none either, an estimate is used (for
// the category, or max payload worked out as MZFW - BOW), and the briefing says so.

enum class ValueSource { None, Tail, File, Estimate };

QString valueSourceLabel(ValueSource source); // "", "tail", "aircraft file", "estimate"

struct AircraftSources {
    ValueSource category = ValueSource::None;
    ValueSource maxPassengers = ValueSource::None;
    ValueSource maxPayloadKg = ValueSource::None;
    ValueSource cruiseSpeedKts = ValueSource::None;
    ValueSource maxRangeNm = ValueSource::None;
    ValueSource minRunwayFt = ValueSource::None;
    ValueSource maxCrosswindKts = ValueSource::None; // None: the common planning limit is used
    ValueSource maxTailwindKts = ValueSource::None;
    ValueSource bowLbs = ValueSource::None;
    ValueSource maxRampLbs = ValueSource::None;
    ValueSource mtowLbs = ValueSource::None;
    ValueSource mlwLbs = ValueSource::None;
    ValueSource mzfwLbs = ValueSource::None;
};

struct ResolvedAircraft {
    Aircraft aircraft; // a copy, with every figure filled in as far as it is known
    AircraftSources sources;
};

ResolvedAircraft resolveAircraft(const Aircraft& ac, const PerformanceTables* tables);

// The same without the sources: what the alerts, the briefing and the fleet table use.
inline Aircraft effectiveAircraft(const Aircraft& ac, const PerformanceTables* tables) {
    return resolveAircraft(ac, tables).aircraft;
}

inline std::optional<Aircraft> effectiveAircraft(const Aircraft* ac, const PerformanceTables* tables) {
    return ac ? std::optional<Aircraft>(effectiveAircraft(*ac, tables)) : std::nullopt;
}

// The aircraft that is loaded in X-Plane, as its maker built it
struct SimAircraft {
    QString type;      // ICAO, empty when it does not say
    int emptyLbs = 0;  // without crew, load and fuel; 0 = not known
    int maxLbs = 0;    // the takeoff weight
};

// Where the aircraft in X-Plane is another one than planned: its type and its weights. In sentences, the gravest first.
QStringList differencesFromSim(const Aircraft& planned, const SimAircraft& sim);

// The figures the aircraft file alone gives (without the tail's own values): what the dialog shows as "From file".
ResolvedAircraft aircraftFileDefaults(const Aircraft& identity, const PerformanceTables* tables);

} // namespace apron
