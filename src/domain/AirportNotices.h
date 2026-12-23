#pragma once

#include "Models.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace apron {

struct MissionInputs;

extern const QString kClosesAirport; // "AIRPORT", in AirportNotice::closes

struct AirportNotices {
    QString icao;
    QString place; // "DEPARTURE", "ARRIVAL" or "ALTERNATE"
    bool closed = false;
    QList<AirportNotice> notices;
};

struct NoticeOf {
    QString icao;
    AirportNotice notice;
};

// Pasted NOTAMs in the ICAO form, one or many: A) the airport, B) and C) the times, E) the text. Other text around them is
// left out.
QList<NoticeOf> parseNotams(const QString& text);
// "09/27", kClosesAirport, or empty: only what is closed the whole time and for everybody closes something
QString closedBy(const QString& notamText);
// "2612251800", "2026-12-25T18:00:00Z" or seconds since 1970 as yyyy-MM-ddTHH:mm; empty for "PERM" and what is no time
QString noticeTime(const QString& text);

// In effect at this time or within the hour around it
bool isInEffect(const AirportNotice& notice, const QDateTime& when);
bool isOver(const AirportNotice& notice, const QDateTime& now);
// Those in effect, what closes something first
QList<AirportNotice> noticesAt(const Airport& airport, const QDateTime& when);
bool closesRunway(const AirportNotice& notice, const Runway& runway);
bool isClosedAt(const Airport& airport, const QDateTime& when); // the airport, or its last runway
// The airport with the runways closed that the notices close. One that is closed altogether keeps its runways, so that
// the figures of the plan stay.
Airport airportAt(const Airport& airport, const QDateTime& when);
// New ones replace those with the same number; those that are over go
QList<AirportNotice> mergeNotices(const QList<AirportNotice>& known, const QList<AirportNotice>& added, const QDateTime& now);
// For the briefing and the tablet: a long list is cut, with the number of the others
QStringList noticeLines(const AirportNotices& airport);
QString noticeText(const AirportNotice& notice); // "A1234/26, until 25 DEC 18:00Z: RWY 07/25 CLSD"

// Closes in dep, arr and alt what is closed when the flight is there; nothing for a mission that is over
void applyNotices(MissionInputs& inputs, const Mission& mission);

// For the flight; airports without a notice in effect are left out
QList<AirportNotices> noticesOf(const MissionInputs& inputs, const Mission& mission);

} // namespace apron
