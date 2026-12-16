#pragma once

#include "domain/Models.h"

#include <QByteArray>
#include <QList>

namespace apron {

// Everybody who is on a mission, by name, with the details of the newest mission.
QList<Passenger> knownPassengers(const QList<Mission>& missions);

/**
 * A passenger list as CSV: one passenger per line, separated by comma, semicolon or tab. With a first line of column
 * names (name, first name, last name, role, document, baggage, weight, notes; also in other orders) or without one:
 * then the columns are name, role, document, baggage in kg, weight in kg, notes.
 */
QList<Passenger> parsePassengerCsv(const QByteArray& csv, QString* error = nullptr);

} // namespace apron
