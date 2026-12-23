#include "NextStep.h"
#include "MissionStatus.h"

namespace apron {

NextStep nextStepOf(const Mission& m, const MissionInputs& in, const MissionMetrics& met, const QDateTime& nowUtc) {
    const auto edit = [](const QString& text) { return NextStep{NextStep::Edit, {}, text, "Edit..."}; };
    const auto change = [&m](MissionStatus to, const QString& text) {
        return NextStep{NextStep::ChangeStatus, to, text, transitionActionLabel(m.status, to)};
    };
    if (m.status == MissionStatus::Cancelled) return change(MissionStatus::Draft, "Cancelled.");
    if (m.status == MissionStatus::Completed) return {NextStep::Debrief, {}, "Flown and in the logbook.", "Debrief..."};
    if (m.status == MissionStatus::InFlight) {
        return {NextStep::PostFlight, {}, "In flight. With X-Plane connected it completes by itself at the stand, else enter the times and the fuel.", "Post-Flight..."};
    }

    if (!in.dep || !in.arr) return edit(!in.dep && !in.arr ? "Choose the airports." : in.dep ? "Choose the arrival." : "Choose the departure.");
    if (!in.ac) return edit("Choose an aircraft.");
    const QDateTime departure = parseUtcDateTime(m.departureDateTimeUtc);
    if (!departure.isValid()) return edit("Choose the departure time.");
    constexpr qint64 kLongPastSec = 6 * 3600;
    if (m.status != MissionStatus::Released && departure.secsTo(nowUtc) > kLongPastSec) return edit("The departure time has passed: choose a new one, or cancel the mission.");
    if (m.captainName.trimmed().isEmpty()) return edit("Name the captain.");
    for (const MissionAlert& a : met.alerts) {
        if (a.level == AlertLevel::Danger) return edit(QString("Solve %1: %2").arg(a.title, a.detail));
    }
    if (!m.proposedRoute.hasRoute && in.dep->id != in.arr->id) return edit("Attach a route: without one the fuel is for the straight line.");

    constexpr qint64 kWeatherAheadSec = 24 * 3600; // earlier it says nothing about the flight
    const bool soon = nowUtc.secsTo(departure) < kWeatherAheadSec;
    const bool noWeather = m.weather.stations.isEmpty(), oldWeather = isWeatherStale(m.weather, nowUtc);
    const bool over = departure < nowUtc; // the weather of now is not the one of that flight
    if (soon && noWeather) return {NextStep::FetchWeather, {}, "Fetch the weather.", "Fetch Weather"};
    if (soon && oldWeather && !over) return {NextStep::FetchWeather, {}, "The weather is old: fetch it again.", "Fetch Weather"};

    switch (m.status) {
        case MissionStatus::Released: return change(MissionStatus::InFlight, "Ready to fly. With X-Plane connected it departs by itself.");
        case MissionStatus::Briefed: return change(MissionStatus::Released, "Signed: read the briefing with the crew, then release the flight.");
        case MissionStatus::Draft:
            if (!soon) return change(MissionStatus::Scheduled, "The plan is complete: put it on the schedule.");
            [[fallthrough]];
        default:
            if (!soon) return {NextStep::Nothing, {}, QString("Planned. Next: the weather and the signature, from %1.").arg(departure.addSecs(-kWeatherAheadSec).toString("yyyy-MM-dd HH:mm") + "Z"), {}};
            return change(MissionStatus::Briefed, "The plan is complete: sign the briefing.");
    }
}

} // namespace apron
