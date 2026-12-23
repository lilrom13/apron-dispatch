#pragma once

#include "Models.h"

#include <QDateTime>
#include <QTime>
#include <optional>

namespace apron {

// When an airport is open, in its local time, as the user types it:
// "06:00-23:00", "Mon-Fri 07:00-20:00, Sat 09:00-12:00 14:00-18:00", "SR-SS" (sunrise to sunset), "H24".
// "22:00-06:00" goes over midnight and counts to the day it starts on. A day without hours is closed.
struct OpeningHours {
    struct Edge {
        QTime time;
        int sun = 0; // 1 sunrise, 2 sunset, in place of the time
    };
    struct Span {
        int days = 0x7f; // bit 0 = Monday
        Edge from;
        Edge to;
    };
    bool always = false;
    QList<Span> spans;
};
std::optional<OpeningHours> parseOpeningHours(const QString& text);

struct OpenState {
    bool known = false;  // false without hours, or when the local time is not known
    bool open = true;
    bool guessedZone = false;
    QDateTime nextOpen;  // when closed: UTC, invalid when it does not open within a week
    QDateTime lastClose; // when closed: UTC, invalid when that was more than a week ago
    QDateTime closes;    // when open, unless always
};
OpenState openState(const Airport& airport, const QDateTime& when);
// "FRI 06:00 LOCAL (04:00Z)"
QString openTimeText(const Airport& airport, const QDateTime& when);

} // namespace apron
