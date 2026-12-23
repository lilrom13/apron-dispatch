#include "MissionChanges.h"
#include "AviationCalc.h"
#include "RunwayPlanning.h"

namespace apron {

QStringList describeChanges(const Mission& before, const Mission& after, const std::function<QString(const QString&)>& nameOf) {
    QStringList out;
    const auto change = [&out](const QString& what, const QString& was, const QString& is) {
        if (was != is) out << QString("%1 %2 -> %3").arg(what, was.isEmpty() ? "none" : was, is.isEmpty() ? "none" : is);
    };
    const auto named = [&](const QString& what, const QString& was, const QString& is) {
        if (was != is) change(what, was.isEmpty() ? QString() : nameOf(was), is.isEmpty() ? QString() : nameOf(is));
    };
    const auto number = [&](const QString& what, int was, int is, const QString& unit) {
        change(what, was > 0 ? QString::number(was) + unit : QString(), is > 0 ? QString::number(is) + unit : QString());
    };
    change("Status", toString(before.status), toString(after.status));
    change("Code", before.missionCode, after.missionCode);
    named("From", before.departureAirportId, after.departureAirportId);
    named("To", before.arrivalAirportId, after.arrivalAirportId);
    named("Alternate", before.alternateAirportId, after.alternateAirportId);
    named("Aircraft", before.aircraftId, after.aircraftId);
    change("Departure", formatUtcDateTime(before.departureDateTimeUtc), formatUtcDateTime(after.departureDateTimeUtc));
    number("Flight time", before.estimatedFlightMinutes.value_or(0), after.estimatedFlightMinutes.value_or(0), " min");
    change("Captain", before.captainName.trimmed(), after.captainName.trimmed());
    change("First officer", before.firstOfficerName.trimmed(), after.firstOfficerName.trimmed());
    const auto passengers = [](const Mission& m) {
        QStringList names;
        for (const Passenger& p : m.passengers) names << QString("%1|%2|%3").arg(p.fullName).arg(p.weightKg).arg(p.baggageKg);
        return names;
    };
    if (before.passengers.size() != after.passengers.size()) {
        change("Passengers", QString::number(before.passengers.size()), QString::number(after.passengers.size()));
    } else if (passengers(before) != passengers(after)) {
        out << "Passenger list";
    }
    number("Cargo", shownLoad(before.payload.hasPayload ? before.payload.weightKg : 0), shownLoad(after.payload.hasPayload ? after.payload.weightKg : 0), " " + loadUnitName());
    const auto route = [](const ProposedRoute& r) { return r.hasRoute ? r.routeString.simplified() : QString(); };
    if (route(before.proposedRoute) != route(after.proposedRoute)) {
        out << (after.proposedRoute.hasRoute ? before.proposedRoute.hasRoute ? "Other route" : "Route attached" : "Route removed");
    }
    number("Cruise", before.proposedRoute.cruisingAltFt, after.proposedRoute.cruisingAltFt, " ft");
    change("Departure runway", normalizeRunwayIdent(before.departureRunway), normalizeRunwayIdent(after.departureRunway));
    change("Arrival runway", normalizeRunwayIdent(before.arrivalRunway), normalizeRunwayIdent(after.arrivalRunway));
    change("Takeoff flaps", before.takeoffFlaps, after.takeoffFlaps);
    change("Landing flaps", before.landingFlaps, after.landingFlaps);
    change("Departure surface", before.departureSurface, after.departureSurface);
    change("Arrival surface", before.arrivalSurface, after.arrivalSurface);
    if (before.antiIce != after.antiIce) out << (after.antiIce ? "Anti-ice on" : "Anti-ice off");
    number("Extra fuel", shownWeight(before.extraFuelLbs), shownWeight(after.extraFuelLbs), " " + weightUnitName());
    if (before.postFlight.recorded && after.postFlight.recorded &&
        (before.postFlight.offBlockUtc != after.postFlight.offBlockUtc || before.postFlight.onBlockUtc != after.postFlight.onBlockUtc ||
         before.postFlight.fuelOutLbs != after.postFlight.fuelOutLbs || before.postFlight.fuelInLbs != after.postFlight.fuelInLbs)) {
        out << "Post-flight record corrected";
    }
    return out;
}

void addToHistory(Mission& mission, const QStringList& what, const QString& by, const QDateTime& nowUtc) {
    if (what.isEmpty()) return;
    constexpr qsizetype kMostEntries = 60;
    mission.history.append({nowUtc.toString("yyyy-MM-ddTHH:mm"), by.trimmed(), what.join("; ")});
    if (mission.history.size() > kMostEntries) mission.history.removeAt(1); // who added it stays
}

} // namespace apron
