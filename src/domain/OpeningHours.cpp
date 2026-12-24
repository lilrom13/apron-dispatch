#include "OpeningHours.h"
#include "Daylight.h"
#include "Language.h"

#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>

namespace apron {

namespace {

int dayIndex(const QString& name) {
    static const QStringList days{"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
    return static_cast<int>(days.indexOf(name));
}

std::optional<OpeningHours::Edge> readEdge(const QString& text) {
    if (text == "SR") return OpeningHours::Edge{{}, 1};
    if (text == "SS") return OpeningHours::Edge{{}, 2};
    QString digits = text;
    digits.remove(':');
    if (digits.size() == 3) digits.prepend('0');
    // Midnight at the end of the day
    const QTime time = digits == "2400" ? QTime(0, 0) : QTime(digits.left(2).toInt(), digits.mid(2).toInt());
    return time.isValid() ? std::optional(OpeningHours::Edge{time, 0}) : std::nullopt;
}

} // namespace

std::optional<OpeningHours> parseOpeningHours(const QString& text) {
    static const QRegularExpression dash("\\s*[-\u2013]\\s*"), between("[,;\\s]+");
    static const QRegularExpression dayRange("^([A-Z]{3})(?:-([A-Z]{3}))?$"), hours("^(\\d{1,2}:?\\d{2}|SR|SS)-(\\d{1,2}:?\\d{2}|SR|SS)$");
    OpeningHours out;
    int days = 0;       // of the hours that follow; 0 = every day
    bool used = true;   // the last day names have hours
    for (const QString& part : text.trimmed().toUpper().replace(dash, "-").split(between, Qt::SkipEmptyParts)) {
        if (part == "H24" || part == "24H") {
            if (days == 0) out.always = true;
            else out.spans.append({days, {QTime(0, 0), 0}, {QTime(0, 0), 0}});
            used = true;
            continue;
        }
        if (const auto h = hours.match(part); h.hasMatch()) {
            const auto from = readEdge(h.captured(1)), to = readEdge(h.captured(2));
            if (!from || !to || (from->sun == to->sun && from->sun != 0)) return std::nullopt;
            out.spans.append({days == 0 ? 0x7f : days, *from, *to});
            used = true;
            continue;
        }
        const auto d = dayRange.match(part);
        const int first = d.hasMatch() ? dayIndex(d.captured(1)) : -1, last = d.captured(2).isEmpty() ? first : dayIndex(d.captured(2));
        if (first < 0 || last < 0) return std::nullopt;
        if (used) days = 0;
        used = false;
        for (int day = first;; day = (day + 1) % 7) {
            days |= 1 << day;
            if (day == last) break;
        }
    }
    if (!used || (!out.always && out.spans.isEmpty())) return std::nullopt;
    return out;
}

OpenState openState(const Airport& airport, const QDateTime& when) {
    OpenState state;
    if (!when.isValid() || airport.openingHours.trimmed().isEmpty()) return state;
    const auto hours = parseOpeningHours(airport.openingHours);
    if (!hours) return state;
    if (hours->always) {
        state.known = true;
        return state;
    }
    const auto zone = localZone(airport);
    if (!zone) return state;
    state.known = true;
    state.guessedZone = zone->guessed;

    const auto at = [&](QDate day, const OpeningHours::Edge& edge) {
        const QDateTime noon(day, QTime(12, 0), zone->zone);
        if (edge.sun == 0) return QDateTime(day, edge.time, zone->zone).toUTC();
        const SunTimes sun = sunTimes(airport.latitude, airport.longitude, noon);
        if (sun.riseUtc.isValid()) return edge.sun == 1 ? sun.riseUtc : sun.setUtc;
        // Light all day: from midnight to midnight. Dark all day: never.
        if (sun.upAllDay) return QDateTime(edge.sun == 1 ? day : day.addDays(1), QTime(0, 0), zone->zone).toUTC();
        return QDateTime();
    };
    struct Period { QDateTime from, to; };
    QList<Period> periods;
    const QDate today = when.toTimeZone(zone->zone).date();
    for (int d = -8; d <= 8; ++d) {
        const QDate day = today.addDays(d);
        for (const OpeningHours::Span& span : hours->spans) {
            if (!(span.days & (1 << (day.dayOfWeek() - 1)))) continue;
            Period p{at(day, span.from), at(day, span.to)};
            if (!p.from.isValid() || !p.to.isValid()) continue;
            if (p.to <= p.from) p.to = at(day.addDays(1), span.to);
            if (p.to.isValid()) periods << p;
        }
    }
    std::sort(periods.begin(), periods.end(), [](const Period& a, const Period& b) { return a.from < b.from; });
    QList<Period> joined; // Monday to midnight and Tuesday from midnight are one
    for (const Period& p : periods) {
        if (!joined.isEmpty() && p.from <= joined.last().to) joined.last().to = std::max(joined.last().to, p.to);
        else joined << p;
    }
    state.open = false;
    for (const Period& p : joined) {
        if (p.from <= when && when < p.to) {
            state.open = true;
            state.lastClose = {};
            state.closes = p.to;
            break;
        }
        if (p.to <= when) state.lastClose = p.to;
        else if (!state.nextOpen.isValid()) state.nextOpen = p.from;
    }
    return state;
}

QString openTimeText(const Airport& airport, const QDateTime& when) {
    const auto zone = localZone(airport);
    if (!zone || !when.isValid()) return {};
    const QDateTime local = when.toTimeZone(zone->zone);
    return tl("%1 %2 LOCAL (%3Z)").arg(textLocale().toString(local.date(), "ddd").toUpper(), local.toString("HH:mm"), when.toUTC().toString("HH:mm"));
}

} // namespace apron
