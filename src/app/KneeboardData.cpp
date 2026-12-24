#include "KneeboardData.h"
#include "domain/AirportRadio.h"
#include "domain/AirportNotices.h"
#include "domain/Daylight.h"
#include "domain/TechnicalLog.h"
#include "domain/Checklist.h"
#include "domain/MissionStatus.h"
#include "domain/NavLog.h"
#include "domain/RouteWeather.h"
#include "domain/Language.h"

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
    if (!runway.end) return tl("not known");
    return runway.end->ident + ", " + feet(landing ? runway.end->landingDistanceFt : runway.end->lengthFt);
}

QString surfaceText(const RunwayState& state, const RunwaySurfaceChoice& surface) {
    return runwayStateLabel(state, surface).toLower().replace("metar", "METAR").replace(" | ", ", ");
}

QString airTemperature(const TakeoffConditions& c) {
    return tl("%1 °C, pressure altitude %2 (%3)").arg(c.oatC).arg(feet(c.pressureAltFt), c.sourceLabel());
}

QString notCountedText(const QStringList& what) {
    return what.isEmpty() ? QString() : tl("Not counted, the aircraft file has no figures: ") + what.join(", ") + ".";
}

Card flightCard(const Mission& m, const MissionInputs& in, const MissionMetrics& met) {
    Card c(tl("Flight"));
    if (in.ac) c.row(tl("Aircraft"), in.ac->tailNumber + ", " + in.ac->model);
    c.row(tl("Departure"), formatUtcDateTime(m.departureDateTimeUtc));
    if (!m.departureParking.isEmpty()) c.row(tl("Departure stand"), m.departureParking);
    if (!m.arrivalParking.isEmpty()) c.row(tl("Arrival stand"), m.arrivalParking);
    c.row(tl("Time", "clock"), formatDuration(met.estimatedMinutes) + (met.etaUtc.isValid() ? tl(", arrival ") + formatUtcTimeOnly(met.etaUtc) : QString()));
    if (in.dep) c.row(tl("Local at ") + in.dep->icao, localTimesText(localTimes(*in.dep, parseUtcDateTime(m.departureDateTimeUtc))));
    if (in.arr && met.etaUtc.isValid()) c.row(tl("Local at ") + in.arr->icao, localTimesText(localTimes(*in.arr, met.etaUtc)));
    c.row("Distance", QString("%1 NM").arg(met.distanceNm));
    if (met.flightProfile) {
        const FlightProfile& p = *met.flightProfile;
        c.row(tl("Cruise"), QString("FL%1, %2 kt, %3").arg(p.cruiseAltitudeFt / 100, 3, 10, QChar('0')).arg(p.cruiseKtas).arg(flowText(p.cruiseFuelFlowLph)));
    }
    if (m.antiIce) c.row(tl("Anti-ice"), tl("on"));
    if (in.alt) c.row(tl("Alternate"), QString("%1, %2 NM, %3").arg(in.alt->icao).arg(met.alternateDistanceNm).arg(formatDuration(met.alternateMinutes)));
    return c;
}

Card fuelCard(const MissionMetrics& met) {
    Card c(tl("Fuel"));
    const FuelPlan& f = met.fuel;
    c.row(tl("To load"), weightText(f.totalRequiredLbs));
    if (const QString uplift = describeUplift(f); !uplift.isEmpty()) c.row(tl("Refuel"), uplift);
    c.row(tl("Taxi"), weightText(f.taxiFuelLbs));
    c.row(tl("Trip"), weightText(f.tripFuelLbs));
    c.row(tl("Contingency"), weightText(f.contingencyFuelLbs));
    if (f.alternateFuelLbs > 0) c.row(tl("Alternate"), weightText(f.alternateFuelLbs));
    c.row(tl("Reserve"), weightText(f.reserveFuelLbs));
    if (f.extraFuelLbs > 0) c.row(tl("Extra"), weightText(f.extraFuelLbs));
    if (f.usableFuelLbs > 0) c.row(tl("Tanks"), weightText(f.usableFuelLbs));
    if (f.isCategoryEstimate) c.note(tl("An estimate for the aircraft category."));
    return c;
}

Card weightCard(const WeightBalanceResult& wb) {
    Card c(tl("Weights"));
    for (const auto& [name, w] : {std::pair(tl("Zero fuel"), &wb.zeroFuel), {tl("Takeoff"), &wb.takeoff}, {tl("Landing"), &wb.landing}}) {
        c.row(name, weightText(w->weightLbs) + (w->limitLbs > 0 ? tl(" of %1").arg(shownWeight(w->limitLbs)) : QString()));
    }
    if (wb.cgComputed && wb.takeoff.cgArmIn) c.row(tl("Takeoff CG"), QString("%1 in").arg(*wb.takeoff.cgArmIn, 0, 'f', 1));
    return c;
}

Card tripCard(const QList<TripLeg>& trip, const QString& missionId) {
    Card c(tl("Trip"));
    for (const TripLeg& leg : trip) {
        c.row((leg.missionId == missionId ? "\u25B6 " : "") + leg.departureIcao + " - " + leg.arrivalIcao,
              tl("%1, %2 to %3").arg(textLocale().toString(leg.from, "dd MMM"), formatUtcTimeOnly(leg.from), formatUtcTimeOnly(leg.to)));
    }
    c.note(tripSummary(trip));
    return c;
}

Card navLogCard(const QList<NavLogRow>& log, bool withFuel, const QList<FlownPoint>& flown) {
    Card c(tl("Nav log"));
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
            c.row("\u2013 " + r.ident, tl("left out"));
            continue;
        }
        parts << minutesSinceTakeoff(f.minutes) + QString(" (%1 min)").arg(signedNumber(f.minutes - r.minutes));
        if (withFuel && f.fuelLbs > 0) parts << weightText(f.fuelLbs) + QString(" (%1)").arg(signedNumber(shownWeight(f.fuelLbs) - shownWeight(r.fuelLbs)));
        c.row((f.passed ? "\u2713 " : "") + r.ident, parts.join(", "));
    }
    c.note(live ? tl("Since takeoff. \u2713 as flown, the others as expected; in brackets against the plan.")
                : tl("Planned times from the ETD without taxi") + (withFuel ? tl(", and the fuel on board.") : "."));
    return c;
}

Card takeoffCard(const Airport& dep, const MissionMetrics& met) {
    const TakeoffResult& to = *met.takeoff;
    Card c(tl("Takeoff ") + dep.icao);
    c.row(tl("Runway"), runwayText(met.depRunway, false));
    c.row(tl("Air"), airTemperature(met.takeoffConditions));
    c.row(tl("Flaps"), to.flaps + (to.antiIce ? tl(", anti-ice on") : ""));
    if (to.exceedsLimit) {
        c.row(tl("No figures"), to.limitReason);
    } else {
        c.row("V1 / VR / V2", QString("%1 / %2 / %3 kt").arg(to.v1Kias).arg(to.vrKias).arg(to.v2Kias));
        if (to.enrouteClimbKias > 0) c.row(tl("Enroute climb"), QString("%1 kt").arg(to.enrouteClimbKias));
        c.row(tl("Field length"), feet(to.fieldLengthFt));
        if (to.returnVrefKias > 0) c.row(tl("Return VREF"), QString("%1 kt").arg(to.returnVrefKias));
    }
    if (const QString state = surfaceText(to.runway, met.depSurface); !state.isEmpty()) c.row(tl("Surface"), state);
    if (!met.takeoffLimits.isEmpty()) {
        c.row(tl("Highest weight"), weightText(met.takeoffLimits.first().lbs) + " (" + met.takeoffLimits.first().reason.toLower() + ")");
    }
    if (met.climbOutPercent) c.row(tl("One engine climb"), QString("%1 %").arg(*met.climbOutPercent, 0, 'f', 1));
    c.note(notCountedText(to.notCounted));
    return c;
}

Card technicalLogCard(const QList<Defect>& defects, const QDate& on) {
    Card c(tl("Technical log"));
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
    Card c(tl("Forecast"));
    const struct { const Airport* airport; const std::optional<TafOutlook>& forecast; } all[] = {{in.dep, met.depForecast}, {in.arr, met.arrForecast}, {in.alt, met.altForecast}};
    for (const auto& a : all) {
        if (a.airport && a.forecast) c.row(a.airport->icao + " " + formatUtcTimeOnly(a.forecast->at), tafOutlookText(*a.forecast).replace("; ", "\n"));
    }
    c.note(tl("From the TAF, for the planned times."));
    return c;
}

Card landingCard(const Airport& arr, const MissionMetrics& met) {
    const LandingResult& l = *met.landing;
    Card c(tl("Landing ") + arr.icao);
    c.row(tl("Runway"), runwayText(met.arrRunway, true));
    c.row(tl("Air"), airTemperature(met.landingConditions));
    c.row(tl("Flaps"), l.flaps);
    if (!l.hasFigures()) {
        c.row(tl("No figures"), l.limitReason);
    } else {
        c.row("VAPP / VREF", QString("%1 / %2 kt").arg(l.vappKias).arg(l.vrefKias));
        c.row(tl("Landing distance"), feet(l.distanceFt));
        c.row(tl("Plan with"), feet(l.planningDistanceFt));
    }
    if (const QString state = surfaceText(l.runway, met.arrSurface); !state.isEmpty()) c.row(tl("Surface"), state);
    if (l.weightLimitLbs) c.row(tl("Highest weight"), weightText(*l.weightLimitLbs));
    if (met.missedApproachPercent) c.row(tl("One engine go-around"), QString("%1 %").arg(*met.missedApproachPercent, 0, 'f', 1));
    c.note(notCountedText(l.notCounted));
    return c;
}

} // namespace

QJsonObject kneeboardJson(const Mission& mission, const MissionInputs& in, const MissionMetrics& met, bool withSheet,
                          const QString& checklists, const QString& checklistNote, const QList<FlownPoint>& flownPoints) {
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
        Card c(tl("Notices ") + a.icao);
        if (a.closed) c.row(tl("Airport"), tl("CLOSED"));
        for (const QString& line : noticeLines(a)) c.row(line.startsWith(tl("CLOSED: ")) ? tl("Closed") : "", line.startsWith(tl("CLOSED: ")) ? line.mid(tl("CLOSED: ").size()) : line);
        cards.append(c.json());
    }
    if (met.fuel.available) cards.append(fuelCard(met).json());
    if (met.wb.available) cards.append(weightCard(met.wb).json());
    if (!in.trip.isEmpty()) cards.append(tripCard(in.trip, mission.id).json());
    if (const QList<NavLogRow> log = buildNavLog(mission, in, met); !log.isEmpty()) cards.append(navLogCard(log, met.fuel.available, flownPoints).json());

    QJsonArray alerts;
    for (const MissionAlert& a : met.alerts) {
        const QString level = a.level == AlertLevel::Danger ? tl("danger") : a.level == AlertLevel::Warning ? tl("warning") : tl("info");
        alerts.append(QJsonArray{level, a.title, a.detail});
    }
    QJsonObject root{{"cards", cards}, {"alerts", alerts}};
    QJsonArray lists;
    for (const Checklist& list : parseChecklists(checklists)) {
        QJsonArray items;
        for (const ChecklistItem& item : list.items) {
            items.append(QJsonArray{withMissionFigures(item.text, mission, in, met), withMissionFigures(item.answer, mission, in, met)});
        }
        lists.append(QJsonObject{{"title", list.title}, {"items", items}});
    }
    if (!lists.isEmpty()) root["checklists"] = lists;
    if (!lists.isEmpty() && !checklistNote.isEmpty()) root["checklistNote"] = checklistNote;
    if (withSheet) root["sheet"] = buildPlainTextBriefing(mission, in, met);
    return root;
}

} // namespace apron
