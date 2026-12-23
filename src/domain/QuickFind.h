#pragma once

#include <QList>
#include <QString>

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

} // namespace apron
