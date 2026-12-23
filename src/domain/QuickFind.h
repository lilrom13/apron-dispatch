#pragma once

#include "Models.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

namespace apron {

struct FindItem {
    QString kind;   // "Mission", "Airport", "Aircraft", "Command"
    QString id;     // of the kind's own
    QString title;  // "VA-2612-005", "LFPB / LBG"
    QString detail; // "LFPB to LFMN, 15 Dec 2026, Scheduled"
};

// In lower case and without accents, so "cote" finds "Côte"
QString findKey(const QString& text);

// The items with every word of the query in their title or detail, the best first: a title that is or starts with the
// query, then words that start with it. Otherwise the order stays. An empty query finds everything.
QList<FindItem> quickFind(const QList<FindItem>& items, const QString& query, int most = 50);

// A flight typed in one line, in any order: "LFPB LSGG", "lbg gva tomorrow 14:00", "LFPB LSGG 24/12 0830 F-HVLD".
// The two airports of the directory are by ICAO or IATA code, the time is UTC. Without a day it is the next time that
// clock shows it, without a time an hour from now or later. Null when a word is none of these.
struct TypedFlight {
    QString departureAirportId;
    QString arrivalAirportId;
    QString aircraftId; // empty: not said
    QDateTime departureUtc;
};
std::optional<TypedFlight> readTypedFlight(const QString& text, const QList<Airport>& airports, const QList<Aircraft>& aircraft,
                                           const QDateTime& nowUtc);

} // namespace apron
