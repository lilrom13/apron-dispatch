#include "KneeboardData.h"
#include "domain/AirportRadio.h"
#include "domain/AirportNotices.h"
#include "domain/Daylight.h"
#include "domain/TechnicalLog.h"
#include "domain/Checklist.h"
#include "domain/MissionStatus.h"
#include "domain/NavLog.h"
#include "domain/RouteWeather.h"

#include <QJsonArray>

namespace apron {
namespace {

QString feet(int ft) { return QString("%1 ft").arg(ft); }

class Card {
public:
    explicit Card(const QString& title) { m_json["title"] = title; }
    void row(const QString& name, const QString& value) { m_rows.append(QJsonArray{name, value}); }
    void note(const QString& text) { m_json["note"] = text; }
    QJsonObject json() const {
        QJsonObject o = m_json;
        o["rows"] = m_rows;
        return o;
    }

private:
    QJsonObject m_json;
    QJsonArray m_rows;
};

QString runwayText(const RunwayPlan& runway, bool landing) {
    if (!runway.end) return "not known";
    return runway.end->ident + ", " + feet(landing ? runway.end->landingDistanceFt : runway.end->lengthFt);
}

QString surfaceText(const RunwayState& state, const RunwaySurfaceChoice& surface) {
    return runwayStateLabel(state, surface).toLower().replace("metar", "METAR").replace(" | ", ", ");
}

QString airTemperature(const TakeoffConditions& c) {
    return QString("%1 °C, pressure altitude %2 (%3)").arg(c.oatC).arg(feet(c.pressureAltFt), c.sourceLabel());
}

QString notCountedText(const QStringList& what) {
    return what.isEmpty() ? QString() : "Not counted, the aircraft file has no figures: " + what.join(", ") + ".";
}

Card flightCard(const Mission& m, const MissionInputs& in, const MissionMetrics& met) {
    Card c("Flight");
    if (in.ac) c.row("Aircraft", in.ac->tailNumber + ", " + in.ac->model);
    c.row("Departure", formatUtcDateTime(m.departureDateTimeUtc));
    if (!m.departureParking.isEmpty()) c.row("Departure stand", m.departureParking);
    if (!m.arrivalParking.isEmpty()) c.row("Arrival stand", m.arrivalParking);
    c.row("Time", formatDuration(met.estimatedMinutes) + (met.etaUtc.isValid() ? ", arrival " + formatUtcTimeOnly(met.etaUtc) : QString()));
    if (in.dep) c.row("Local at " + in.dep->icao, localTimesText(localTimes(*in.dep, parseUtcDateTime(m.departureDateTimeUtc))));
    if (in.arr && met.etaUtc.isValid()) c.row("Local at " + in.arr->icao, localTimesText(localTimes(*in.arr, met.etaUtc)));
    c.row("Distance", QString("%1 NM").arg(met.distanceNm));
    if (met.flightProfile) {
        const FlightProfile& p = *met.flightProfile;
        c.row("Cruise", QString("FL%1, %2 kt, %3").arg(p.cruiseAltitudeFt / 100, 3, 10, QChar('0')).arg(p.cruiseKtas).arg(flowText(p.cruiseFuelFlowLph)));
    }
    if (m.antiIce) c.row("Anti-ice", "on");
    if (in.alt) c.row("Alternate", QString("%1, %2 NM, %3").arg(in.alt->icao).arg(met.alternateDistanceNm).arg(formatDuration(met.alternateMinutes)));
    return c;
}

Card fuelCard(const MissionMetrics& met) {
    Card c("Fuel");
    const FuelPlan& f = met.fuel;
    c.row("To load", weightText(f.totalRequiredLbs));
    if (const QString uplift = describeUplift(f); !uplift.isEmpty()) c.row("Refuel", uplift);
    c.row("Taxi", weightText(f.taxiFuelLbs));
    c.row("Trip", weightText(f.tripFuelLbs));
    c.row("Contingency", weightText(f.contingencyFuelLbs));
    if (f.alternateFuelLbs > 0) c.row("Alternate", weightText(f.alternateFuelLbs));
    c.row("Reserve", weightText(f.reserveFuelLbs));
    if (f.extraFuelLbs > 0) c.row("Extra", weightText(f.extraFuelLbs));
    if (f.usableFuelLbs > 0) c.row("Tanks", weightText(f.usableFuelLbs));
    if (f.isCategoryEstimate) c.note("An estimate for the aircraft category.");
    return c;
}

Card weightCard(const WeightBalanceResult& wb) {
    Card c("Weights");
    for (const auto& [name, w] : {std::pair("Zero fuel", &wb.zeroFuel), {"Takeoff", &wb.takeoff}, {"Landing", &wb.landing}}) {
        c.row(name, weightText(w->weightLbs) + (w->limitLbs > 0 ? QString(" of %1").arg(shownWeight(w->limitLbs)) : QString()));
    }
    if (wb.cgComputed && wb.takeoff.cgArmIn) c.row("Takeoff CG", QString("%1 in").arg(*wb.takeoff.cgArmIn, 0, 'f', 1));
    return c;
}

Card tripCard(const QList<TripLeg>& trip, const QString& missionId) {
    Card c("Trip");
    for (const TripLeg& leg : trip) {
        c.row((leg.missionId == missionId ? "\u25B6 " : "") + leg.departureIcao + " - " + leg.arrivalIcao,
              QString("%1, %2 to %3").arg(leg.from.toString("dd MMM"), formatUtcTimeOnly(leg.from), formatUtcTimeOnly(leg.to)));
    }
    c.note(tripSummary(trip));
    return c;
}

Card navLogCard(const QList<NavLogRow>& log, bool withFuel, const QList<FlownPoint>& flown) {
    Card c("Nav log");
    const bool live = flown.size() == log.size() && !log.isEmpty();
    for (qsizetype i = 0; i < log.size(); ++i) {
        const NavLogRow& r = log[i];
        QStringList parts{formatLevel(r.altitudeFt)};
        if (!live) {
            parts << (r.etoUtc.isValid() ? formatUtcTimeOnly(r.etoUtc) : "+" + formatDuration(r.minutes));
            if (withFuel) parts << weightText(r.fuelLbs);
            c.row(r.ident, parts.join(", "));
            continue;
        }
        const FlownPoint& f = flown[i];
        if (f.skipped) {
            c.row("\u2013 " + r.ident, "left out");
            continue;
        }
        parts << minutesSinceTakeoff(f.minutes) + QString(" (%1 min)").arg(signedNumber(f.minutes - r.minutes));
        if (withFuel && f.fuelLbs > 0) parts << weightText(f.fuelLbs) + QString(" (%1)").arg(signedNumber(shownWeight(f.fuelLbs) - shownWeight(r.fuelLbs)));
        c.row((f.passed ? "\u2713 " : "") + r.ident, parts.join(", "));
    }
    c.note(live ? QString("Since takeoff. \u2713 as flown, the others as expected; in brackets against the plan.")
                : QString("Planned times from the ETD without taxi") + (withFuel ? ", and the fuel on board." : "."));
    return c;
}

Card takeoffCard(const Airport& dep, const MissionMetrics& met) {
    const TakeoffResult& to = *met.takeoff;
    Card c("Takeoff " + dep.icao);
    c.row("Runway", runwayText(met.depRunway, false));
    c.row("Air", airTemperature(met.takeoffConditions));
    c.row("Flaps", to.flaps + (to.antiIce ? ", anti-ice on" : ""));
    if (to.exceedsLimit) {
        c.row("No figures", to.limitReason);
    } else {
        c.row("V1 / VR / V2", QString("%1 / %2 / %3 kt").arg(to.v1Kias).arg(to.vrKias).arg(to.v2Kias));
        if (to.enrouteClimbKias > 0) c.row("Enroute climb", QString("%1 kt").arg(to.enrouteClimbKias));
        c.row("Field length", feet(to.fieldLengthFt));
        if (to.returnVrefKias > 0) c.row("Return VREF", QString("%1 kt").arg(to.returnVrefKias));
    }
    if (const QString state = surfaceText(to.runway, met.depSurface); !state.isEmpty()) c.row("Surface", state);
    if (!met.takeoffLimits.isEmpty()) {
        c.row("Highest weight", weightText(met.takeoffLimits.first().lbs) + " (" + met.takeoffLimits.first().reason.toLower() + ")");
    }
    if (met.climbOutPercent) c.row("One engine climb", QString("%1 %").arg(*met.climbOutPercent, 0, 'f', 1));
    c.note(notCountedText(to.notCounted));
    return c;
}

Card technicalLogCard(const QList<Defect>& defects, const QDate& on) {
    Card c("Technical log");
    for (const Defect& d : defects) c.row(toString(defectState(d, on)).toLower(), defectText(d, on));
    return c;
}

Card radioCard(const QList<AirportRadio>& radio) {
    Card c("Radio");
    for (const AirportRadio& r : radio) {
        QStringList lines;
        if (!r.line.isEmpty()) lines << QString(r.line).replace(" | ", "\n");
        if (!r.landingAid.isEmpty()) lines << QString("RWY %1: %2").arg(r.runway, r.landingAid);
        c.row(r.icao, lines.join("\n"));
    }
    return c;
}

Card forecastCard(const MissionInputs& in, const MissionMetrics& met) {
    Card c("Forecast");
    const struct { const Airport* airport; const std::optional<TafOutlook>& forecast; } all[] = {{in.dep, met.depForecast}, {in.arr, met.arrForecast}, {in.alt, met.altForecast}};
    for (const auto& a : all) {
        if (a.airport && a.forecast) c.row(a.airport->icao + " " + formatUtcTimeOnly(a.forecast->at), tafOutlookText(*a.forecast).replace("; ", "\n"));
    }
    c.note("From the TAF, for the planned times.");
    return c;
}

Card landingCard(const Airport& arr, const MissionMetrics& met) {
    const LandingResult& l = *met.landing;
    Card c("Landing " + arr.icao);
    c.row("Runway", runwayText(met.arrRunway, true));
    c.row("Air", airTemperature(met.landingConditions));
    c.row("Flaps", l.flaps);
    if (!l.hasFigures()) {
        c.row("No figures", l.limitReason);
    } else {
        c.row("VAPP / VREF", QString("%1 / %2 kt").arg(l.vappKias).arg(l.vrefKias));
        c.row("Landing distance", feet(l.distanceFt));
        c.row("Plan with", feet(l.planningDistanceFt));
    }
    if (const QString state = surfaceText(l.runway, met.arrSurface); !state.isEmpty()) c.row("Surface", state);
    if (l.weightLimitLbs) c.row("Highest weight", weightText(*l.weightLimitLbs));
    if (met.missedApproachPercent) c.row("One engine go-around", QString("%1 %").arg(*met.missedApproachPercent, 0, 'f', 1));
    c.note(notCountedText(l.notCounted));
    return c;
}

} // namespace

QJsonObject kneeboardJson(const Mission& mission, const MissionInputs& in, const MissionMetrics& met, bool withSheet,
                          const QString& checklists, const QString& checklistNote, const QList<FlownPoint>& flownPoints,
                          const QString& emergencies, const QString& emergencyNote) {
    QJsonArray cards;
    cards.append(flightCard(mission, in, met).json());
    if (in.dep && met.takeoff && met.takeoff->valid) cards.append(takeoffCard(*in.dep, met).json());
    if (in.arr && met.landing && met.landing->valid) cards.append(landingCard(*in.arr, met).json());
    if (in.ac && !unfixedDefects(*in.ac).isEmpty()) {
        cards.append(technicalLogCard(unfixedDefects(*in.ac), parseUtcDateTime(mission.departureDateTimeUtc).date()).json());
    }
    if (met.depForecast || met.arrForecast || met.altForecast) cards.append(forecastCard(in, met).json());
    if (const QList<AirportRadio> radio = radioOf(in, met); !radio.isEmpty()) cards.append(radioCard(radio).json());
    for (const AirportNotices& a : noticesOf(in, mission)) {
        Card c("Notices " + a.icao);
        if (a.closed) c.row("Airport", "CLOSED");
        for (const QString& line : noticeLines(a)) c.row(line.startsWith("CLOSED: ") ? "Closed" : "", line.startsWith("CLOSED: ") ? line.mid(8) : line);
        cards.append(c.json());
    }
    if (met.fuel.available) cards.append(fuelCard(met).json());
    if (met.wb.available) cards.append(weightCard(met.wb).json());
    if (!in.trip.isEmpty()) cards.append(tripCard(in.trip, mission.id).json());
    if (const QList<NavLogRow> log = buildNavLog(mission, in, met); !log.isEmpty()) cards.append(navLogCard(log, met.fuel.available, flownPoints).json());

    QJsonArray alerts;
    for (const MissionAlert& a : met.alerts) {
        const char* level = a.level == AlertLevel::Danger ? "danger" : a.level == AlertLevel::Warning ? "warning" : "info";
        alerts.append(QJsonArray{level, a.title, a.detail});
    }
    QJsonObject root{{"cards", cards}, {"alerts", alerts}};
    const auto add = [&](const char* key, const char* noteKey, const QString& text, const QString& note) {
        QJsonArray lists;
        for (const Checklist& list : parseChecklists(text)) {
            QJsonArray items;
            for (const ChecklistItem& item : list.items) {
                items.append(QJsonArray{withMissionFigures(item.text, mission, in, met), withMissionFigures(item.answer, mission, in, met)});
            }
            lists.append(QJsonObject{{"title", list.title}, {"items", items}});
        }
        if (lists.isEmpty()) return;
        root[key] = lists;
        if (!note.isEmpty()) root[noteKey] = note;
    };
    add("checklists", "checklistNote", checklists, checklistNote);
    add("emergencies", "emergencyNote", emergencies, emergencyNote);
    if (withSheet) root["sheet"] = buildPlainTextBriefing(mission, in, met);
    return root;
}

} // namespace apron
