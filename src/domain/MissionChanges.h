#pragma once

#include "Models.h"

#include <QStringList>
#include <functional>

namespace apron {

// What an edit changed, for the history of the mission: "Departure 2026-12-20 09:00Z -> 10:30Z". Empty when nothing did
// that matters to the flight. `nameOf` gives the code of an airport or the tail number of an aircraft for an id.
QStringList describeChanges(const Mission& before, const Mission& after, const std::function<QString(const QString& id)>& nameOf);

// Adds an entry; the oldest ones go when there are too many.
void addToHistory(Mission& mission, const QStringList& what, const QString& by, const QDateTime& nowUtc);

} // namespace apron
