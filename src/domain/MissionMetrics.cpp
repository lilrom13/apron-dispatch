#include "AviationCalc.h"
#include "RouteWeather.h"
#include "Geo.h"
#include "AirportNotices.h"
#include "Daylight.h"
#include "TechnicalLog.h"
#include "Visibility.h"
#include "OpeningHours.h"
#include "Language.h"

#include <algorithm>
#include <cmath>

// Everything the board, the alerts and the briefing show about a mission, worked out from its inputs.

namespace apron {

namespace {

// After a limit that no one entered: neither the tail nor its aircraft file gives it.
QString estimateNote(ValueSource source) {
    return source == ValueSource::Estimate ? tl(", estimate -- set it in Fleet Registry or the aircraft file")
                                           : QString();
}

void addRunwayLengthAlert(MissionMetrics& m, const RunwayPlan& rp, const Airport* apt, const Aircraft& ac,
                          const QString& kind, bool landing) {
    if (!apt || rp.availableFt <= 0 || rp.availableFt >= ac.minRunwayFt) return;
    if (rp.end.has_value()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("SHORT %1 RUNWAY (%2 %3)").arg(kind, apt->icao, rp.end->ident),
            tl("%1 runway %2 %3 is %4 ft; %5 requires %6 ft.")
                .arg(apt->icao, rp.end->ident, landing ? tl("landing distance") : tl("length"))
                .arg(rp.availableFt).arg(ac.model).arg(ac.minRunwayFt)
        });
    } else {
        m.alerts.append({
            AlertLevel::Warning,
            tl("SHORT %1 RUNWAY (%2)").arg(kind, apt->icao),
            tl("%1 max runway is %2 ft; %3 requires %4 ft.")
                .arg(apt->icao).arg(rp.availableFt).arg(ac.model).arg(ac.minRunwayFt)
        });
    }
}

void addPlannedRunwayAlert(MissionMetrics& m, const RunwayPlan& rp, const Airport* apt,
                           const QString& planned, const QString& kind) {
    if (!apt || planned.trimmed().isEmpty() || rp.source == RunwaySource::Planned) return;
    if (rp.hasRunwayData) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("UNKNOWN %1 RUNWAY (%2)").arg(kind, apt->icao),
            tl("Planned runway %1 does not exist at %2 or is closed; using %3.")
                .arg(normalizeRunwayIdent(planned), apt->icao, rp.label())
        });
    } else {
        m.alerts.append({
            AlertLevel::Info,
            tl("NO RUNWAY DATA (%1)").arg(apt->icao),
            tl("Runway %1 is planned but %2 has no runway list. Import OurAirports runways "
                    "(Airports Directory) for length and wind checks.")
                .arg(normalizeRunwayIdent(planned), apt->icao)
        });
    }
}

// tailwindNote: what to add about the tailwind to the figures from the aircraft file.
void addWindAlerts(MissionMetrics& m, const RunwayPlan& rp, const Aircraft& ac, const PerformanceTables* tables,
                   const QString& kind, const QString& tailwindNote) {
    // The limit entered for this aircraft, the one of its type, or a common one.
    const int ownXw = ac.limits.maxCrosswindKts > 0 ? ac.limits.maxCrosswindKts : tables ? tables->maxCrosswindKts : 0;
    const int ownTw = ac.limits.maxTailwindKts > 0 ? ac.limits.maxTailwindKts : tables ? tables->maxTailwindKts : 0;
    const bool xwDefault = ownXw <= 0;
    const bool twDefault = ownTw <= 0;
    const int maxXw = xwDefault ? kDefaultMaxCrosswindKts : ownXw;
    const int maxTw = twDefault ? kDefaultMaxTailwindKts : ownTw;
    const QString defaultNote = tl(" (default planning limit -- set the aircraft's own limit in Fleet Registry)");

    if (rp.windKnown && rp.wind.has_value() && rp.end.has_value()) {
        const int xw = std::max(rp.wind->crosswindKts, rp.gustWind ? rp.gustWind->crosswindKts : 0);
        const int tw = std::max(rp.wind->tailwindKts(), rp.gustWind ? rp.gustWind->tailwindKts() : 0);
        const QString where = QString("%1 %2").arg(rp.airportIcao, rp.end->ident);
        if (xw > maxXw) {
            m.alerts.append({
                AlertLevel::Danger,
                tl("%1 CROSSWIND LIMIT (%2)").arg(kind, where),
                tl("Crosswind %1 kt exceeds %2 limit %3 kt%4.")
                    .arg(xw).arg(ac.tailNumber).arg(maxXw).arg(xwDefault ? defaultNote : "")
            });
        }
        if (tw > maxTw) {
            m.alerts.append({
                AlertLevel::Danger,
                tl("%1 TAILWIND LIMIT (%2)").arg(kind, where),
                tl("Tailwind %1 kt exceeds %2 limit %3 kt%4. Choose another runway.")
                    .arg(tw).arg(ac.tailNumber).arg(maxTw).arg(twDefault ? defaultNote : "")
            });
        } else if (tw > 0) {
            m.alerts.append({
                AlertLevel::Warning,
                tl("%1 TAILWIND (%2)").arg(kind, where),
                tl("%1 kt tailwind component.%2")
                    .arg(tw).arg(tailwindNote.isEmpty() ? QString() : " " + tailwindNote)
            });
        }
    } else if (rp.windVariable && rp.windSpeedKts > maxXw && rp.end.has_value()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1 VARIABLE WIND (%2)").arg(kind, rp.airportIcao),
            tl("Variable wind %1 kt may exceed the %2 kt crosswind limit on any runway.")
                .arg(rp.windSpeedKts).arg(maxXw)
        });
    }
}

void addWeightBalanceAlerts(MissionMetrics& m, const Aircraft& ac) {
    const WeightBalanceResult& wb = m.wb;
    if (!wb.available) return;
    if (wb.zeroFuel.overWeight()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("MZFW EXCEEDED"),
            tl("Zero-fuel weight %1 (BOW %2 + payload %3) exceeds %4 MZFW %5 by %6. Reduce payload.").arg(weightText(wb.zeroFuel.weightLbs)).arg(shownWeight(wb.spec.bowLbs)).arg(shownWeight(wb.payloadLbs)).arg(ac.tailNumber).arg(weightText(wb.zeroFuel.limitLbs)).arg(weightText(-wb.zeroFuel.marginLbs()))
        });
    }
    if (wb.ramp.overWeight()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("MAX RAMP WEIGHT EXCEEDED"),
            tl("Ramp weight %1 exceeds %2 max ramp %3.").arg(weightText(wb.ramp.weightLbs)).arg(ac.tailNumber).arg(weightText(wb.ramp.limitLbs))
        });
    }
    if (wb.takeoff.overWeight()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("EST. MTOW EXCEEDED"),
            tl("Est. TOW %1 (BOW %2 + Load %3 + Fuel %4) exceeds %5 MTOW (%6). Reduce PAX/baggage or fuel.").arg(weightText(wb.takeoff.weightLbs)).arg(shownWeight(wb.spec.bowLbs)).arg(shownWeight(wb.payloadLbs)).arg(wb.takeoff.weightLbs - wb.zeroFuel.weightLbs).arg(ac.tailNumber).arg(weightText(wb.takeoff.limitLbs))
        });
    }
    if (wb.landing.overWeight()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("MLW EXCEEDED"),
            tl("Est. landing weight %1 (TOW %2 - trip fuel %3) exceeds %4 MLW %5 by %6. "
                    "Reduce payload or fuel, or plan a shorter sector.").arg(weightText(wb.landing.weightLbs)).arg(wb.takeoff.weightLbs).arg(shownWeight(wb.takeoff.weightLbs - wb.landing.weightLbs)).arg(ac.tailNumber).arg(weightText(wb.landing.limitLbs)).arg(weightText(-wb.landing.marginLbs()))
        });
    }
    for (const WbCondition* c : {&wb.zeroFuel, &wb.takeoff, &wb.landing}) {
        if (!c->cgOutOfLimits()) continue;
        const QString detail = (c->fwdLimitIn.has_value() && c->aftLimitIn.has_value())
            ? tl("CG %1 in is outside %2 - %3 in at %4.").arg(*c->cgArmIn, 0, 'f', 1).arg(*c->fwdLimitIn, 0, 'f', 1).arg(*c->aftLimitIn, 0, 'f', 1).arg(weightText(c->weightLbs))
            : tl("Weight %1 is outside the weight range of the CG envelope.").arg(weightText(c->weightLbs));
        m.alerts.append({AlertLevel::Danger, tl("CG OUT OF LIMITS (%1)").arg(c->label), detail});
    }
    for (const auto& load : wb.loads) {
        if (!load.overloaded()) continue;
        m.alerts.append({
            AlertLevel::Warning,
            tl("COMPARTMENT LIMIT (%1)").arg(load.name.toUpper()),
            tl("%1 holds %2; structural limit is %3.").arg(load.name).arg(weightText(load.lbs)).arg(weightText(load.maxLbs))
        });
    }
}

// The category to plan with. The report of now says little about an arrival hours later: then the TAF counts.
struct PlannedWeather {
    QString icao;
    QString category;
    bool forecast = false;
    std::optional<int> ceilingFt;
    std::optional<double> visibility; // statute miles
    int windKts = 0;                  // gusts included
};
PlannedWeather plannedWeather(const StationWeather* wx, const std::optional<TafOutlook>& forecast) {
    constexpr qint64 kReportHoldsSec = 90 * 60;
    PlannedWeather p;
    if (!wx) return p;
    p.icao = wx->icao;
    p.category = wx->flightCategory.toUpper();
    p.ceilingFt = wx->ceilingFt;
    p.visibility = visibilitySm(wx->visibility);
    p.windKts = std::max(wx->windSpeedKts, wx->windGustKts.value_or(0));
    if (!forecast || forecast->planningCategory().isEmpty()) return p;
    const QDateTime observed = parseUtcDateTime(wx->observedUtc);
    p.forecast = !observed.isValid() || std::abs(observed.secsTo(forecast->at)) > kReportHoldsSec;
    if (p.forecast) {
        const TafConditions& then = forecast->planning();
        p.category = then.category();
        p.ceilingFt = then.ceilingFt;
        p.visibility = then.visibilitySm;
        const auto wind = [](const TafConditions& c) { return std::max(c.windKts.value_or(0), c.gustKts.value_or(0)); };
        p.windKts = std::max(wind(forecast->expected), wind(then));
    }
    return p;
}

void addMinimumsAlert(MissionMetrics& m, const WeatherMinimums& least, const PlannedWeather& p, const QString& place) {
    QStringList broken;
    if (least.ceilingFt > 0 && p.ceilingFt && *p.ceilingFt < least.ceilingFt) {
        broken << tl("the ceiling is %1 ft, the airline wants %2 ft").arg(*p.ceilingFt).arg(least.ceilingFt);
    }
    if (least.visibilitySm > 0.0 && p.visibility && *p.visibility < least.visibilitySm - 0.01) {
        broken << tl("the visibility is %1 SM, the airline wants %2 SM").arg(*p.visibility, 0, 'g', 2).arg(least.visibilitySm, 0, 'g', 2);
    }
    if (least.maxWindKts > 0 && p.windKts > least.maxWindKts) {
        broken << tl("the wind reaches %1 kt, the airline flies up to %2 kt").arg(p.windKts).arg(least.maxWindKts);
    }
    if (broken.isEmpty()) return;
    m.alerts.append({AlertLevel::Warning, tl("BELOW THE AIRLINE'S WEATHER MINIMUMS (%1 %2)").arg(place, p.icao),
                     tl("%1: %2.").arg(p.forecast ? tl("In the TAF") : tl("In the METAR"), broken.join("; "))});
}

void addWeatherAlerts(MissionMetrics& m, const PlannedWeather& depWx, const PlannedWeather& arrWx, const PlannedWeather& altWx, bool hasAlternate) {
    const auto kind = [](const PlannedWeather& p) { return p.forecast ? tl("FORECAST ") : QString(); };
    if (depWx.category == "LIFR") {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1LIFR AT DEP (%2)").arg(kind(depWx), depWx.icao),
            tl("Departure below 500 ft ceiling or 1 SM visibility. Check takeoff minima and a takeoff alternate.")
        });
    }
    const QString cat = arrWx.category, altCat = altWx.category;
    if (cat == "LIFR") {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1LIFR AT ARR (%2)").arg(kind(arrWx), arrWx.icao),
            tl("Destination below 500 ft ceiling or 1 SM visibility. Check approach minima%1.").arg(arrWx.forecast ? "" : tl(" and the TAF"))
        });
    }
    if ((cat == "IFR" || cat == "LIFR") && !hasAlternate) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1IMC AT ARR WITHOUT ALTERNATE (%2)").arg(kind(arrWx), arrWx.icao),
            tl("Destination is IFR/LIFR and no alternate is planned.")
        });
    } else if (!hasAlternate && m.arrForecast && m.arrForecast->alternateNeeded()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("ALTERNATE NEEDED (%1)").arg(m.arrForecast->icao),
            tl("The TAF has a ceiling below 2,000 ft or less than 3 SM around the arrival: %1.").arg(tafOutlookText(*m.arrForecast))
        });
    }
    if (altCat == "LIFR") {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1LIFR AT ALT (%2)").arg(kind(altWx), altWx.icao),
            tl("Alternate below 500 ft ceiling or 1 SM visibility. Choose another alternate, or check its minima%1.").arg(altWx.forecast ? "" : tl(" and the TAF"))
        });
    } else if (altCat == "IFR" && (cat == "IFR" || cat == "LIFR")) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1IMC AT ARR AND ALT (%2, %3)").arg(arrWx.forecast && altWx.forecast ? tl("FORECAST ") : "", arrWx.icao, altWx.icao),
            tl("Destination and alternate are both IFR. Choose an alternate with better weather, or check the minima and the TAF.")
        });
    }
    const struct { const char* place; const std::optional<TafOutlook>& forecast; } ends[] = {{"DEP", m.depForecast}, {"ARR", m.arrForecast}};
    for (const auto& end : ends) {
        if (!end.forecast || !(end.forecast->expected.thunderstorm || end.forecast->possible.thunderstorm)) continue;
        m.alerts.append({AlertLevel::Warning, tl("THUNDERSTORMS FORECAST AT %1 (%2)").arg(end.place, end.forecast->icao),
                         tl("TAF for %1: %2.").arg(formatUtcTimeOnly(end.forecast->at), tafOutlookText(*end.forecast))});
    }
}

// The runway is planned with the wind of now: does it still fit the forecast wind?
void addForecastWindAlert(MissionMetrics& m, const RunwayPlan& rp, const Airport* airport, const std::optional<TafOutlook>& forecast,
                          const Aircraft& ac, const PerformanceTables* tables, const QString& place) {
    if (!airport || !rp.end || !forecast || !forecast->expected.windDirDegTrue || !forecast->expected.windKts) return;
    const auto limit = [](int own, int ofType, int usual) { return own > 0 ? own : ofType > 0 ? ofType : usual; };
    const int maxCross = limit(ac.limits.maxCrosswindKts, tables ? tables->maxCrosswindKts : 0, kDefaultMaxCrosswindKts);
    const int direction = *forecast->expected.windDirDegTrue;
    const int speed = std::max(*forecast->expected.windKts, forecast->expected.gustKts.value_or(0));
    const WindComponents then = windComponents(rp.end->headingTrue, direction, speed);
    const bool cross = then.crosswindKts > maxCross;
    constexpr int kNoticeKts = 5;
    if (!cross && then.tailwindKts() < kNoticeKts) return;
    // Known already from the report of now
    if (rp.wind && !cross && rp.wind->tailwindKts() > 0) return;
    if (cross && std::max(rp.wind ? rp.wind->crosswindKts : 0, rp.gustWind ? rp.gustWind->crosswindKts : 0) > maxCross) return;
    QString better;
    int most = -999;
    for (const RunwayEnd& end : runwayEnds(*airport)) {
        const int head = windComponents(end.headingTrue, direction, speed).headwindKts;
        if (end.lengthFt >= ac.minRunwayFt && end.ident != rp.end->ident && head > most) {
            most = head;
            better = end.ident;
        }
    }
    if (most <= then.headwindKts) better.clear();
    m.alerts.append({AlertLevel::Warning, tl("FORECAST %1 AT %2 (%3 %4)").arg(cross ? tl("CROSSWIND") : tl("TAILWIND"), place, rp.airportIcao, rp.end->ident),
                     tl("TAF for %1: wind %2 at %3 kt, %4 kt %5.%6")
                         .arg(formatUtcTimeOnly(forecast->at)).arg(direction, 3, 10, QChar('0')).arg(speed)
                         .arg(cross ? then.crosswindKts : then.tailwindKts()).arg(cross ? tl("across") : tl("from behind"),
                              better.isEmpty() ? QString() : tl(" Runway ") + better + tl(" fits better."))});
}

constexpr int kCloseToClosingMin = 30;

class MetricsBuilder {
public:
    MetricsBuilder(const Mission& mission, const MissionInputs& in)
        : mission(mission), dep(in.dep), arr(in.arr),
          resolved(in.ac ? std::optional<ResolvedAircraft>(resolvedFor(in)) : std::nullopt),
          ac(resolved ? &resolved->aircraft : nullptr), alt(in.alt), maintenance(in.maintenance), tables(in.tables),
          landingFactor(in.landingFactor), minimums(in.minimums), inTanks(in.inTanks), usedBefore(in.usedBefore), notices(noticesOf(in, mission)) {}

    // The order matters: each step uses the results of the ones before.
    MissionMetrics build() {
        m.hasPerformanceTables = tables != nullptr;
        distances();
        load();
        routeWeather();
        flightProfile();
        routeHazards();
        times();
        forecasts();
        runways();
        noticeAlerts();
        openingHoursAlerts();
        assignmentAlerts();
        if (!ac) return m;
        capacityAlerts();
        runwayAlerts();
        fuelAndBalance();
        landing();
        takeoff();
        altitudeLimits();
        weatherAlerts();
        maintenanceAlerts();
        defectAlerts();
        return m;
    }

private:
    static ResolvedAircraft resolvedFor(const MissionInputs& in) {
        ResolvedAircraft r = resolveAircraft(*in.ac, in.tables);
        r.aircraft.burnCorrectionPct = in.burnCorrectionPct;
        return r;
    }
    void distances();
    void load();
    void routeWeather();
    void flightProfile();
    void routeHazards();
    void times();
    void forecasts();
    bool isLocalFlight() const { return dep && arr && dep->id == arr->id; }
    bool hasOtherAlternate() const { return alt && (!arr || alt->id != arr->id); }
    void runways();
    void assignmentAlerts();
    void capacityAlerts();
    void runwayAlerts();
    void noticeAlerts();
    void openingHoursAlerts();
    void lightsAlert(const RunwayPlan& runway, const Airport* airport, const QDateTime& when, const QString& kind);
    void fuelAndBalance();
    void antiIceFuelAlert();
    void landing();
    void takeoff();
    void altitudeLimits();
    void notInFileAlert(const QString& what, const Airport& airport, const RunwaySurfaceChoice& surface,
                        const RunwayState& state, const QStringList& notCounted);
    static RunwayState plannedState(const Airport& airport, const RunwayPlan& runway, const RunwaySurfaceChoice& surface);
    void weatherAlerts();
    void maintenanceAlerts();
    void defectAlerts();
    bool fallsDueOnFlight(const MaintenanceStatus& st) const;

    const Mission& mission;
    const Airport* dep;
    const Airport* arr;
    const std::optional<ResolvedAircraft> resolved; // the aircraft with the figures of its file filled in
    const Aircraft* ac;
    const Airport* alt;
    const QList<MaintenanceStatus>& maintenance;
    const PerformanceTables* tables;
    const double landingFactor;
    const WeatherMinimums minimums;
    const FuelInTanks inTanks;
    const AircraftUse usedBefore;
    const QList<AirportNotices> notices;
    const WeightBalanceSpec spec = ac ? effectiveWeightSpec(*ac, tables) : WeightBalanceSpec{};
    const StationWeather* depWx = dep ? mission.weather.find(dep->icao) : nullptr;
    const StationWeather* arrWx = arr ? mission.weather.find(arr->icao) : nullptr;
    const bool routeFits = routeFitsAirports(mission.proposedRoute, dep, arr);
    MissionMetrics m;
};

void MetricsBuilder::distances() {
    if (dep && arr) {
        m.greatCircleNm = calculateDistanceNm(*dep, *arr);
        m.distanceNm = m.greatCircleNm;
        m.initialBearing = calculateInitialBearing(*dep, *arr);
    }
    if (routeFits && mission.proposedRoute.routeDistanceNm > 0) {
        m.distanceNm = mission.proposedRoute.routeDistanceNm;
        m.distanceFromRoute = true;
    }
    m.distanceKm = nmToKm(m.distanceNm);
    if (arr && alt && arr->id != alt->id) {
        m.alternateDistanceNm = calculateDistanceNm(*arr, *alt);
        m.alternateDistanceKm = nmToKm(m.alternateDistanceNm);
    }
}

void MetricsBuilder::load() {
    // Load
    m.paxCount = mission.passengers.size();
    for (const auto& p : mission.passengers) {
        m.estimatedPaxWeightKg += p.weightKg > 0 ? p.weightKg : kStandardPaxWeightKg;
    }
    m.cargoWeightKg = mission.payload.hasPayload ? std::max(0.0, mission.payload.weightKg) : 0.0;
    m.baggageWeightKg = std::max(0.0, mission.payload.baggageWeightKg);
    m.totalLoadKg = m.cargoWeightKg + m.baggageWeightKg + m.estimatedPaxWeightKg;
}

void MetricsBuilder::routeWeather() {
    if (routeFits && mission.proposedRoute.cruisingAltFt > 0) m.cruiseAltitudeFt = mission.proposedRoute.cruisingAltFt;
    else if (tables && tables->hasProfile()) m.cruiseAltitudeFt = tables->defaultCruiseAltitude(m.distanceNm);
    else if (ac && ac->cruiseSpeedKts < 300) m.cruiseAltitudeFt = m.distanceNm < 150 ? 12000 : 20000;
    else m.cruiseAltitudeFt = m.distanceNm < 200 ? 25000 : 35000;

    const RouteForecast& forecast = mission.weather.route;
    if (m.distanceNm <= 0 || forecast.routeKey != routeKeyOf(mission)) return; // none, or for another route
    m.cruiseWind = routeWindAt(forecast, m.cruiseAltitudeFt);
}

void MetricsBuilder::routeHazards() {
    if (m.distanceNm <= 0) return;
    constexpr double kClimbNmPer1000Ft = 2.5;
    constexpr double kDescentNmPer1000Ft = 3.0;
    const bool fromTables = m.flightProfile && m.flightProfile->valid;
    m.path.totalNm = m.distanceNm;
    m.path.cruiseFt = m.cruiseAltitudeFt;
    m.path.climbNm = fromTables ? m.flightProfile->climbNm : m.cruiseAltitudeFt / 1000.0 * kClimbNmPer1000Ft;
    m.path.descentNm = fromTables ? m.flightProfile->descentNm : m.cruiseAltitudeFt / 1000.0 * kDescentNmPer1000Ft;
    if (m.cruiseWind) m.routeHazards = hazardsAlong(mission.weather.route, m.path);
}

void MetricsBuilder::flightProfile() {
    // The fuel depends on the takeoff weight and the weight on the fuel: a first guess, then one correction.
    const int entered = mission.estimatedFlightMinutes.value_or(0);
    int planNm = m.distanceNm;
    bool fromRoute = m.distanceFromRoute;
    if (isLocalFlight() && planNm <= 0) { // around the field: as far as it goes in the entered time, or less
        constexpr double kShareOfCruiseSpeed = 0.7;
        planNm = static_cast<int>(entered / 60.0 * (ac ? ac->cruiseSpeedKts : 0) * kShareOfCruiseSpeed);
        fromRoute = true;
        if (tables && tables->hasProfile() && planNm > 0) m.cruiseAltitudeFt = tables->defaultCruiseAltitude(planNm);
    }
    if (!tables || !tables->hasProfile() || planNm <= 0) return;
    const int bow = spec.bowLbs > 0 ? spec.bowLbs : tables->weights.bowLbs;
    const int mtow = spec.mtowLbs > 0 ? spec.mtowLbs : tables->weights.mtowLbs;
    const int zeroFuelLbs = bow + kgToLbs(m.totalLoadKg);
    bool antiIce = mission.antiIce;
    const auto alternateFuel = [&]() {
        return planAlternateLeg(*ac, tables, m.alternateDistanceNm, tables->alternateFuelFlowLph, antiIce).fuelLbs;
    };
    const auto profileFor = [&](int fuelLbs) {
        return computeFlightProfile(*tables, planNm, m.cruiseAltitudeFt, std::min(zeroFuelLbs + fuelLbs, mtow), {}, {}, antiIce,
                                    m.cruiseWind ? m.cruiseWind->headwindKts : 0);
    };

    FlightProfile guess = profileFor(tables->typicalLoadLbs + alternateFuel());
    if (antiIce && !guess.valid) { // the file has no such rows: without anti-ice is better than nothing, with an alert
        antiIce = false;
        guess = profileFor(tables->typicalLoadLbs + alternateFuel());
    }
    const int alternateLbs = alternateFuel();
    const int reserveLbs = guess.holdingReserveLbs;
    const double contingency = tables->contingencyPercent;
    const int headwind = m.cruiseWind ? m.cruiseWind->headwindKts : 0;
    const auto routingFor = [&](const FlightProfile& p) {
        RoutingAllowance r = routingAllowance(p, planNm, fromRoute, headwind);
        if (const int longer = entered - p.totalFlightMin - r.minutes; p.valid && longer > 0) {
            r.enteredMinutes = longer;
            r.minutes += longer;
            r.fuelLbs += static_cast<int>(std::lround(longer / 60.0 * p.cruiseFuelFlowLph));
        }
        return r;
    };
    const int routingLbs = routingFor(guess).fuelLbs;
    const int contingencyLbs = static_cast<int>(std::lround((guess.tripFuelLbs + routingLbs) * (contingency / 100.0)));
    m.flightProfile = profileFor(guess.tripFuelLbs + routingLbs + contingencyLbs + alternateLbs + reserveLbs + mission.extraFuelLbs);
    m.fuel.routing = routingFor(*m.flightProfile);
}

void MetricsBuilder::times() {
    const int cruiseSpeed = ac ? ac->cruiseSpeedKts : 450;
    RoutingAllowance& routing = m.fuel.routing;
    if (mission.estimatedFlightMinutes.has_value() && *mission.estimatedFlightMinutes > 0) {
        m.estimatedMinutes = *mission.estimatedFlightMinutes; // as entered, with everything
    } else if (m.flightProfile.has_value() && m.flightProfile->valid && m.flightProfile->totalFlightMin > 0) {
        m.estimatedMinutes = m.flightProfile->totalFlightMin + routing.minutes;
    } else {
        // This estimate has minutes for the departure and the approach already
        const int speed = cruiseSpeed - (m.cruiseWind ? m.cruiseWind->headwindKts : 0);
        const int planned = estimateFlightMinutes(m.distanceNm, speed);
        if (!m.distanceFromRoute) routing.extraNm = static_cast<int>(std::lround(m.distanceNm * kDirectExtraPercent / 100.0));
        m.estimatedMinutes = estimateFlightMinutes(m.distanceNm + routing.extraNm, speed);
        routing.minutes = m.estimatedMinutes - planned;
    }
    if (ac && m.alternateDistanceNm > 0) {
        m.alternateMinutes = planAlternateLeg(*ac, tables, m.alternateDistanceNm, 1100.0).minutes;
    }

    const QDateTime depDt = parseUtcDateTime(mission.departureDateTimeUtc);
    if (depDt.isValid()) {
        m.etaUtc = depDt.addSecs(static_cast<qint64>(m.estimatedMinutes) * 60);
    }
}

void MetricsBuilder::forecasts() {
    const QDateTime departure = parseUtcDateTime(mission.departureDateTimeUtc), fetched = parseUtcDateTime(mission.weather.fetchedAtUtc);
    const auto outlook = [&](const StationWeather* wx, const QDateTime& at) -> std::optional<TafOutlook> {
        if (!wx || wx->tafRaw.isEmpty() || !at.isValid()) return std::nullopt;
        auto o = tafAt(parseTaf(wx->tafRaw, fetched.isValid() ? fetched : departure), at);
        if (o) o->icao = wx->icao;
        return o;
    };
    m.depForecast = outlook(depWx, departure);
    m.arrForecast = outlook(arrWx, m.etaUtc);
    if (alt) m.altForecast = outlook(mission.weather.find(alt->icao), m.etaUtc.addSecs(m.alternateMinutes * 60));
}

void MetricsBuilder::runways() {
    // Runways & weather
    const int minRwy = ac ? ac->minRunwayFt : 0;
    const auto& route = mission.proposedRoute;
    const QString lnmDepRwy = (route.hasRoute && dep && route.departureIdent.compare(dep->icao, Qt::CaseInsensitive) == 0)
        ? route.departureRunway : QString{};
    const QString lnmArrRwy = (route.hasRoute && arr && route.destinationIdent.compare(arr->icao, Qt::CaseInsensitive) == 0)
        ? route.destinationRunway : QString{};
    m.depRunway = planRunway(dep, mission.departureRunway, lnmDepRwy, depWx, minRwy, false);
    m.arrRunway = planRunway(arr, mission.arrivalRunway, lnmArrRwy, arrWx, minRwy, true);
    m.takeoffConditions = takeoffConditions(dep, m.depRunway, depWx);
    m.landingConditions = takeoffConditions(arr, m.arrRunway, arrWx);
    m.depSurface = runwaySurface(mission.departureSurface, depWx);
    m.arrSurface = runwaySurface(mission.arrivalSurface, arrWx);
}

void MetricsBuilder::assignmentAlerts() {
    if (const ProposedRoute& route = mission.proposedRoute; route.hasRoute && !routeFits) {
        const auto end = [](const QString& ident, const auto& waypoint) { return ident.isEmpty() ? waypoint() : ident; };
        m.alerts.append({
            AlertLevel::Danger,
            tl("ROUTE IS FOR OTHER AIRPORTS"),
            tl("The attached route goes from %1 to %2, this mission from %3 to %4. It is not used: attach a new one, or clear it.")
                .arg(end(route.departureIdent, [&] { return route.waypoints.isEmpty() ? QString("?") : route.waypoints.first().ident; }),
                     end(route.destinationIdent, [&] { return route.waypoints.isEmpty() ? QString("?") : route.waypoints.last().ident; }),
                     dep ? dep->icao : QString("?"), arr ? arr->icao : QString("?"))
        });
    }
    if (dep && arr && dep->id == arr->id) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("SAME DEPARTURE & ARRIVAL"),
            m.distanceNm <= 0 && m.estimatedMinutes <= 0
                ? tl("Local flight: enter the flight time for the fuel and the weights.")
                : tl("Departure and arrival airfield are identical (local / round-robin flight).")
        });
    }

    if (!ac) {
        m.alerts.append({
            AlertLevel::Info,
            tl("NO AIRCRAFT ASSIGNED"),
            tl("Assign an aircraft to run range, runway, PAX, and payload weight checks.")
        });
        return;
    }
}

void MetricsBuilder::capacityAlerts() {
    if (m.distanceNm > ac->maxRangeNm) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("EXCEEDS AIRCRAFT RANGE"),
            tl("Route is %1 NM; %2 (%3) max range is %4 NM%5. A fuel stop is needed: More > Plan Fuel Stop.")
                .arg(m.distanceNm).arg(ac->tailNumber, ac->model).arg(ac->maxRangeNm).arg(estimateNote(resolved->sources.maxRangeNm))
        });
    } else if (m.distanceNm > static_cast<int>(ac->maxRangeNm * 0.88)) {
        const int pct = ac->maxRangeNm > 0 ? (m.distanceNm * 100 / ac->maxRangeNm) : 100;
        m.alerts.append({
            AlertLevel::Warning,
            tl("NEAR MAXIMUM RANGE"),
            tl("Route uses %1% of %2 nominal range. Verify headwinds & reserves.")
                .arg(pct).arg(ac->tailNumber)
        });
    }

    if (m.paxCount > ac->maxPassengers) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("PAX CAPACITY EXCEEDED"),
            tl("%1 PAX scheduled; %2 max cabin capacity is %3 PAX%4.")
                .arg(m.paxCount).arg(ac->tailNumber).arg(ac->maxPassengers).arg(estimateNote(resolved->sources.maxPassengers))
        });
    }

    if (shownLoad(m.totalLoadKg) > shownLoad(ac->maxPayloadKg)) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("MAX PAYLOAD EXCEEDED"),
            tl("Est. total load %1 (PAX + baggage + cargo) exceeds %2 limit (%3%4).")
                .arg(loadText(m.totalLoadKg), ac->tailNumber, loadText(ac->maxPayloadKg), estimateNote(resolved->sources.maxPayloadKg))
        });
    }
}

void MetricsBuilder::noticeAlerts() {
    if (!isActiveStatus(mission.status)) return;
    for (const AirportNotices& a : notices) {
        QStringList closures;
        for (const AirportNotice& n : a.notices) if (!n.closes.isEmpty()) closures << noticeText(n);
        if (closures.isEmpty()) continue;
        m.alerts.append({a.closed ? AlertLevel::Danger : AlertLevel::Warning, QString(a.closed ? tl("%1 AIRPORT CLOSED (%2)") : tl("RUNWAY CLOSED AT %1 (%2)")).arg(a.place, a.icao),
                         closures.join("\n")});
    }
}

void MetricsBuilder::openingHoursAlerts() {
    if (!isActiveStatus(mission.status)) return;
    const QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    const auto check = [&](const Airport* airport, const QDateTime& when, const QString& place, bool arriving) {
        if (!airport) return;
        const OpenState state = openState(*airport, when);
        if (!state.known) return;
        const QString zone = state.guessedZone ? tl(" Its time zone is a guess: check it in the airport directory.") : "";
        const QString hours = tl("%1 is open %2 (local time).").arg(airport->icao, airport->openingHours.trimmed());
        if (!state.open) {
            QString text = tl("%1 The flight is there at %2.").arg(hours, openTimeText(*airport, when));
            if (state.nextOpen.isValid()) {
                text += tl(" It opens on ") + openTimeText(*airport, state.nextOpen) + ".";
                if (place == "ARR" && etd.isValid()) text += tl(" Leave at %1Z or later to land then.").arg(textLocale().toString(state.nextOpen.addSecs(-etd.secsTo(when)), "dd MMM HH:mm"));
            }
            m.alerts.append({AlertLevel::Warning, tl("AIRPORT NOT OPEN AT THAT TIME (%1 %2)").arg(place, airport->icao), text + zone});
        } else if (state.closes.isValid() && when.secsTo(state.closes) < kCloseToClosingMin * 60) {
            m.alerts.append({AlertLevel::Info, tl("%1 CLOSES %2 MIN AFTER THE %3").arg(airport->icao).arg(when.secsTo(state.closes) / 60).arg(arriving ? tl("ARRIVAL") : tl("DEPARTURE")),
                             tl("%1 It closes on %2: a delay does not fit.%3").arg(hours, openTimeText(*airport, state.closes), zone)});
        }
    };
    check(dep, etd, "DEP", false);
    check(arr, m.etaUtc, "ARR", true);
    if (alt && m.etaUtc.isValid()) check(alt, m.etaUtc.addSecs(m.alternateMinutes * 60), "ALTN", true);
}

// A runway list that knows of no light at all says nothing
void MetricsBuilder::lightsAlert(const RunwayPlan& runway, const Airport* airport, const QDateTime& when, const QString& kind) {
    if (!airport || !runway.end || !isNight(airport->latitude, airport->longitude, when)) return;
    const auto& all = airport->runways;
    const auto it = std::find_if(all.cbegin(), all.cend(), [&](const Runway& r) {
        return normalizeRunwayIdent(r.leIdent) == runway.end->ident || normalizeRunwayIdent(r.heIdent) == runway.end->ident;
    });
    if (it == all.cend() || it->lighted) return;
    QStringList lit;
    for (const Runway& r : all) if (r.lighted && !r.closed) lit << r.leIdent + "/" + r.heIdent;
    m.alerts.append({AlertLevel::Warning, tl("NIGHT, AND NO RUNWAY LIGHTS (%1 %2)").arg(kind, airport->icao),
                     tl("It is dark there at %1, and runway %2 has no lights in the runway list. %3")
                         .arg(formatUtcTimeOnly(when), runway.end->ident,
                              lit.isEmpty() ? tl("No runway there has.") : tl("Lit: ") + lit.join(", ") + ".")});
}

void MetricsBuilder::runwayAlerts() {
    if (isActiveStatus(mission.status)) {
        lightsAlert(m.depRunway, dep, parseUtcDateTime(mission.departureDateTimeUtc), "DEP");
        lightsAlert(m.arrRunway, arr, m.etaUtc, "ARR");
    }
    addPlannedRunwayAlert(m, m.depRunway, dep, mission.departureRunway, "DEP");
    addPlannedRunwayAlert(m, m.arrRunway, arr, mission.arrivalRunway, "ARR");
    addRunwayLengthAlert(m, m.depRunway, dep, *ac, "DEP", false);
    addRunwayLengthAlert(m, m.arrRunway, arr, *ac, "ARR", true);
    if (alt) {
        const auto altLongest = longestRunwayFt(*alt);
        if (altLongest.has_value() && *altLongest < ac->minRunwayFt) {
            m.alerts.append({
                AlertLevel::Warning,
                tl("SHORT ALT RUNWAY (%1)").arg(alt->icao),
                tl("Alternate %1 max runway is %2 ft; %3 requires %4 ft.")
                    .arg(alt->icao).arg(*altLongest).arg(ac->model).arg(ac->minRunwayFt)
            });
        }
    }
}

void MetricsBuilder::fuelAndBalance() {
    // Fuel and weight & balance
    if (m.distanceNm > 0 || (isLocalFlight() && m.estimatedMinutes > 0)) {
        FuelPlan fp = planFuel(*ac, tables, m.estimatedMinutes, m.alternateDistanceNm, m.flightProfile, m.fuel.routing, mission.extraFuelLbs);
        fp.inTanks = inTanks;
        if (spec.hasWeights()) {
            WeightBalanceInput wbIn;
            wbIn.passengers = mission.passengers;
            wbIn.baggageKg = m.baggageWeightKg;
            wbIn.cargoKg = m.cargoWeightKg;
            wbIn.rampFuelLbs = fp.totalRequiredLbs;
            wbIn.taxiFuelLbs = fp.taxiFuelLbs;
            wbIn.tripFuelLbs = fp.tripFuelLbs;
            m.wb = computeWeightBalance(spec, wbIn);
            fp.estimatedBowLbs = spec.bowLbs;
            fp.estimatedTowLbs = m.wb.takeoff.weightLbs;
            fp.mtowLbs = spec.mtowLbs;
        }
        m.fuel = fp;

        if (fp.isCategoryEstimate) {
            m.alerts.append({
                AlertLevel::Warning,
                tl("FUEL IS A CATEGORY ESTIMATE"),
                tables ? tl("The aircraft file %1 has no climb, cruise and descent tables for this flight: trip fuel "
                                 "and reserve are typical figures for a %2. Check them before flight.")
                             .arg(tables->name, ac->category.isEmpty() ? tl("aircraft of this size") : ac->category)
                       : tl("No aircraft file for %1: fuel is a typical figure for a %2. Add an aircraft file for the "
                                 "type for real figures.")
                             .arg(ac->icaoType.isEmpty() ? ac->model : ac->icaoType,
                                  ac->category.isEmpty() ? tl("aircraft of this size") : ac->category)
            });
        }

        if (!m.distanceFromRoute && m.distanceNm > 0 && (routeFits || !mission.proposedRoute.hasRoute)) { // else it has its own alert
            m.alerts.append({
                AlertLevel::Warning,
                tl("FUEL WITHOUT A ROUTE"),
                tl("No route is attached: the fuel is for the straight line of %1 NM and %2 % more. Find a route in the "
                        "second step of the mission form for the real distance.").arg(m.distanceNm).arg(kDirectExtraPercent, 0, 'f', 0)
            });
        }
        if (fp.usableFuelLbs > 0 && fp.totalRequiredLbs > fp.usableFuelLbs) {
            m.alerts.append({
                AlertLevel::Danger,
                tl("INSUFFICIENT FUEL"),
                tl("Required fuel %1 exceeds %2 usable capacity %3.").arg(weightInBothUnits(fp.totalRequiredLbs)).arg(ac->tailNumber).arg(weightInBothUnits(fp.usableFuelLbs))
            });
        }
        addWeightBalanceAlerts(m, *ac);
        antiIceFuelAlert();
    }
}

void MetricsBuilder::antiIceFuelAlert() {
    if (!mission.antiIce) return;
    const bool profileCounts = m.flightProfile && m.flightProfile->valid && m.flightProfile->antiIce;
    if (profileCounts && tables->antiIceFuelFactor > 1.0) return;
    m.alerts.append({
        AlertLevel::Warning,
        profileCounts ? tl("CRUISE FUEL WITHOUT ANTI-ICE") : tl("FUEL WITHOUT ANTI-ICE"),
        profileCounts ? tl("Anti-ice is on, but the aircraft file has no factor for the fuel flow in the cruise. Add fuel for it.")
                      : tl("Anti-ice is on, but there are no climb and descent figures for it. Add fuel for it.")
    });
}

// A tailwind counts, a headwind does not: it may be gone when the aircraft gets there.
RunwayState MetricsBuilder::plannedState(const Airport& airport, const RunwayPlan& runway, const RunwaySurfaceChoice& surface) {
    RunwayState state;
    state.surface = surface.surface;
    if (runway.end) {
        state.slopePercent = runwaySlopePercent(airport, *runway.end).value_or(0.0);
        state.headwindKts = std::min(0, countedHeadwind(runway.wind, runway.gustWind));
    }
    return state;
}

void MetricsBuilder::notInFileAlert(const QString& what, const Airport& airport, const RunwaySurfaceChoice& surface,
                                    const RunwayState& state, const QStringList& notCounted) {
    constexpr double kWorthMentioningPercent = 1.0;
    QStringList missing = notCounted;
    missing.removeAll(tl("tailwind")); // has its own alert
    if (std::abs(state.slopePercent) < kWorthMentioningPercent) missing.removeIf([](const QString& s) { return s == tl("uphill slope") || s == tl("downhill slope"); });
    if (!missing.isEmpty()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("%1 FIGURE INCOMPLETE (%2)").arg(what.toUpper(), airport.icao),
            tl("The aircraft file has no figures for: %1. The %2 distance is for a dry, level runway; add a margin.")
                .arg(missing.join(", "), what)
        });
    } else if (surface.snowOrIce && !tables->runwayConditions.isEmpty()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("RUNWAY MAY BE COVERED (%1)").arg(airport.icao),
            tl("Snow or ice is reported. The %1 distance is for a wet runway; choose the surface from the runway report in the mission.")
                .arg(what)
        });
    }
}

void MetricsBuilder::landing() {
    if (!tables || tables->landing.isEmpty() || !arr) return;
    const TakeoffConditions& lc = m.landingConditions;
    const int weightLbs = m.wb.available ? m.wb.landing.weightLbs : tables->typicalTakeoffLbs - m.fuel.tripFuelLbs;
    const RunwayState state = plannedState(*arr, m.arrRunway, m.arrSurface);
    const int runwayFt = m.arrRunway.availableFt;
    const LandingResult ld = computeLanding(*tables, weightLbs, lc.pressureAltFt, lc.oatC, mission.landingFlaps, state, runwayFt,
                                            landingFactor);
    m.landing = ld;
    m.missedApproachPercent = climbGradientPercent(*tables, "approach", lc.pressureAltFt, lc.oatC, weightLbs, mission.antiIce);
    if (!ld.valid) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("NO LANDING FIGURE (%1)").arg(arr->icao),
            tl("The aircraft file has no landing figures for flaps %1. Choose another setting in the mission.").arg(ld.flaps)
        });
        return;
    }

    const QString runwayName = m.arrRunway.end ? " (RWY " + m.arrRunway.end->ident + ")" : "";
    if (!ld.hasFigures()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("NO LANDING FIGURE (%1)").arg(arr->icao),
            ld.limitReason + tl(". Do not dispatch on these figures.")
        });
    } else if (ld.tooLong()) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("LANDING DISTANCE (%1)").arg(arr->icao),
            tl("Landing distance %1 ft at %2 exceeds the %3 ft available%4.").arg(ld.distanceFt).arg(weightText(weightLbs)).arg(runwayFt).arg(runwayName)
        });
    } else if (ld.overPlanning()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("LANDING MARGIN (%1)").arg(arr->icao),
            tl("The planning rule asks for %1 ft of runway and %2 ft are available%3. The landing distance itself is %4 ft.")
                .arg(ld.planningDistanceFt).arg(runwayFt).arg(runwayName).arg(ld.distanceFt)
        });
    }
    // Above the structural limit there is an alert already.
    const bool belowStructure = spec.mlwLbs <= 0 || weightLbs <= spec.mlwLbs;
    if (ld.weightLimitLbs && weightLbs > *ld.weightLimitLbs && belowStructure) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("LANDING WEIGHT LIMIT (%1)").arg(arr->icao),
            tl("Landing weight %1 exceeds %2 for the missed approach climb and the brakes at PA %3 ft / %4 C.").arg(weightText(weightLbs)).arg(*ld.weightLimitLbs > 0 ? tl("the %1 allowed").arg(weightText(*ld.weightLimitLbs)) : tl("what the chart covers")).arg(lc.pressureAltFt).arg(lc.oatC)
        });
    }
    notInFileAlert(tl("landing"), *arr, m.arrSurface, state, ld.notCounted);
}

void MetricsBuilder::altitudeLimits() {
    if (!tables) return;
    if (tables->maxAirportAltitudeFt > 0) {
        for (const auto& [airport, conditions] : {std::pair(dep, &m.takeoffConditions), std::pair(arr, &m.landingConditions)}) {
            if (!airport || conditions->pressureAltFt <= tables->maxAirportAltitudeFt) continue;
            m.alerts.append({
                AlertLevel::Danger,
                tl("AIRPORT TOO HIGH (%1)").arg(airport->icao),
                tl("Pressure altitude %1 ft is above the %2 ft limit of the %3 for takeoff and landing.")
                    .arg(conditions->pressureAltFt).arg(tables->maxAirportAltitudeFt).arg(tables->name)
            });
        }
    }
    const int cruiseFt = routeFits ? mission.proposedRoute.cruisingAltFt : 0;
    if (tables->maxAltitudeFt > 0 && cruiseFt > tables->maxAltitudeFt) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("CRUISE LEVEL TOO HIGH"),
            tl("The flight plan cruises at %1 ft; the %2 is limited to %3 ft.").arg(cruiseFt).arg(tables->name).arg(tables->maxAltitudeFt)
        });
    }
}

void MetricsBuilder::takeoff() {
    // Takeoff speeds and field length with the flaps and anti-ice of the mission, at METAR or ISA conditions
    if (!tables || !tables->hasTakeoff() || !dep) return;
    const int weightLbs = m.wb.available ? m.wb.takeoff.weightLbs : tables->typicalTakeoffLbs;
    const TakeoffConditions& tc = m.takeoffConditions;
    const int runwayFt = m.depRunway.availableFt;
    const RunwayState state = plannedState(*dep, m.depRunway, m.depSurface);
    const TakeoffResult to = computeTakeoff(*tables, weightLbs, tc.pressureAltFt, tc.oatC, mission.takeoffFlaps, mission.antiIce,
                                            runwayFt, state);
    m.takeoff = to;
    if (!mission.antiIce && depWx && icingOnGround(*depWx)) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("ICING AT DEP, ANTI-ICE OFF (%1)").arg(dep->icao),
            tl("Rain, snow or fog at 10 C or colder. The takeoff, climb and fuel figures are without anti-ice; switch it on in the mission.")
        });
    }
    if (!to.valid) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("NO TAKEOFF FIGURE (%1)").arg(dep->icao),
            tl("The aircraft file has no takeoff figures for flaps %1 %2 anti-ice. Choose another setting in the mission.")
                .arg(to.flaps, mission.antiIce ? tl("with") : tl("without"))
        });
        return;
    }
    m.takeoffLimits = takeoffWeightLimits(*tables, spec, tc.pressureAltFt, tc.oatC, runwayFt, m.fuel.tripFuelLbs,
                                          m.landing ? m.landing->weightLimitLbs.value_or(0) : 0, to.flaps, to.antiIce, state);
    m.climbOutPercent = climbGradientPercent(*tables, "second", tc.pressureAltFt, tc.oatC, weightLbs, to.antiIce, to.flaps);
    if (!tables->climbGradients.isEmpty()) {
        m.oneEngineCeilingFt = oneEngineCeilingFt(*tables, weightLbs - (m.flightProfile ? m.flightProfile->climbFuelLbs : 0), 0, to.antiIce);
    }

    if (to.outOfChart) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("T/O OUTSIDE CHART (%1)").arg(dep->icao),
            to.limitReason + tl(". There is no takeoff data for this; do not dispatch on these figures.")
        });
    } else if (to.exceedsLimit) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("TAKEOFF WAT LIMIT"),
            tl("TOW %1 at PA %2 ft / %3 C exceeds the takeoff chart limit.").arg(weightText(to.inputWeightLbs)).arg(tc.pressureAltFt).arg(tc.oatC)
        });
    } else if (to.valid && runwayFt > 0 && to.fieldLengthFt > runwayFt) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("T/O FIELD LENGTH (%1)").arg(dep->icao),
            tl("Required flaps %1 T/O field length %2 ft exceeds available runway %3 ft%4.")
                .arg(to.flaps).arg(to.fieldLengthFt).arg(runwayFt)
                .arg(m.depRunway.end ? " (RWY " + m.depRunway.end->ident + ")" : "")
        });
    }
    const auto climb = takeoffClimbLimitLbs(*tables, tc.pressureAltFt, tc.oatC, to.flaps, to.antiIce);
    if (!climb && !tables->takeoffLimits.isEmpty()) {
        m.alerts.append({
            AlertLevel::Warning,
            tl("CLIMB LIMIT NOT KNOWN (%1)").arg(dep->icao),
            tl("The aircraft file has climb limits for the takeoff weight, but not for flaps %1 %2 anti-ice.")
                .arg(to.flaps, to.antiIce ? tl("with") : tl("without"))
        });
    }
    const bool belowStructure = spec.mtowLbs <= 0 || weightLbs <= spec.mtowLbs;
    if (climb && weightLbs > *climb && !to.exceedsLimit && belowStructure) {
        m.alerts.append({
            AlertLevel::Danger,
            tl("TAKEOFF CLIMB LIMIT (%1)").arg(dep->icao),
            (*climb > 0 ? tl("TOW %1 exceeds the %2 that still climb well enough with one engine at PA %3 ft / %4 C.")
                              .arg(weightText(weightLbs), weightText(*climb))
                        : tl("TOW %1: the climb with one engine allows no takeoff at PA %2 ft / %3 C.").arg(weightText(weightLbs)))
                .arg(tc.pressureAltFt).arg(tc.oatC)
        });
    }
    notInFileAlert(tl("takeoff"), *dep, m.depSurface, state, to.notCounted);
}

void MetricsBuilder::weatherAlerts() {
    const auto note = [](const QStringList& notCounted, const QString& distance) {
        return notCounted.contains(tl("tailwind")) ? tl("The %1 is a zero-wind figure; add a tailwind margin.").arg(distance)
                                               : tl("It is counted in the %1.").arg(distance);
    };
    addWindAlerts(m, m.depRunway, *ac, tables, "DEP", m.takeoff && m.takeoff->valid ? note(m.takeoff->notCounted, tl("takeoff field length")) : QString());
    addWindAlerts(m, m.arrRunway, *ac, tables, "ARR", m.landing && m.landing->valid ? note(m.landing->notCounted, tl("landing distance")) : QString());
    const StationWeather* altWx = hasOtherAlternate() ? mission.weather.find(alt->icao) : nullptr;
    const PlannedWeather atDep = plannedWeather(depWx, m.depForecast), atArr = plannedWeather(arrWx, m.arrForecast), atAlt = plannedWeather(altWx, m.altForecast);
    addWeatherAlerts(m, atDep, atArr, atAlt, hasOtherAlternate());
    addMinimumsAlert(m, minimums, atDep, "DEP");
    addMinimumsAlert(m, minimums, atArr, "ARR");
    addMinimumsAlert(m, minimums, atAlt, "ALT");
    addForecastWindAlert(m, m.depRunway, dep, m.depForecast, *ac, tables, "DEP");
    addForecastWindAlert(m, m.arrRunway, arr, m.arrForecast, *ac, tables, "ARR");
    if (!isActiveStatus(mission.status)) return;
    const QString file = tables ? tables->identity() : QString("none");
    if (!mission.signedAircraftFile.isEmpty() && mission.signedAircraftFile != file && mission.status != MissionStatus::InFlight) {
        m.alerts.append({AlertLevel::Warning, tl("AIRCRAFT FILE CHANGED"),
                         tl("Signed with: %1. Now: %2. Check the figures and sign again.").arg(shownAircraftFile(mission.signedAircraftFile), shownAircraftFile(file))});
    }
    for (const RouteHazard& h : m.routeHazards) {
        const bool storm = h.kind == RouteHazard::kStorm;
        m.alerts.append({storm || h.severe ? AlertLevel::Warning : AlertLevel::Info,
                         storm ? tl("STORMS ON THE ROUTE") : tl("TURBULENCE ON THE ROUTE"), hazardText(h)});
    }
}

// In the air the time counts on: an inspection that is fine today can be overdue on landing.
bool MetricsBuilder::fallsDueOnFlight(const MaintenanceStatus& st) const {
    if (mission.status == MissionStatus::InFlight) return false; // too late to change anything
    return (st.hoursRemaining && *st.hoursRemaining < (usedBefore.minutes + m.estimatedMinutes) / 60.0) ||
           (st.cyclesRemaining && *st.cyclesRemaining < usedBefore.flights + 1) ||
           (st.dueDate.isValid() && m.etaUtc.isValid() && st.dueDate < m.etaUtc.date());
}

void MetricsBuilder::defectAlerts() {
    if (!isActiveStatus(mission.status)) return;
    const QDate landingDay = (m.etaUtc.isValid() ? m.etaUtc : parseUtcDateTime(mission.departureDateTimeUtc)).date();
    for (const Defect& d : unfixedDefects(*ac)) {
        const DefectState state = defectState(d, landingDay);
        const QString text = defectText(d, landingDay) + ".";
        if (isOnTheGround(state)) {
            m.alerts.append({AlertLevel::Danger, tl("DEFECT %1 (%2)").arg(toString(state), ac->tailNumber), text});
        } else if (d.maxFlightLevel > 0 && m.cruiseAltitudeFt > d.maxFlightLevel * 100) {
            m.alerts.append({AlertLevel::Danger, tl("CRUISE ABOVE THE LIMIT OF A DEFECT (%1)").arg(ac->tailNumber), text});
        } else {
            m.alerts.append({d.restriction.isEmpty() ? AlertLevel::Info : AlertLevel::Warning, tl("DEFERRED DEFECT (%1)").arg(ac->tailNumber), text});
        }
    }
}

void MetricsBuilder::maintenanceAlerts() {
    if (isActiveStatus(mission.status)) {
        for (const auto& st : maintenance) {
            if (st.state == MaintenanceState::Overdue) {
                m.alerts.append({
                    AlertLevel::Danger,
                    tl("MAINTENANCE OVERDUE (%1)").arg(ac->tailNumber),
                    tl("%1: %2.").arg(st.name, st.summary)
                });
            } else if (fallsDueOnFlight(st)) {
                m.alerts.append({
                    AlertLevel::Danger,
                    tl("MAINTENANCE DUE BEFORE ARRIVAL (%1)").arg(ac->tailNumber),
                    usedBefore.flights == 0
                        ? tl("%1: %2 today, not enough for this flight.").arg(st.name, st.summary)
                        : tl("%1: %2 today, and %3 planned flight(s) of the aircraft before this one take %4.")
                              .arg(st.name, st.summary).arg(usedBefore.flights).arg(formatDuration(usedBefore.minutes))
                });
            } else if (st.state == MaintenanceState::DueSoon) {
                m.alerts.append({
                    AlertLevel::Warning,
                    tl("MAINTENANCE DUE SOON (%1)").arg(ac->tailNumber),
                    tl("%1: %2.").arg(st.name, st.summary)
                });
            }
        }
    }
}

} // namespace

QString RunwaySurfaceChoice::label() const { return surface.toUpper() + (fromMetar ? " (METAR)" : ""); }

RunwaySurfaceChoice runwaySurface(const QString& chosen, const StationWeather* weather) {
    RunwaySurfaceChoice c;
    if (!chosen.trimmed().isEmpty()) {
        c.surface = chosen.trimmed();
        return c;
    }
    if (!weather) return c;
    const RunwaySurface now = surfaceFromMetar(weather->metarRaw);
    if (now.wet) {
        c.surface = kWetRunway;
        c.fromMetar = true;
    }
    c.snowOrIce = now.snowOrIce;
    return c;
}

QString runwayStateLabel(const RunwayState& state, const RunwaySurfaceChoice& surface) {
    QStringList parts;
    if (surface.surface != kDryRunway) parts << surface.label();
    if (state.headwindKts != 0) {
        parts << QString("%1 %2 KT").arg(state.headwindKts < 0 ? tl("TAILWIND") : tl("HEADWIND")).arg(std::abs(state.headwindKts));
    }
    if (std::abs(state.slopePercent) >= 0.05) {
        parts << QString("%1 % %2").arg(std::abs(state.slopePercent), 0, 'f', 1).arg(state.slopePercent < 0 ? tl("DOWNHILL") : tl("UPHILL"));
    }
    return parts.join(" | ");
}

MissionMetrics computeMissionMetrics(const Mission& mission, const MissionInputs& in) {
    return MetricsBuilder(mission, in).build();
}

MissionMetrics computeMissionMetrics(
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
    if (ac) in.burnCorrectionPct = ac->burnCorrectionPct;
    return computeMissionMetrics(mission, in);
}

QStringList MissionMetrics::forecastLines(const QString& icao) const {
    QStringList out;
    const struct { QString when; const std::optional<TafOutlook>& forecast; } all[] = {{tl("AT ETD"), depForecast}, {tl("AT ETA"), arrForecast}, {tl("IF DIVERTED"), altForecast}};
    for (const auto& a : all) {
        if (a.forecast && a.forecast->icao == icao) out << QString("%1 %2  %3").arg(a.when, formatUtcTimeOnly(a.forecast->at), tafOutlookText(*a.forecast));
    }
    return out;
}

} // namespace apron
