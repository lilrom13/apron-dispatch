#pragma once

#include "Models.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>

namespace apron {

struct CalendarFlight {
    Mission mission;
    QString from; // "LFPB Paris Le Bourget"
    QString to;
    QString departureIcao;
    QString arrivalIcao;
    QString aircraft;
    QDateTime departure;
    QDateTime arrival;
};

// An iCalendar file (RFC 5545) that phones and calendar programs read. Importing it again moves the flights that were
// changed instead of adding them twice.
QByteArray calendarFile(const QList<CalendarFlight>& flights, const QString& airline, const QDateTime& nowUtc);

} // namespace apron
