#include "AirportRadio.h"
#include "AirportNotices.h"
#include "Daylight.h"
#include "TechnicalLog.h"
#include "AviationCalc.h"
#include "NavLog.h"
#include "RouteWeather.h"

#include <algorithm>
#include <cmath>

// The briefing as plain text: teletype view, "Copy as Text" and the text a document can be compared with.

namespace apron {

namespace {

QString runwayLine(const RunwayPlan& rp, bool landing) {
    if (!rp.end.has_value()) {
        return rp.availableFt > 0
            ? QString("LONGEST RWY %1 FT (NO RUNWAY LIST)").arg(rp.availableFt)
            : "NO RUNWAY DATA";
    }
    const auto& e = *rp.end;
    QString s = QString("%1 [%2] %3 %4 FT").arg(e.ident, toString(rp.source), landing ? "LDA" : "TORA").arg(rp.availableFt);
    if (e.widthFt > 0) s += QString(" x %1 FT").arg(e.widthFt);
    if (!e.surface.isEmpty()) s += " " + e.surface.toUpper();
    s += QString(" | HDG %1T%2").arg(static_cast<int>(std::lround(e.headingTrue)), 3, 10, QChar('0'))
             .arg(e.headingEstimated ? " (EST)" : "");
    if (rp.windKnown || rp.windVariable) s += " | " + formatWindComponents(rp);
    return s;
}

QString padRight(const QString& s, int width) { return s.leftJustified(width, ' '); }

// One function per section of the text.
class TextBriefing {
public:
    TextBriefing(const Mission& mission, const MissionInputs& in, const MissionMetrics& m) : mission(mission), in(in), m(m) {}

    QString write() {
        routing();
        proposedRoute();
        weather();
        aircraftAndCrew();
        passengers();
        payload();
        fuel();
        weightAndBalance();
        takeoff();
        landing();
        flightProfile();
        remarks();
        postFlight();
        alerts();
        signOff();
        return lines.join("\n");
    }

private:
    void routing();
    void proposedRoute();
    void weather();
    void aircraftAndCrew();
    void passengers();
    void payload();
    void fuel();
    void weightAndBalance();
    void takeoff();
    void landing();
    void flightProfile();
    void remarks();
    void postFlight();
    void alerts();
    void signOff();

    const Mission& mission;
    const MissionInputs& in;
    const MissionMetrics& m;
    const Airport* dep = in.dep;
    const Airport* arr = in.arr;
    const std::optional<Aircraft> resolvedAc = effectiveAircraft(in.ac, in.tables);
    const Aircraft* ac = resolvedAc ? &*resolvedAc : nullptr;
    const Airport* alt = in.alt;
    const QString issued = QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm") + "Z";
    QStringList lines;
};

void TextBriefing::routing() {
    lines << "========================================================================"
          << in.airlineName.toUpper() + " -- FLIGHT DISPATCH RELEASE & MISSION BRIEFING"
          << "========================================================================"
          << QString("MISSION CODE : %1%2")
                 .arg(mission.missionCode,
                      mission.title.isEmpty() ? "" : " -- " + mission.title)
          << QString("STATUS / TYPE: %1  (%2)")
                 .arg(toString(mission.status).toUpper(), mission.flightType.toUpper())
          << QString("ISSUED (UTC) : %1").arg(issued)
          << ""
          << "--- 1. FLIGHT ROUTING & SCHEDULE ---------------------------------------"
          << QString("DEPARTURE    : %1%2")
                 .arg(dep ? QString("%1%2 -- %3 (%4, %5)")
                                .arg(dep->icao,
                                     dep->iata.isEmpty() ? "" : "/" + dep->iata,
                                     dep->name, dep->city, dep->country)
                          : "UNASSIGNED",
                      mission.departureParking.isEmpty() ? "" : QString("  [STAND %1]").arg(mission.departureParking))
          << QString("ARRIVAL      : %1%2")
                 .arg(arr ? QString("%1%2 -- %3 (%4, %5)")
                                .arg(arr->icao,
                                     arr->iata.isEmpty() ? "" : "/" + arr->iata,
                                     arr->name, arr->city, arr->country)
                          : "UNASSIGNED",
                      mission.arrivalParking.isEmpty() ? "" : QString("  [STAND %1]").arg(mission.arrivalParking))
          << QString("ALTERNATE    : %1")
                 .arg(alt ? QString("%1%2 -- %3 (%4 NM / %5 from %6)")
                                .arg(alt->icao,
                                     alt->iata.isEmpty() ? "" : "/" + alt->iata,
                                     alt->name)
                                .arg(m.alternateDistanceNm)
                                .arg(formatDuration(m.alternateMinutes))
                                .arg(arr ? arr->icao : "ARR")
                          : "NONE")
          << QString("ETD (UTC)    : %1").arg(formatUtcDateTime(mission.departureDateTimeUtc))
          << QString("ETA (UTC)    : %1")
                 .arg(m.etaUtc.isValid() ? m.etaUtc.toUTC().toString("yyyy-MM-dd HH:mm") + "Z" : "TBD")
          << QString("DEP LOCAL    : %1").arg(dep ? localTimesText(localTimes(*dep, parseUtcDateTime(mission.departureDateTimeUtc))) : "")
          << QString("ARR LOCAL    : %1").arg(arr ? localTimesText(localTimes(*arr, m.etaUtc)) : "")
          << QString("%1: %2 NM (%3 KM)%4  |  INIT TRACK: %5 DEG TRUE")
                 .arg(padRight(m.distanceFromRoute ? "ROUTE DIST" : "GC DISTANCE", 13))
                 .arg(m.distanceNm).arg(m.distanceKm)
                 .arg(m.distanceFromRoute ? QString(" [GC %1 NM]").arg(m.greatCircleNm) : "")
                 .arg(m.initialBearing, 3, 10, QChar('0'))
          << QString("EST. ETE     : %1").arg(formatDuration(m.estimatedMinutes));
    if (!in.trip.isEmpty()) {
        lines << QString("TRIP         : %1 -- %2").arg(tripPlace(in.trip, mission.id), tripSummary(in.trip));
        for (const TripLeg& leg : in.trip) {
            lines << QString("               %1 %2-%3  %4 - %5  %6").arg(leg.from.toString("dd MMM").toUpper(), leg.departureIcao, leg.arrivalIcao,
                                                                       formatUtcTimeOnly(leg.from), formatUtcTimeOnly(leg.to), leg.missionCode);
        }
    }
    if (dep) lines << "DEP RUNWAY   : " + runwayLine(m.depRunway, false);
    if (arr) lines << "ARR RUNWAY   : " + runwayLine(m.arrRunway, true);
    for (const AirportRadio& r : radioOf(in, m)) {
        if (!r.line.isEmpty()) lines << QString("%1: %2").arg(padRight("RADIO " + r.icao, 13), r.line);
        if (!r.landingAid.isEmpty()) lines << QString("%1: RWY %2 %3").arg(padRight(r.line.isEmpty() ? "RADIO " + r.icao : QString(), 13), r.runway, r.landingAid);
    }
    for (const AirportNotices& a : noticesOf(in, mission)) {
        const QStringList each = noticeLines(a);
        for (qsizetype i = 0; i < each.size(); ++i) lines << QString("%1: %2").arg(padRight(i == 0 ? "NOTICES " + a.icao : QString(), 13), each[i]);
    }
}

void TextBriefing::proposedRoute() {
    if (routeFitsAirports(mission.proposedRoute, in.dep, in.arr)) {
        const auto& pr = mission.proposedRoute;
        const QString crzStr = pr.cruisingAltFt >= 10000
            ? QString("FL%1 (%2 FT)").arg(pr.cruisingAltFt / 100).arg(pr.cruisingAltFt)
            : (pr.cruisingAltFt > 0 ? QString("%1 FT").arg(pr.cruisingAltFt) : "TBD");
        lines << ""
              << QString("--- PROPOSED ROUTE (%3 | %1 | %2) -------------------")
                     .arg(pr.flightRules, crzStr, pr.origin.isEmpty() ? QString("LITTLE NAVMAP") : pr.origin.toUpper())
              << "ATS ROUTE    : " + pr.routeString;
        if (!pr.sid.isEmpty() || !pr.star.isEmpty() || !pr.approach.isEmpty()) {
            lines << QString("PROCEDURES   : SID: %1 | STAR: %2 | APPR: %3")
                         .arg(pr.sid.isEmpty() ? "---" : pr.sid,
                              pr.star.isEmpty() ? "---" : pr.star,
                              pr.approach.isEmpty() ? "---" : pr.approach);
        }
        if (!pr.waypoints.isEmpty()) {
            QStringList wpIdents;
            for (const auto& w : pr.waypoints) {
                wpIdents << (w.airway.isEmpty() ? w.ident : QString("%1->%2").arg(w.airway, w.ident));
            }
            lines << QString("WAYPOINTS (%1): %2").arg(pr.waypoints.size()).arg(wpIdents.join(" "));
            const auto cells = [](const QStringList& c) {
                static constexpr int kWidths[] = {9, 6, 7, 9, 9, 9, 8};
                QString line;
                for (int i = 0; i < c.size(); ++i) line += c[i].leftJustified(kWidths[i]);
                return line.trimmed();
            };
            lines << "" << "NAV LOG" << cells({"IDENT", "TRK", "TOT NM", "LEVEL", "ETO", "FUEL " + weightUnitName().toUpper(), "MIN " + weightUnitName().toUpper()});
            for (const NavLogRow& r : buildNavLog(mission, in, m)) {
                lines << cells({r.ident, r.legNm > 0.0 ? QString("%1").arg(r.trackTrue, 3, 10, QChar('0')) : QString("---"),
                                QString::number(qRound(r.totalNm)), formatLevel(r.altitudeFt),
                                r.etoUtc.isValid() ? formatUtcTimeOnly(r.etoUtc) : "+" + formatDuration(r.minutes),
                                m.fuel.available ? QString::number(shownWeight(r.fuelLbs)) : QString("---"),
                                m.fuel.available ? QString::number(shownWeight(r.minimumFuelLbs)) : QString("---")});
            }
        }
    }
}

void TextBriefing::weather() {
    lines << "";
    if (mission.weather.stations.isEmpty()) {
        lines << "--- WEATHER ------------------------------------------------------------"
              << "WEATHER      : NOT FETCHED -- fetch it in the Weather section of the mission form (Edit).";
    } else {
        lines << QString("--- WEATHER (%1) ").arg(mission.weather.source.isEmpty() ? QString("AVIATIONWEATHER.GOV") : mission.weather.source.toUpper()).leftJustified(72, '-')
              << QString("WX FETCH     : %1%2")
                     .arg(weatherFetchStamp(mission.weather, QDateTime::currentDateTimeUtc()),
                          isWeatherStale(mission.weather, QDateTime::currentDateTimeUtc())
                              ? " -- STALE, FETCH AGAIN BEFORE RELEASE" : "");
        for (const auto& s : mission.weather.stations) {
            const QString obs = metarObservedLabel(s);
            lines << QString("%1 METAR   : %2%3").arg(padRight(s.icao, 4),
                                                       s.metarRaw.isEmpty() ? "NOT AVAILABLE" : s.metarRaw,
                                                       obs.isEmpty() ? QString() : "  [OBS " + obs + "]");
            if (!s.tafRaw.isEmpty()) lines << QString("%1 TAF     : %2").arg(padRight(s.icao, 4), s.tafRaw);
            for (const QString& line : m.forecastLines(s.icao)) lines << QString("%1 FORECAST: %2").arg(padRight(s.icao, 4), line);
        }
        if (m.cruiseWind) {
            lines << QString("ROUTE WIND   : %1  [X-PLANE FORECAST FOR %2%3]")
                         .arg(routeWindText(mission.weather.route, m.cruiseAltitudeFt).toUpper(), mission.weather.route.validUtc.mid(11),
                              mission.estimatedFlightMinutes ? QString() : QString(", COUNTED IN TIME AND FUEL"));
        }
    }
}

void TextBriefing::aircraftAndCrew() {
    lines << ""
          << "--- 2. AIRCRAFT, CREW & HANDLING ---------------------------------------"
          << QString("AIRCRAFT     : %1")
                 .arg(ac ? QString("%1 -- %2 (%3)").arg(ac->tailNumber, ac->model, ac->category)
                         : "UNASSIGNED")
          << QString("FLIGHT CREW  : PIC: %1  |  SIC: %2")
                 .arg(crewNameWithLicence(mission.captainName, in.picLicence, "TBD"),
                      crewNameWithLicence(mission.firstOfficerName, in.sicLicence, "N/A (SINGLE-PILOT)"))
          << QString("DEP FBO      : %1")
                 .arg(!mission.departureFbo.isEmpty() ? mission.departureFbo
                      : (dep && !dep->fboName.isEmpty() ? dep->fboName : "TBD"))
          << QString("ARR FBO      : %1")
                 .arg(!mission.arrivalFbo.isEmpty() ? mission.arrivalFbo
                      : (arr && !arr->fboName.isEmpty() ? arr->fboName : "TBD"))
          << "";
}

// After the crew: what does not work
static QStringList defectLines(const Aircraft& ac, const QDate& on) {
    QStringList out;
    for (const Defect& d : unfixedDefects(ac)) out << "TECH LOG     : " + defectText(d, on);
    return out;
}

void TextBriefing::passengers() {
    if (ac) lines << defectLines(*ac, parseUtcDateTime(mission.departureDateTimeUtc).date());
    lines << QString("--- 3. PASSENGER MANIFEST (%1 PAX) -------------------------------------").arg(m.paxCount);

    if (mission.passengers.isEmpty()) {
        lines << "NIL PAX -- FERRY / POSITIONING / CARGO-ONLY FLIGHT.";
    } else {
        for (int i = 0; i < mission.passengers.size(); ++i) {
            const auto& p = mission.passengers[i];
            QString row = QString("%1. %2 [%3] | WT: %4 | BAG: %5%6")
                              .arg(i + 1, 2, 10, QChar('0'))
                              .arg(p.fullName, p.role.toUpper())
                              .arg(loadText(p.weightKg).toUpper())
                              .arg(loadText(p.baggageKg).toUpper())
                              .arg(p.hasCarryOn ? " (CARRY-ON)" : "");
            if (!p.documentRef.isEmpty()) row += " | DOC: " + p.documentRef;
            if (!p.notes.isEmpty()) row += " | NOTE: " + p.notes;
            lines << row;
        }
    }
    if (!mission.passengerNotes.isEmpty()) {
        lines << "PAX NOTES    : " + mission.passengerNotes;
    }
}

void TextBriefing::payload() {
    lines << ""
          << "--- 4. PAYLOAD & WEIGHT SUMMARY ----------------------------------------";
    if (mission.payload.hasPayload) {
        lines << "CARGO        : " + (mission.payload.description.isEmpty() ? "DEDICATED CARGO" : mission.payload.description);
        lines << "CARGO WEIGHT : " + loadInBothUnits(m.cargoWeightKg).toUpper();
        lines << "BAGGAGE      : " + loadInBothUnits(m.baggageWeightKg).toUpper();
        if (!mission.payload.specialHandling.isEmpty()) {
            lines << "HANDLING     : " + mission.payload.specialHandling;
        }
    } else {
        lines << "CARGO        : NONE (NO DEDICATED PAYLOAD)";
        lines << "BAGGAGE      : " + loadInBothUnits(m.baggageWeightKg).toUpper();
    }
    lines << QString("PAX WEIGHT   : %1 (%2 PAX, STANDARD %3 UNLESS ENTERED)")
                 .arg(loadText(m.estimatedPaxWeightKg).toUpper()).arg(m.paxCount).arg(loadText(kStandardPaxWeightKg).toUpper());
    lines << QString("TOTAL LOAD   : %1%2")
                 .arg(loadInBothUnits(m.totalLoadKg).toUpper(),
                      ac ? QString("  [MAX: %1]").arg(loadText(ac->maxPayloadKg).toUpper()) : QString());
}

void TextBriefing::fuel() {
    if (m.fuel.available) {
        lines << ""
              << QString("--- FUEL LOADING PLAN (%1) ---------------------------------------------").arg(m.fuel.sourceLabel.toUpper())
              << QString("TAXI FUEL    : %1  |  TRIP FUEL   : %2").arg(weightText(m.fuel.taxiFuelLbs).toUpper()).arg(weightText(m.fuel.tripFuelLbs).toUpper())
              << QString("CONTINGENCY  : %1 (%2%)  |  RESERVE : %3").arg(weightText(m.fuel.contingencyFuelLbs).toUpper()).arg(m.fuel.contingencyPercent, 0, 'f', 1).arg(weightText(m.fuel.reserveFuelLbs).toUpper())
              << QString("ALTERNATE    : %1%2").arg(weightInBothUnits(m.fuel.alternateFuelLbs).toUpper()).arg(alt ? QString("  [%1 -> %2, %3 NM / %4]")
                                    .arg(arr ? arr->icao : "ARR", alt->icao)
                                    .arg(m.alternateDistanceNm)
                                    .arg(formatDuration(m.alternateMinutes))
                              : "  [NO ALTERNATE]");
        if (m.fuel.extraFuelLbs > 0) {
            lines << QString("EXTRA        : %1").arg(weightInBothUnits(m.fuel.extraFuelLbs).toUpper());
        }
        if (const QString routing = describeRouting(m.fuel.routing); !routing.isEmpty()) lines << "TRIP WITH    : " + routing;
        lines << QString("FUEL TO LOAD : %1, ~%2  |  USABLE: %3  |  MARGIN: %4").arg(weightInBothUnits(m.fuel.totalRequiredLbs).toUpper()).arg(volumeText(m.fuel.totalRequiredGal).toUpper()).arg(weightText(m.fuel.usableFuelLbs).toUpper()).arg(weightText(m.fuel.marginLbs).toUpper());
        if (const QString uplift = describeUplift(m.fuel); !uplift.isEmpty()) lines << "REFUEL       : " + uplift.toUpper();
    }
}

void TextBriefing::weightAndBalance() {
    if (m.wb.available) {
        const auto& wb = m.wb;
        auto lim = [](const WbCondition& c) { return c.limitLbs > 0 ? QString::number(shownWeight(c.limitLbs)) : QString("--"); };
        auto flag = [](const WbCondition& c) { return c.overWeight() ? " **OVER**" : ""; };
        lines << ""
              << QString("--- WEIGHT & BALANCE (%1) ").arg(weightUnitName().toUpper()).leftJustified(72, '-')
              << QString("BOW %1  +  PAYLOAD %2 (PAX %3 / BAG %4 / CARGO %5)")
                     .arg(shownWeight(wb.spec.bowLbs)).arg(shownWeight(wb.payloadLbs)).arg(shownWeight(wb.paxLbs)).arg(shownWeight(wb.baggageLbs)).arg(shownWeight(wb.cargoLbs))
              << QString("ZERO FUEL WT : %1 / MZFW %2%3").arg(shownWeight(wb.zeroFuel.weightLbs)).arg(lim(wb.zeroFuel)).arg(flag(wb.zeroFuel))
              << QString("RAMP WEIGHT  : %1 / MAX RAMP %2%3").arg(shownWeight(wb.ramp.weightLbs)).arg(lim(wb.ramp)).arg(flag(wb.ramp))
              << QString("TAKEOFF WT   : %1 / MTOW %2%3").arg(shownWeight(wb.takeoff.weightLbs)).arg(lim(wb.takeoff)).arg(flag(wb.takeoff))
              << QString("LANDING WT   : %1 / MLW %2%3").arg(shownWeight(wb.landing.weightLbs)).arg(lim(wb.landing)).arg(flag(wb.landing))
              << QString("PAYLOAD ROOM : %1 AT THIS FUEL LOAD").arg(weightText(wb.maxPayloadLbs - wb.payloadLbs).toUpper());
        if (wb.cgComputed) {
            auto cg = [](const WbCondition& c) {
                if (!c.cgArmIn.has_value()) return QString("--");
                QString s = QString::number(*c.cgArmIn, 'f', 1);
                if (c.fwdLimitIn && c.aftLimitIn) {
                    s += QString(" [%1-%2]").arg(*c.fwdLimitIn, 0, 'f', 1).arg(*c.aftLimitIn, 0, 'f', 1);
                }
                if (c.cgOutOfLimits()) s += " **OUT**";
                return s;
            };
            lines << QString("CG (IN)      : ZFW %1 | TOW %2 | LDW %3").arg(cg(wb.zeroFuel), cg(wb.takeoff), cg(wb.landing));
        } else {
            lines << "CG (IN)      : NOT COMPUTED (NO ARMS / ENVELOPE ENTERED FOR THIS AIRCRAFT)";
        }
    }
}

void TextBriefing::takeoff() {
    if (m.takeoff.has_value() && m.takeoff->valid) {
        const auto& to = *m.takeoff;
        const auto& tc = m.takeoffConditions;
        lines << ""
              << QString("--- TAKEOFF DATA (%1 | FLAPS %2%3 | PA %4 FT | OAT %5 C | %6) ---")
                     .arg(to.tablesName.toUpper(), to.flaps.toUpper(), to.antiIce ? " | ANTI-ICE ON" : "").arg(tc.pressureAltFt).arg(tc.oatC).arg(tc.sourceLabel());
        if (tc.qnhHpa.has_value()) {
            lines << QString("CONDITIONS   : ELEV %1 FT | QNH %2 HPA | TOW %3").arg(tc.elevationFt).arg(*tc.qnhHpa, 0, 'f', 0).arg(weightText(to.inputWeightLbs).toUpper());
        }
        if (to.exceedsLimit) {
            lines << "TAKEOFF LIMIT: " + to.limitReason.toUpper();
        } else {
            lines << QString("V-SPEEDS     : V1 %1 | VR %2 | V2 %3%4 KIAS")
                         .arg(to.v1Kias).arg(to.vrKias).arg(to.v2Kias)
                         .arg(to.enrouteClimbKias > 0 ? QString(" | VENR %1").arg(to.enrouteClimbKias) : "")
                  << QString("T/O FIELD LEN: %1 FT%2%3")
                         .arg(to.fieldLengthFt)
                         .arg(to.runwayAvailableFt > 0
                                  ? QString(" (RWY %1 %2 FT, MARGIN %3%4 FT)")
                                        .arg(m.depRunway.end ? m.depRunway.end->ident : QString("LONGEST"))
                                        .arg(to.runwayAvailableFt)
                                        .arg(to.runwayMarginFt >= 0 ? "+" : "")
                                        .arg(to.runwayMarginFt)
                                  : "")
                         .arg(to.returnVrefKias > 0 ? QString("  |  RETURN VAPP/VREF: %1/%2 KIAS")
                                                          .arg(to.returnVappKias).arg(to.returnVrefKias)
                                                    : "");
        }
        const QString state = runwayStateLabel(to.runway, m.depSurface);
        if (!state.isEmpty() && to.notCounted.isEmpty()) lines << "RUNWAY       : " + state;
        if (!to.notCounted.isEmpty()) lines << "NOT COUNTED  : " + to.notCounted.join(", ").toUpper();
        if (!m.takeoffLimits.isEmpty()) {
            QStringList limits;
            for (const WeightLimit& l : m.takeoffLimits) limits << QString("%1 %2").arg(l.reason).arg(shownWeight(l.lbs));
            lines << QString("MAX TOW      : %1 (%2)").arg(weightText(m.takeoffLimits.first().lbs).toUpper()).arg(limits.join(" | "));
        }
        if (m.climbOutPercent) {
            lines << QString("ONE ENGINE   : CLIMB-OUT %1 % (%2 FT/NM)%3")
                         .arg(*m.climbOutPercent, 0, 'f', 1).arg(gradientFtPerNm(*m.climbOutPercent))
                         .arg(m.oneEngineCeilingFt > 0 ? QString(" | CEILING %1 FT (ISA)").arg(m.oneEngineCeilingFt) : "");
        }
    }
}

void TextBriefing::landing() {
    if (!m.landing || !m.landing->valid) return;
    const LandingResult& ld = *m.landing;
    const TakeoffConditions& lc = m.landingConditions;
    lines << ""
          << QString("--- LANDING DATA (%1 | FLAPS %2 | PA %3 FT | OAT %4 C | %5) ---")
                 .arg(ld.tablesName.toUpper(), ld.flaps.toUpper()).arg(lc.pressureAltFt).arg(lc.oatC).arg(lc.sourceLabel());
    if (!ld.hasFigures()) {
        lines << "LANDING LIMIT: " + ld.limitReason.toUpper();
    } else {
        lines << QString("V-SPEEDS     : VAPP %1 | VREF %2 KIAS AT %3").arg(ld.vappKias).arg(ld.vrefKias).arg(weightText(ld.inputWeightLbs).toUpper())
              << QString("LANDING DIST : %1 FT | PLAN WITH %2 FT%3").arg(ld.distanceFt).arg(ld.planningDistanceFt)
                     .arg(ld.runwayAvailableFt > 0 ? QString(" (RWY %1 %2 FT)")
                                                         .arg(m.arrRunway.end ? m.arrRunway.end->ident : QString("LONGEST"))
                                                         .arg(ld.runwayAvailableFt)
                                                   : "");
    }
    const QString state = runwayStateLabel(ld.runway, m.arrSurface);
    if (!state.isEmpty() && ld.notCounted.isEmpty()) lines << "RUNWAY       : " + state;
    if (!ld.notCounted.isEmpty()) lines << "NOT COUNTED  : " + ld.notCounted.join(", ").toUpper();
    QStringList climb;
    if (ld.weightLimitLbs) climb << QString("MAX LDW %1").arg(weightText(*ld.weightLimitLbs).toUpper());
    if (m.missedApproachPercent) {
        climb << QString("CLIMB WITH ONE ENGINE %1 % (%2 FT/NM)").arg(*m.missedApproachPercent, 0, 'f', 1).arg(gradientFtPerNm(*m.missedApproachPercent));
    }
    if (!climb.isEmpty()) lines << "GO-AROUND    : " + climb.join(" | ");
}

void TextBriefing::flightProfile() {
    if (m.flightProfile.has_value() && m.flightProfile->valid) {
        const auto& p = *m.flightProfile;
        lines << ""
              << QString("--- PERFORMANCE PROFILE (%1 | FL%2 | EST TOW %3%4) --------").arg(p.tablesName.toUpper()).arg(p.cruiseAltitudeFt / 100).arg(weightText(p.takeoffWeightLbs).toUpper()).arg(p.antiIce ? " | ANTI-ICE ON" : "")
              << QString("CLIMB        : %1 MIN | %2 NM | %3 | TOC %4 FPM%5").arg(p.climbMin).arg(p.climbNm).arg(weightText(p.climbFuelLbs).toUpper()).arg(p.climbTopFpm).arg(p.climbSchedule.isEmpty() ? QString() : " (" + p.climbSchedule + ")")
              << QString("CRUISE       : %1 MIN | %2 NM | %3 | %4 KTAS / M%5 / %6 KIAS / %7% N1 / %8").arg(p.cruiseMin).arg(p.cruiseNm).arg(weightText(p.cruiseFuelLbs).toUpper()).arg(p.cruiseKtas).arg(p.cruiseMach, 0, 'f', 2).arg(p.cruiseKias).arg(p.cruiseN1, 0, 'f', 1).arg(flowText(p.cruiseFuelFlowLph).toUpper())
              << QString("DESCENT      : %1 MIN | %2 NM | %3 (@ %4 KIAS, %5)").arg(p.descentMin, 0, 'f', 1).arg(p.descentNm).arg(weightText(p.descentFuelLbs).toUpper()).arg(p.descentStartKias).arg(p.descentMode.toUpper())
              << QString("HOLDING 5000 : %1 (45 MIN = %2)").arg(flowText(p.holdingLph).toUpper()).arg(weightText(p.holdingReserveLbs).toUpper());
    }
}

void TextBriefing::remarks() {
    lines << ""
          << "--- 5. DISPATCH & AIRFIELD REMARKS -------------------------------------";
    if (!mission.cateringNotes.isEmpty()) lines << "CATERING     : " + mission.cateringNotes;
    if (!mission.groundTransportNotes.isEmpty()) lines << "GROUND TRANS : " + mission.groundTransportNotes;
    lines << "OPERATIONS   : " + (mission.operationalNotes.isEmpty() ? "NIL SPECIAL REMARKS." : mission.operationalNotes);
    if (dep && !dep->notes.isEmpty()) lines << QString("%1 NOTE    : %2").arg(dep->icao, dep->notes);
    if (arr && !arr->notes.isEmpty()) lines << QString("%1 NOTE    : %2").arg(arr->icao, arr->notes);
}

void TextBriefing::postFlight() {
    if (mission.postFlight.recorded) {
        const auto& pf = mission.postFlight;
        const auto block = blockMinutes(pf);
        const auto air = airborneMinutes(pf);
        lines << ""
              << "--- POST-FLIGHT (ACTUALS) ----------------------------------------------"
              << QString("OFF/T-O/LDG/ON: %1 / %2 / %3 / %4")
                     .arg(formatUtcDateTime(pf.offBlockUtc), formatUtcTimeOnly(parseUtcDateTime(pf.takeoffUtc)),
                          formatUtcTimeOnly(parseUtcDateTime(pf.landingUtc)),
                          formatUtcTimeOnly(parseUtcDateTime(pf.onBlockUtc)))
              << QString("BLOCK / FLT  : %1 / %2  (PLANNED ETE %3)")
                     .arg(block ? formatDuration(*block) : QString("--"), air ? formatDuration(*air) : QString("--"))
                     .arg(formatDuration(m.estimatedMinutes))
              << QString("FUEL USED    : %1 (OUT %2 / IN %3)%4").arg(weightText(fuelUsedLbs(pf)).toUpper()).arg(shownWeight(pf.fuelOutLbs)).arg(shownWeight(pf.fuelInLbs)).arg(m.fuel.available ? QString("  [PLANNED TAXI+TRIP %1]").arg(weightText(m.fuel.taxiFuelLbs + m.fuel.tripFuelLbs).toUpper()) : "")
              << QString("CREW / LDGS  : PIC %1 | SIC %2 | %3 LANDING(S)")
                     .arg(pf.actualPic.isEmpty() ? "--" : pf.actualPic, pf.actualSic.isEmpty() ? "--" : pf.actualSic)
                     .arg(pf.landings);
        if (!pf.remarks.isEmpty()) lines << "REMARKS      : " + pf.remarks;
    }
}

void TextBriefing::alerts() {
    if (!m.alerts.isEmpty()) {
        lines << ""
              << "--- OPERATIONAL ADVISORIES ---------------------------------------------";
        for (const auto& a : m.alerts) {
            const QString lvl = a.level == AlertLevel::Danger ? "DANGER"
                              : a.level == AlertLevel::Warning ? "WARN" : "INFO";
            lines << QString("[%1] %2: %3").arg(lvl, a.title, a.detail);
        }
    }
}

void TextBriefing::signOff() {
    const SignOffBlock sign = signOffBlock(mission, issued);
    lines << "";
    if (in.tables) lines << "AIRCRAFT FILE  : " + in.tables->identity();
    if (sign.isSigned) {
        lines << QString("DISPATCHER SIGN: /s/ %1 (%2)").arg(sign.dispatcher, sign.license)
              << QString("PIC ACCEPTANCE : /s/ %1 [ACCEPTED]").arg(sign.pic)
              << QString("VERIFIED (UTC) : %1  |  RELEASE AUTH: %2").arg(sign.stampUtc, sign.releaseCode)
              << "========================================================================";
    } else {
        lines << "DISPATCHER SIGN: ___________________   PIC ACCEPTANCE: ___________________"
              << "========================================================================";
    }
}

} // namespace

QString buildPlainTextBriefing(const Mission& mission, const MissionInputs& in, const MissionMetrics& m) {
    return TextBriefing(mission, in, m).write();
}

QString buildPlainTextBriefing(
    const Mission& mission,
    const Airport* dep,
    const Airport* arr,
    const Aircraft* ac,
    const Airport* alt
) {
    MissionInputs in;
    in.dep = dep;
    in.arr = arr;
    in.ac = ac;
    in.alt = alt;
    return buildPlainTextBriefing(mission, in, computeMissionMetrics(mission, in));
}

} // namespace apron
