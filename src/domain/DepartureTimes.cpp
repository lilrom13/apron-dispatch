#include "DepartureTimes.h"

#include <QSet>
#include <QTimeZone>
#include <algorithm>
#include <cstdlib>
#include <tuple>

namespace apron {

QList<QDateTime> departureTimesAround(const QDateTime& planned, int hoursBefore, int hoursAfter, int stepMin) {
    QList<QDateTime> out;
    if (!planned.isValid() || stepMin <= 0) return out;
    // On the full step: 08:00, 08:30, not 08:07
    const qint64 step = stepMin * 60, start = planned.toSecsSinceEpoch(), first = (start - hoursBefore * 3600) / step * step;
    for (qint64 t = first; t <= start + hoursAfter * 3600; t += step) {
        if (t > start && (out.isEmpty() || out.last() < planned)) out << planned;
        out << QDateTime::fromSecsSinceEpoch(t, QTimeZone::utc());
    }
    if (out.isEmpty() || out.last() < planned) out << planned;
    return out;
}

DepartureComparison compareDepartures(const Mission& mission, const Airport* dep, const Airport* arr, const QList<QDateTime>& times,
                                      const std::function<MissionMetrics(const Mission&)>& workOut) {
    DepartureComparison out;
    const QDateTime planned = parseUtcDateTime(mission.departureDateTimeUtc);
    QSet<QString> always;
    for (const QDateTime& time : times) {
        Mission then = mission;
        then.departureDateTimeUtc = time.toUTC().toString("yyyy-MM-ddTHH:mm");
        const MissionMetrics met = workOut(then);
        DepartureChoice c;
        c.etdUtc = time;
        c.etaUtc = met.etaUtc;
        c.planned = time == planned;
        if (dep) c.departure = localTimes(*dep, time);
        if (arr) c.arrival = localTimes(*arr, met.etaUtc);
        for (const auto& taf : {met.depForecast, met.arrForecast}) if (taf) c.forecast << taf->icao + " " + taf->planningCategory();
        QSet<QString> titles;
        for (const MissionAlert& a : met.alerts) {
            if (a.level == AlertLevel::Info) continue;
            c.alerts << a;
            titles << a.title;
        }
        if (out.choices.isEmpty()) always = titles;
        else always &= titles;
        out.choices << c;
    }
    if (out.choices.size() < 2) always.clear();
    out.always = always.values();
    out.always.sort();
    qint64 bestAway = 0;
    for (int i = 0; i < out.choices.size(); ++i) {
        DepartureChoice& c = out.choices[i];
        c.alerts.removeIf([&](const MissionAlert& a) { return always.contains(a.title); });
        c.dangers = static_cast<int>(std::count_if(c.alerts.cbegin(), c.alerts.cend(), [](const MissionAlert& a) { return a.level == AlertLevel::Danger; }));
        c.warnings = static_cast<int>(c.alerts.size()) - c.dangers;
        const qint64 away = planned.isValid() ? std::abs(planned.secsTo(c.etdUtc)) : i;
        const DepartureChoice* best = out.best < 0 ? nullptr : &out.choices[out.best];
        if (!best || std::tuple(c.dangers, c.warnings, away) < std::tuple(best->dangers, best->warnings, bestAway)) {
            out.best = i;
            bestAway = away;
        }
    }
    return out;
}

} // namespace apron
