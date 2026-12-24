#include "QuickFind.h"

#include <QRegularExpression>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>

namespace apron {

QString findKey(const QString& text) {
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_KD)) {
        if (!c.isMark()) out += c.toLower();
    }
    return out;
}

QList<FindItem> quickFind(const QList<FindItem>& items, const QString& query, int most) {
    const QString wanted = findKey(query).simplified();
    if (wanted.isEmpty()) return items.first(std::min<qsizetype>(most, items.size()));
    const QStringList words = wanted.split(' ');
    const auto startsWord = [](const QString& text, const QString& word) {
        for (qsizetype i = text.indexOf(word); i >= 0; i = text.indexOf(word, i + 1)) {
            if (i == 0 || !text[i - 1].isLetterOrNumber()) return true;
        }
        return false;
    };
    QList<std::pair<int, const FindItem*>> found;
    for (const FindItem& item : items) {
        const QString title = findKey(item.title), all = title + ' ' + findKey(item.detail + ' ' + item.kind);
        int rank = title == wanted ? 0 : title.startsWith(wanted) ? 1 : 2;
        for (const QString& word : words) {
            if (!all.contains(word)) rank = -1;
            if (rank < 0) break;
            if (rank >= 2) rank = std::max(rank, startsWord(title, word) ? 2 : startsWord(all, word) ? 3 : 4);
        }
        if (rank >= 0) found.append({rank, &item});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QList<FindItem> out;
    for (const auto& [rank, item] : found.first(std::min<qsizetype>(most, found.size()))) out << *item;
    return out;
}

std::optional<TypedFlight> readTypedFlight(const QString& text, const QList<Airport>& airports, const QList<Aircraft>& aircraft,
                                           const QDateTime& nowUtc) {
    static const QRegularExpression clock("^([01]?\\d|2[0-3]):?([0-5]\\d)z?$"), dayMonth("^(\\d{1,2})[/.](\\d{1,2})$"),
        isoDay("^\\d{4}-\\d{2}-\\d{2}$");
    const auto airportOf = [&](const QString& word) -> const Airport* {
        for (const Airport& a : airports) if (findKey(a.icao) == word || (!a.iata.isEmpty() && findKey(a.iata) == word)) return &a;
        return nullptr;
    };
    const auto tailKey = [](const QString& tail) { return findKey(tail).remove('-').remove(' '); };
    TypedFlight out;
    std::optional<QTime> time;
    QDate day;
    const QDate today = nowUtc.date();
    for (const QString& word : findKey(text).simplified().split(' ', Qt::SkipEmptyParts)) {
        if (word == "to" || word == "vers" || word == ">" || word == "-" || word == "->") continue;
        // An aircraft and an airport are never mistaken for a time
        const auto plane = std::find_if(aircraft.cbegin(), aircraft.cend(), [&](const Aircraft& a) { return !a.tailNumber.isEmpty() && tailKey(a.tailNumber) == tailKey(word); });
        if (plane != aircraft.cend() && out.aircraftId.isEmpty()) {
            out.aircraftId = plane->id;
        } else if (const Airport* a = airportOf(word)) {
            if (out.departureAirportId.isEmpty()) out.departureAirportId = a->id;
            else if (out.arrivalAirportId.isEmpty()) out.arrivalAirportId = a->id;
            else return std::nullopt;
        } else if (const auto t = clock.match(word); t.hasMatch() && !time) {
            time = QTime(t.captured(1).toInt(), t.captured(2).toInt());
        } else if (!day.isValid() && (word == "today" || word == "tomorrow" || word == "aujourd'hui" || word == "demain")) {
            day = today.addDays(word == "tomorrow" || word == "demain" ? 1 : 0);
        } else if (!day.isValid() && isoDay.match(word).hasMatch()) {
            day = QDate::fromString(word, Qt::ISODate);
            if (!day.isValid()) return std::nullopt;
        } else if (const auto d = dayMonth.match(word); d.hasMatch() && !day.isValid()) {
            day = QDate(today.year(), d.captured(2).toInt(), d.captured(1).toInt());
            if (day.isValid() && day < today) day = QDate(today.year() + 1, day.month(), day.day());
            if (!day.isValid()) return std::nullopt;
        } else {
            return std::nullopt;
        }
    }
    if (out.arrivalAirportId.isEmpty()) return std::nullopt;
    if (!time) { // the next full hour that leaves an hour to prepare; on another day the same hour
        const QDateTime soon = nowUtc.addSecs(2 * 3600 - 1);
        time = QTime(soon.time().hour(), 0);
        if (!day.isValid()) day = soon.date();
    }
    const bool dayWasSaid = day.isValid();
    out.departureUtc = QDateTime(dayWasSaid ? day : today, *time, QTimeZone::utc());
    if (!dayWasSaid && out.departureUtc < nowUtc) out.departureUtc = out.departureUtc.addDays(1);
    return out;
}

} // namespace apron
