#include "CalendarFile.h"
#include "MissionStatus.h"
#include "Language.h"

namespace apron {
namespace {

QString escaped(QString text) {
    return text.replace('\\', "\\\\").replace(';', "\\;").replace(',', "\\,").replace("\r\n", "\n").replace('\r', '\n').replace('\n', "\\n");
}

// Lines end with CR LF and have at most 75 bytes; the rest goes on after a space. A character is never cut in two.
QByteArray line(const QString& text) {
    constexpr int kMostBytes = 75;
    QByteArray out;
    int used = 0;
    for (const uint c : text.toUcs4()) {
        const char32_t one = c;
        const QByteArray bytes = QString::fromUcs4(&one, 1).toUtf8();
        if (used + bytes.size() > kMostBytes) {
            out += "\r\n ";
            used = 1;
        }
        out += bytes;
        used += static_cast<int>(bytes.size());
    }
    return out + "\r\n";
}

QString stamp(const QDateTime& t) { return t.toUTC().toString("yyyyMMdd'T'HHmmss'Z'"); }

} // namespace

QByteArray calendarFile(const QList<CalendarFlight>& flights, const QString& airline, const QDateTime& nowUtc) {
    QByteArray out = line("BEGIN:VCALENDAR") + line("VERSION:2.0") + line("PRODID:-//Apron Dispatch//Schedule//EN") + line("CALSCALE:GREGORIAN") +
                     line("METHOD:PUBLISH") + line("X-WR-CALNAME:" + escaped(airline));
    for (const CalendarFlight& f : flights) {
        if (!f.departure.isValid() || !f.arrival.isValid()) continue;
        const Mission& m = f.mission;
        QStringList text{tl("%1 to %2").arg(f.from, f.to), tl("Aircraft: ") + (f.aircraft.isEmpty() ? tl("not chosen") : f.aircraft)};
        QStringList crew{m.captainName.trimmed(), m.firstOfficerName.trimmed()};
        crew.removeAll(QString());
        if (!crew.isEmpty()) text << tl("Crew: ") + crew.join(", ");
        text << tl("Passengers: %1").arg(m.passengers.size()) << tl("Status: ") + statusText(m.status);
        out += line("BEGIN:VEVENT") + line("UID:" + m.id + "@apron-dispatch") + line("DTSTAMP:" + stamp(nowUtc)) +
               line("DTSTART:" + stamp(f.departure)) + line("DTEND:" + stamp(f.arrival)) +
               line("SUMMARY:" + escaped(QString("%1 %2-%3").arg(m.missionCode, f.departureIcao, f.arrivalIcao))) +
               line("LOCATION:" + escaped(f.from)) + line("DESCRIPTION:" + escaped(text.join('\n'))) +
               line(m.status == MissionStatus::Draft ? "STATUS:TENTATIVE" : "STATUS:CONFIRMED") +
               line("END:VEVENT");
    }
    return out + line("END:VCALENDAR");
}

} // namespace apron
