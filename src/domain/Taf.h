#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

// What a part of a forecast says; what it does not mention is empty.
struct TafConditions {
    std::optional<int> windDirDegTrue; // empty when variable or not given
    std::optional<int> windKts;
    std::optional<int> gustKts;
    bool windVariable = false;
    std::optional<double> visibilitySm;
    QString visibilityText;            // as written: "3000", "P6SM", "CAVOK"
    std::optional<int> ceilingFt;      // lowest BKN, OVC or VV
    bool cloudsGiven = false;          // so an empty ceiling means that there is none
    bool weatherGiven = false;
    QStringList weather;               // "-RA", "BR", "TSRA"
    bool thunderstorm = false;         // TS or CB

    QString category() const; // VFR, MVFR, IFR, LIFR or empty
    bool operator==(const TafConditions&) const = default;
};

struct TafGroup {
    enum Kind { Base, From, Becoming, Temporary };
    Kind kind = Base;
    int probability = 0; // of PROB30 and PROB40
    QDateTime from;
    QDateTime to;
    TafConditions conditions;
};

struct Taf {
    QString icao;
    QDateTime from;
    QDateTime to;
    QList<TafGroup> groups; // the first one is the base
    bool isValid() const { return !groups.isEmpty(); }
};

// Days without a month are those nearest to `reference`. Not valid for a cancelled or an unreadable forecast.
Taf parseTaf(const QString& raw, const QDateTime& reference);

// The forecast for one moment.
struct TafOutlook {
    QString icao;
    QDateTime at;
    TafConditions expected;
    TafConditions possible; // with the TEMPO and PROB groups within an hour; the same as `expected` without them
    QString possibleKind;   // "TEMPO", "PROB30", "PROB40"; empty without
    bool worseIsPossible() const { return !possibleKind.isEmpty(); }
    // For an alternate it takes more than a 30 % chance
    const TafConditions& planning() const;
    QString planningCategory() const;
    bool alternateNeeded() const; // below 2,000 ft or 3 SM within an hour, as in most rules
};
std::optional<TafOutlook> tafAt(const Taf& taf, const QDateTime& at);

// "IFR, 310/12G22KT, 3000, BKN 800 FT, RA; TEMPO LIFR, ..."
QString tafOutlookText(const TafOutlook& outlook);

} // namespace apron
