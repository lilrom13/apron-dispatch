#include "AirportNotices.h"
#include "AviationCalc.h"
#include "MissionStatus.h"
#include "Language.h"

#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>

namespace apron {

const QString kClosesAirport = "AIRPORT";

namespace {
constexpr qint64 kAroundSec = 3600; // a flight is seldom to the minute
const QString kNoticeTime = "yyyy-MM-ddTHH:mm";

QDateTime timeOf(const QString& saved) { return parseUtcDateTime(saved); }

QString oneLine(const QString& text) { return text.simplified().left(1000); }

// "K" stands before the codes of the USA that a domestic NOTAM leaves out
QString icaoOf(const QString& code) { return code.size() == 3 ? "K" + code : code; }

NoticeOf made(const QString& icao, const QString& number, const QString& from, const QString& until, const QString& schedule, const QString& text) {
    NoticeOf n;
    n.icao = icao;
    n.notice.number = number;
    n.notice.fromUtc = noticeTime(from);
    n.notice.untilUtc = noticeTime(until);
    n.notice.text = oneLine((schedule.trimmed().isEmpty() ? QString() : "(" + schedule.trimmed() + ") ") + text);
    if (schedule.trimmed().isEmpty() || schedule.trimmed() == "H24") n.notice.closes = closedBy(n.notice.text);
    return n;
}
} // namespace

QString noticeTime(const QString& text) {
    const QString t = text.trimmed();
    static const QRegularExpression kDigits("^\\d{10,12}");
    if (const auto m = kDigits.match(t); m.hasMatch()) {
        const QString digits = m.captured(0);
        // Two digits of the year would be read as 1926
        const QDateTime at = digits.size() == 10 ? QDateTime::fromString("20" + digits, "yyyyMMddHHmm") : QDateTime::fromString(digits, "yyyyMMddHHmm");
        if (at.isValid() && at.date().year() >= 2020) return at.toString(kNoticeTime);
        if (digits.size() == 10) return QDateTime::fromSecsSinceEpoch(digits.toLongLong(), QTimeZone::utc()).toString(kNoticeTime);
        return {};
    }
    const QDateTime at = QDateTime::fromString(QString(t).replace(' ', 'T'), Qt::ISODate);
    if (!at.isValid()) return {};
    return (at.timeSpec() == Qt::LocalTime ? QDateTime(at.date(), at.time(), QTimeZone::utc()) : at.toUTC()).toString(kNoticeTime);
}

QString closedBy(const QString& notamText) {
    const QString text = notamText.toUpper().simplified();
    // For some aircraft, some of the time, or a part of it: that is for the reader to judge
    static const QRegularExpression kInPart(
        "\\b(EXC|EXCEPT|EXCEPTED|ONLY|BTN|BETWEEN|WINGSPAN|WINGSPANS|MTOW|MTOM|HEAVIER|PPR|DLY|DAILY|NIGHTLY|PARTIALLY|SHORTENED|"
        "\\d{4}-\\d{4})\\b|\\b(CLSD|CLOSED) (TO|FOR) (ACFT|AIRCRAFT|ALL|ACR|TFC|TRAFFIC|LDG|LANDING|LANDINGS|TKOF|TAKE|DEP|ARR|IFR|VFR|NON|NIGHT|HEL)");
    if (kInPart.match(text).hasMatch()) return {};
    static const QString kClosed = "(?: IS| ARE| WILL BE)? (?:CLSD|CLOSED|NOT AVBL|NOT AVAILABLE)\\b";
    static const QRegularExpression kAirport("(?:^|[.:;] ?)(?:AD|AERODROME|AIRPORT|AP)" + kClosed);
    if (kAirport.match(text).hasMatch()) return kClosesAirport;
    static const QString kOne = "\\d{2}[LRC]?(?: ?/ ?\\d{2}[LRC]?)?";
    static const QRegularExpression kRunways("(?:^|[.:;] ?)(?:RWY|RUNWAY|RWYS|RUNWAYS) (" + kOne + "(?:(?: ?, ?| AND | & )(?:RWY )?" + kOne + ")*)" + kClosed);
    static const QRegularExpression kEach(kOne);
    QStringList out;
    for (auto all = kRunways.globalMatch(text); all.hasNext();) {
        for (auto each = kEach.globalMatch(all.next().captured(1)); each.hasNext();) out << each.next().captured(0).remove(' ');
    }
    out.removeDuplicates();
    return out.join(", ");
}

QList<NoticeOf> parseNotams(const QString& pasted) {
    QString text = pasted.left(2'000'000).toUpper();
    text.remove('\r');
    QList<NoticeOf> out;

    static const QRegularExpression kPlace("(?:^|\\s|\\()A\\) ?([A-Z]{4}(?: [A-Z]{4}){0,9})(?=\\s|$)");
    static const QRegularExpression kNumber("([A-Z]\\d{4}/\\d{2}) NOTAM([NRC])");
    static const QRegularExpression kPlainNumber("\\b([A-Z]\\d{1,4}/\\d{2})\\b");
    static const QRegularExpression kFrom("\\bB\\) ?(\\d{10}|\\d{12})"), kUntil("\\bC\\) ?(\\d{10,12}|PERM|UFN)"), kWhen("\\bD\\) ?([^\\n]{1,200}?)\\s+E\\)");
    // The text goes on to the next item, the next NOTAM or the notes of the website
    static const QRegularExpression kEnd("\\n\\s*(?:[FG]\\) ?|CREATED:|SOURCE:|\\(?[A-Z]\\d{1,4}/\\d{2}\\b|Q\\) ?|!)|\\n\\s*\\n");
    struct Place { qsizetype at; qsizetype end; QStringList icaos; };
    QList<Place> places;
    for (auto all = kPlace.globalMatch(text); all.hasNext();) {
        const auto m = all.next();
        places << Place{m.capturedStart(), m.capturedEnd(), m.captured(1).split(' ', Qt::SkipEmptyParts)};
    }
    for (qsizetype i = 0; i < places.size(); ++i) {
        const QString before = text.mid(i > 0 ? places[i - 1].end : 0, places[i].at - (i > 0 ? places[i - 1].end : 0)).right(1000);
        const QString body = text.mid(places[i].end, (i + 1 < places.size() ? places[i + 1].at : text.size()) - places[i].end);
        QString number;
        bool cancels = false;
        for (auto all = kNumber.globalMatch(before); all.hasNext();) {
            const auto m = all.next();
            number = m.captured(1);
            cancels = m.captured(2) == "C";
        }
        if (cancels) continue;
        if (number.isEmpty()) {
            for (auto all = kPlainNumber.globalMatch(before); all.hasNext();) number = all.next().captured(1);
        }
        const qsizetype start = body.indexOf("E)");
        if (start < 0) continue;
        QString what = body.mid(start + 2, 5000);
        if (const auto end = kEnd.match(what); end.hasMatch()) what.truncate(end.capturedStart());
        what = what.trimmed();
        if (what.endsWith(')') && what.count(')') > what.count('(')) what.chop(1);
        if (what.isEmpty()) continue;
        const QString head = body.left(start + 2);
        for (const QString& icao : places[i].icaos) {
            out << made(icao, number, kFrom.match(head).captured(1), kUntil.match(head).captured(1), kWhen.match(head).captured(1), what);
        }
    }

    // As the FAA writes them: "!LAX 12/045 LAX RWY 07L/25R CLSD 2612010600-2612252359"
    static const QRegularExpression kDomestic("^ ?!([A-Z0-9]{3,4}) (\\d{1,2}/\\d{1,4}) ([A-Z0-9]{3,4}) ([^\\n]{1,1000}?) (\\d{10})-(\\d{10}|PERM)[A-Z]*\\s*$",
                                              QRegularExpression::MultilineOption);
    for (auto all = kDomestic.globalMatch(text); all.hasNext();) {
        const auto m = all.next();
        out << made(icaoOf(m.captured(3)), m.captured(2), m.captured(5), m.captured(6), {}, m.captured(4));
    }
    return out;
}

bool isInEffect(const AirportNotice& notice, const QDateTime& when) {
    if (!when.isValid()) return false;
    const QDateTime from = timeOf(notice.fromUtc), until = timeOf(notice.untilUtc);
    return (!from.isValid() || from.addSecs(-kAroundSec) <= when) && (!until.isValid() || until.addSecs(kAroundSec) >= when);
}

bool isOver(const AirportNotice& notice, const QDateTime& now) {
    const QDateTime until = timeOf(notice.untilUtc);
    return until.isValid() && until < now;
}

QList<AirportNotice> noticesAt(const Airport& airport, const QDateTime& when) {
    QList<AirportNotice> out;
    std::copy_if(airport.notices.cbegin(), airport.notices.cend(), std::back_inserter(out), [&](const AirportNotice& n) { return isInEffect(n, when); });
    std::stable_partition(out.begin(), out.end(), [](const AirportNotice& n) { return !n.closes.isEmpty(); });
    return out;
}

bool closesRunway(const AirportNotice& notice, const Runway& runway) {
    static const QRegularExpression kBetween("[\\s,/]+");
    if (notice.closes.isEmpty()) return false;
    if (notice.closes == kClosesAirport) return true;
    const QString le = normalizeRunwayIdent(runway.leIdent), he = normalizeRunwayIdent(runway.heIdent);
    const QStringList closed = notice.closes.split(kBetween, Qt::SkipEmptyParts);
    return std::any_of(closed.cbegin(), closed.cend(), [&](const QString& ident) {
        const QString end = normalizeRunwayIdent(ident);
        return !end.isEmpty() && (end == le || end == he);
    });
}

bool isClosedAt(const Airport& airport, const QDateTime& when) {
    const QList<AirportNotice> now = noticesAt(airport, when);
    if (std::any_of(now.cbegin(), now.cend(), [](const AirportNotice& n) { return n.closes == kClosesAirport; })) return true;
    const auto isOpen = [&](const Runway& r) {
        return !r.closed && std::none_of(now.cbegin(), now.cend(), [&](const AirportNotice& n) { return closesRunway(n, r); });
    };
    return !runwayEnds(airport).isEmpty() && std::none_of(airport.runways.cbegin(), airport.runways.cend(), isOpen);
}

Airport airportAt(const Airport& airport, const QDateTime& when) {
    Airport out = airport;
    if (isClosedAt(airport, when)) return out;
    for (const AirportNotice& n : noticesAt(airport, when)) {
        for (Runway& r : out.runways) r.closed = r.closed || closesRunway(n, r);
    }
    return out;
}

QList<AirportNotice> mergeNotices(const QList<AirportNotice>& known, const QList<AirportNotice>& added, const QDateTime& now) {
    QList<AirportNotice> out = known;
    for (const AirportNotice& n : added) {
        const auto same = std::find_if(out.begin(), out.end(), [&](const AirportNotice& k) {
            return n.number.isEmpty() ? k.text == n.text : k.number == n.number;
        });
        if (same == out.end()) out << n;
        else *same = n;
    }
    out.removeIf([&](const AirportNotice& n) { return isOver(n, now); });
    return out;
}

QString noticeText(const AirportNotice& notice) {
    QStringList head;
    if (!notice.number.isEmpty()) head << notice.number;
    if (const QDateTime until = timeOf(notice.untilUtc); until.isValid()) head << tl("until ") + textLocale().toString(until, "dd MMM HH:mm").toUpper() + "Z";
    return head.isEmpty() ? notice.text : head.join(", ") + tl(": ") + notice.text;
}

void applyNotices(MissionInputs& in, const Mission& mission) {
    const QDateTime etd = timeOf(mission.departureDateTimeUtc);
    if (!etd.isValid() || !isActiveStatus(mission.status)) return;
    int minutes = mission.estimatedFlightMinutes.value_or(0);
    if (minutes <= 0 && in.dep && in.arr) {
        const int cruiseKts = in.ac ? in.ac->cruiseSpeedKts : 0;
        minutes = cruiseKts > 0 ? estimateFlightMinutes(calculateDistanceNm(*in.dep, *in.arr), cruiseKts)
                                : estimateFlightMinutes(calculateDistanceNm(*in.dep, *in.arr));
    }
    in.arrivalGuessUtc = etd.addSecs(minutes * 60);
    const auto apply = [&](const Airport*& airport, const QDateTime& when) {
        if (!airport || airport->notices.isEmpty()) return;
        in.withNotices << std::make_shared<const Airport>(airportAt(*airport, when));
        airport = in.withNotices.last().get();
    };
    apply(in.dep, etd);
    apply(in.arr, in.arrivalGuessUtc);
    apply(in.alt, in.arrivalGuessUtc);
}

QList<AirportNotices> noticesOf(const MissionInputs& in, const Mission& mission) {
    QList<AirportNotices> out;
    const QDateTime etd = timeOf(mission.departureDateTimeUtc);
    const QDateTime eta = in.arrivalGuessUtc.isValid() ? in.arrivalGuessUtc : etd;
    const struct { const Airport* airport; QString place; QDateTime when; } all[] = {{in.dep, tl("DEPARTURE"), etd}, {in.arr, tl("ARRIVAL"), eta}, {in.alt, tl("ALTERNATE"), eta}};
    for (const auto& a : all) {
        if (!a.airport || (a.airport == in.arr && in.dep && in.dep->id == in.arr->id && a.place == tl("ARRIVAL"))) continue;
        const QList<AirportNotice> now = noticesAt(*a.airport, a.when);
        if (!now.isEmpty()) out << AirportNotices{a.airport->icao, a.place, isClosedAt(*a.airport, a.when), now};
    }
    return out;
}

QStringList noticeLines(const AirportNotices& airport) {
    constexpr qsizetype kMost = 12;
    QStringList out;
    for (const AirportNotice& n : airport.notices.mid(0, kMost)) out << (n.closes.isEmpty() ? QString() : tl("CLOSED: ")) + noticeText(n);
    if (airport.notices.size() > kMost) out << tl("and %1 more").arg(airport.notices.size() - kMost);
    return out;
}

} // namespace apron
