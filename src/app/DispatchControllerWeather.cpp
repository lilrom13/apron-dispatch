// Part of DispatchController: the weather of a mission, and X-Plane's forecast.
#include "DispatchController.h"
#include "domain/AviationCalc.h"
#include "domain/Geo.h"
#include "domain/RunwayPlanning.h"
#include "services/WeatherService.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace apron {

// ---- Weather ----------------------------------------------------------------------------------

bool DispatchController::xplaneWeatherTimeKnown() const {
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    return isXPlaneConnected() && st.weatherSource >= 0 && st.weatherTimeSourceKnown && st.simZuluSec >= 0.0 &&
           st.simLocalSec >= 0.0 && st.simLocalDayOfYear >= 0;
}

void DispatchController::fetchWeather(const QString& missionId) {
    if (!findMission(missionId)) return;
    m_realWorldAsked.remove(missionId);
    if (xplaneWeatherTimeKnown()) return fetchWeatherNow(missionId);
    if (!m_weatherWaiting.contains(missionId)) m_weatherWaiting << missionId;
    if (m_weatherWait->isActive()) return;
    emit statusMessage(tl("FETCHING WEATHER: LOOKING FOR X-PLANE ..."));
    m_weatherWaitOpenedLink = !m_xplane->isActive();
    if (!isXPlaneConnected()) connectXPlane(); // also asks again at once while it waits for the simulator
    m_weatherWait->start();
}

void DispatchController::finishWeatherWait() {
    m_weatherWait->stop();
    // Keep the connection when the simulator answered: the charts and the forecast follow its clock too
    if (m_weatherWaitOpenedLink && !isXPlaneConnected()) disconnectXPlane();
    m_weatherWaitOpenedLink = false;
    const QStringList missions = std::exchange(m_weatherWaiting, {});
    for (const QString& id : missions) fetchWeatherNow(id);
}

QStringList DispatchController::weatherIcaos(const Mission& m) const {
    QStringList icaos;
    for (const QString& id : {m.departureAirportId, m.arrivalAirportId, m.alternateAirportId}) {
        if (const Airport* a = findAirport(id)) icaos << a->icao;
    }
    return icaos;
}

void DispatchController::fetchRealWorldWeather(const QString& missionId) {
    const auto m = findMission(missionId);
    if (!m) return;
    m_weatherWaiting.removeAll(missionId); // a wait for X-Plane would answer after this one
    const QStringList icaos = weatherIcaos(*m);
    if (icaos.isEmpty()) {
        emit weatherFailed(missionId, tl("The mission has no airports to fetch weather for."));
        return;
    }
    m_realWorldAsked.insert(missionId);
    emit statusMessage(tl("FETCHING REAL-WORLD METAR/TAF FOR ") + icaos.join(", ") + " ...");
    m_weather->fetch(missionId, icaos);
}

void DispatchController::fetchWeatherNow(const QString& missionId) {
    const auto m = findMission(missionId);
    if (!m) return;
    const QStringList icaos = weatherIcaos(*m);
    if (icaos.isEmpty()) {
        emit weatherFailed(missionId, tl("The mission has no airports to fetch weather for."));
        return;
    }
    if (isXPlaneConnected()) return fetchWeatherFromXPlane(*m, icaos, resolveXPlaneRouteWeather(m->id));
    // X-Plane not answering (not started, or no flight loaded): its weather files for the departure time
    if (const QDateTime etd = parseUtcDateTime(m->departureDateTimeUtc); etd.isValid()) {
        // A departure later today has no file yet: X-Plane's newest one is the weather it would fly in now
        const QDateTime when = std::min(etd, QDateTime::currentDateTimeUtc());
        const XPlaneRouteWeatherReport files = m_xplaneWxReader.resolveRouteAndVicinityWeather(
            m_store->data().settings.xplaneFolder, &*m, m_store->data().airports, nullptr, false, when);
        const bool hasOne = std::any_of(files.stations.cbegin(), files.stations.cend(), [&](const RouteWeatherStation& s) {
            return s.fromXPlaneRealWeather && icaos.contains(s.icao, Qt::CaseInsensitive);
        });
        if (!files.metarFilePath.isEmpty() && hasOne) return fetchWeatherFromXPlane(*m, icaos, files);
    }
    emit statusMessage(tl("FETCHING METAR/TAF FOR ") + icaos.join(", ") + " ...");
    m_weather->fetch(missionId, icaos);
}

// The closest station of the report with an observation, for an airport that has none: "LFML 21 NM, 290/15KT".
static QString nearestReport(const XPlaneRouteWeatherReport& report, const QString& icao) {
    const auto at = std::find_if(report.stations.cbegin(), report.stations.cend(),
                                 [&](const RouteWeatherStation& s) { return s.icao.compare(icao, Qt::CaseInsensitive) == 0; });
    if (at == report.stations.cend()) return {};
    constexpr double kUsefulNm = 50.0;
    const RouteWeatherStation* best = nullptr;
    double bestNm = kUsefulNm;
    for (const RouteWeatherStation& s : report.stations) {
        if (!s.fromXPlaneRealWeather || s.weather.metarRaw.isEmpty()) continue;
        const double nm = geo::greatCircleNm(at->latitude, at->longitude, s.latitude, s.longitude);
        if (nm <= bestNm) {
            best = &s;
            bestNm = nm;
        }
    }
    return best ? QString("%1 %2 NM, %3").arg(best->icao).arg(std::lround(bestNm)).arg(formatWind(best->weather)) : QString();
}

void DispatchController::fetchWeatherFromXPlane(const Mission& mission, const QStringList& icaos,
                                                const XPlaneRouteWeatherReport& report) {
    m_weather->cancel(mission.id);
    QList<StationWeather> metars;
    for (const RouteWeatherStation& s : report.stations) {
        if (s.fromXPlaneRealWeather && icaos.contains(s.icao, Qt::CaseInsensitive)) metars << s.weather;
    }
    // With a file for this time, an airport that is not in it publishes no reports: waiting would not help
    if (metars.isEmpty() && report.metarFilePath.isEmpty()) {
        const QString error = report.sourceDescription +
            tl(". After a change of time X-Plane needs a minute to download the reports; then fetch again.");
        emit statusMessage(tl("WEATHER FETCH FAILED: ") + error);
        emit weatherFailed(mission.id, error);
        return;
    }

    // X-Plane has no TAFs, and the ones online are for the real time
    constexpr qint64 kTafWindowSec = 3600;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QDateTime weatherTime = report.reportsUtc.isValid() ? report.reportsUtc : xplaneWeatherTimeUtc();
    if (!report.simulatorOwnWeather && std::abs(weatherTime.secsTo(now)) <= kTafWindowSec) {
        emit statusMessage(tl("FETCHING TAF FOR ") + icaos.join(", ") + " ...");
        m_weather->fetchTafs(mission.id, icaos, metars, report.sourceDescription);
        return;
    }
    WeatherBriefing briefing = buildWeatherBriefing(icaos, metars, {}, now);
    briefing.source = report.sourceDescription;
    QStringList notes{tl("No TAF: the simulator does not use the current weather")};
    if (!isXPlaneConnected()) notes.prepend(tl("X-Plane did not answer: from its weather files for the departure time"));
    for (const StationWeather& s : std::as_const(briefing.stations)) {
        if (!s.metarRaw.isEmpty()) continue;
        const QString nearest = nearestReport(report, s.icao);
        notes << tl("no report in X-Plane for ") + s.icao + (nearest.isEmpty() ? QString() : tl(" (nearest: ") + nearest + ")");
    }
    applyWeather(mission.id, briefing, notes.join("; "));
}

void DispatchController::applyWeather(const QString& missionId, const WeatherBriefing& briefing, const QString& note) {
    const auto found = findMission(missionId);
    if (!found) return;
    Mission m = *found;
    m.weather = briefing;
    m.weather.route = summarizeRoute(routeCrossSection(m), routeKeyOf(m));
    const StoreResult res = m_store->saveMission(m);
    checkStore(res);
    syncModels();
    emit missionSaved(m.id);
    emit statusMessage(tl("WEATHER UPDATED FOR %1 AT %2 (%3 STATION%4%5).%6")
                           .arg(m.missionCode, formatUtcTimeOnly(parseUtcDateTime(briefing.fetchedAtUtc)))
                           .arg(briefing.stations.size())
                           .arg(briefing.stations.size() == 1 ? "" : "S")
                           .arg(briefing.source.isEmpty() ? QString() : ", " + briefing.source.toUpper())
                           .arg(note.isEmpty() ? QString() : " " + note.toUpper()));
    emit weatherUpdated(missionId, note);
}

// ---- X-Plane's forecast -----------------------------------------------------------------------

XPlaneRouteWeatherReport DispatchController::resolveXPlaneRouteWeather(const QString& missionId) const {
    const auto m = findMission(missionId);
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    return m_xplaneWxReader.resolveRouteAndVicinityWeather(
        m_store->data().settings.xplaneFolder,
        m ? &(*m) : nullptr,
        m_store->data().airports,
        st.valid ? &st : nullptr,
        isXPlaneConnected(),
        xplaneWeatherTimeUtc());
}

bool DispatchController::isXPlaneConnected() const {
    return m_xplane->linkState() == XPlaneLinkState::Live && m_xplane->aircraftState().valid;
}

QDateTime DispatchController::xplaneWeatherTimeUtc() const {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    return isXPlaneConnected() ? simWeatherTimeUtc(m_xplane->aircraftState(), now) : now;
}

WeatherFieldPtr DispatchController::xplaneWeatherField(WeatherLayer layer, int level, const QDateTime& at) const {
    return m_xplaneForecastReader.loadField(XPlaneWeatherReader::detectXPlaneFolder(m_store->data().settings.xplaneFolder),
                                            at.isValid() ? at : xplaneWeatherTimeUtc(), layer, level);
}

std::optional<double> DispatchController::forecastTurbulenceAtAircraft() const {
    constexpr int kRealWeather = 1;
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    const int level = nearestTurbulenceLevel(st.altitudeMslFt);
    if (!isXPlaneConnected() || st.weatherSource != kRealWeather || level < 0) return {};
    const WeatherFieldPtr field = xplaneWeatherField(WeatherLayer::Turbulence, level);
    const double edr = field ? field->values.sample(st.latitude, st.longitude) : std::numeric_limits<double>::quiet_NaN();
    return std::isfinite(edr) ? std::optional<double>(edr) : std::nullopt;
}

RouteCrossSection DispatchController::routeCrossSection(const Mission& mission) const {
    const QList<RouteNode> nodes = buildRouteNodes(&mission, findAirport(mission.departureAirportId), findAirport(mission.arrivalAirportId));
    const QDateTime at = forecastTimeFor(mission);
    const WeatherForecastPtr forecast = xplaneForecast(nullptr, at);
    if (!forecast || nodes.size() < 2) return {};
    // Some 50 fields are read for it, so the last one is kept.
    const QString key = routeKeyOf(mission) + forecast->validUtc.toString(Qt::ISODate);
    if (key != m_sectionKey) {
        m_section = buildRouteCrossSection(nodes, [this, at](WeatherLayer layer, int level) { return xplaneWeatherField(layer, level, at); });
        if (!m_section.validUtc.isValid()) m_section.validUtc = forecast->validUtc;
        m_sectionKey = m_section.isValid() ? key : QString(); // X-Plane may still be writing the files
    }
    return m_section;
}

RouteProfileView DispatchController::routeProfileView(const Mission& mission, const MissionMetrics& metrics) const {
    RouteProfileView v;
    const Airport* dep = findAirport(mission.departureAirportId);
    const Airport* arr = findAirport(mission.arrivalAirportId);
    if (dep) v.departure = dep->icao;
    if (arr) v.arrival = arr->icao;
    v.cruiseAltitudeFt = metrics.cruiseAltitudeFt;
    v.climbNm = metrics.path.climbNm;
    v.descentNm = metrics.path.descentNm;
    const XPlaneAircraftState& aircraft = m_xplane->aircraftState();
    if (mission.id == m_trackedMissionId && aircraft.valid) {
        const RouteProgress progress = currentRouteProgress();
        if (progress.hasRoute) v.aircraftNm = progress.totalRouteNm - progress.distanceRemainingNm;
        v.aircraftFt = aircraft.altitudeMslFt;
    }
    return v;
}

// Empty when the forecast is for the time of the flight.
static QString otherTimeNote(const Mission& mission, int flightMinutes, const QDateTime& validUtc) {
    constexpr qint64 kReachSec = 3 * 3600; // as long as a forecast file counts elsewhere
    const QDateTime departure = parseUtcDateTime(mission.departureDateTimeUtc);
    const bool other = departure.isValid() && (validUtc < departure.addSecs(-kReachSec) ||
                                               validUtc > departure.addSecs(flightMinutes * 60 + kReachSec));
    return other ? tl("NOT FOR THE TIME OF THIS FLIGHT, DEPARTURE ") + formatUtcDateTime(mission.departureDateTimeUtc) : QString();
}

WeatherChartView DispatchController::weatherChartView(const Mission& mission, const MissionMetrics& metrics, double aspectRatio) const {
    WeatherChartView v;
    const Airport* dep = findAirport(mission.departureAirportId);
    const Airport* arr = findAirport(mission.arrivalAirportId);
    const Airport* alt = mission.alternateAirportId.isEmpty() ? nullptr : findAirport(mission.alternateAirportId);
    v.missionCode = mission.missionCode;
    v.route = buildRouteNodes(&mission, dep, arr);
    if (dep) {
        v.departureIcao = dep->icao;
        v.departureElevFt = dep->elevationFt.value_or(0);
    }
    if (arr) {
        v.arrivalIcao = arr->icao;
        v.arrivalElevFt = arr->elevationFt.value_or(0);
    }
    if (alt) v.alternate = *alt;
    v.area = chartAreaForRoute(v.route, alt, aspectRatio);
    v.cruiseAltitudeFt = metrics.cruiseAltitudeFt;
    if (const WeatherForecastPtr forecast = xplaneForecast(nullptr, forecastTimeFor(mission))) {
        v.validUtc = forecast->validUtc;
        v.note = otherTimeNote(mission, metrics.estimatedMinutes, v.validUtc);
    }
    const XPlaneAircraftState& aircraft = m_xplane->aircraftState();
    if (mission.id == m_trackedMissionId && aircraft.valid) {
        v.aircraftLatLon = QPointF(aircraft.longitude, aircraft.latitude);
        v.aircraftHeadingDeg = aircraft.headingTrueDeg;
    }
    return v;
}

SignificantWeather DispatchController::significantWeather(const Mission& mission, const ChartArea& area, int cruiseFt) const {
    const QList<RouteNode> nodes = buildRouteNodes(&mission, findAirport(mission.departureAirportId), findAirport(mission.arrivalAirportId));
    if (nodes.size() < 2) return {};
    return findSignificantWeather(chartAreaWithMargins(area), cruiseFt, nodes, [this, at = forecastTimeFor(mission)](WeatherLayer layer, int level) {
        return xplaneWeatherField(layer, level, at);
    });
}

QList<QDateTime> DispatchController::xplaneForecastTimes() const {
    return XPlaneForecastReader::times(XPlaneWeatherReader::detectXPlaneFolder(m_store->data().settings.xplaneFolder), xplaneWeatherTimeUtc());
}

QDateTime DispatchController::forecastTimeFor(const Mission& mission) const {
    const QDateTime now = xplaneWeatherTimeUtc();
    const QDateTime departure = parseUtcDateTime(mission.departureDateTimeUtc);
    const Airport* dep = findAirport(mission.departureAirportId);
    const Airport* arr = findAirport(mission.arrivalAirportId);
    if (isXPlaneConnected() || !departure.isValid() || departure < now || !dep || !arr) return now;
    constexpr double kRoughKt = 400.0; // the wind of the flight time comes from this forecast, so the time is not known yet
    const double nm = geo::greatCircleNm(dep->latitude, dep->longitude, arr->latitude, arr->longitude);
    const QDateTime middle = departure.addSecs(std::llround(nm / kRoughKt * 1800.0));
    return xplaneForecast(nullptr, middle) ? middle : now;
}

WeatherForecastPtr DispatchController::xplaneForecast(QString* note, const QDateTime& at) const {
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    constexpr int kRealWeather = 1;
    const bool ownWeather = isXPlaneConnected() && st.weatherSource >= 0 && st.weatherSource != kRealWeather;
    WeatherForecastPtr forecast = m_xplaneForecastReader.load(
        XPlaneWeatherReader::detectXPlaneFolder(m_store->data().settings.xplaneFolder), at.isValid() ? at : xplaneWeatherTimeUtc());
    if (note) *note = !forecast ? tl("NO X-PLANE FILE FOR THIS TIME") : ownWeather ? tl("NOT USED BY THE SIM: REAL WEATHER IS OFF") : "";
    return forecast;
}

WeatherForecastPtr DispatchController::xplaneForecastFor(const Mission& mission, int flightMinutes, QString* note) const {
    const WeatherForecastPtr forecast = xplaneForecast(note, forecastTimeFor(mission));
    if (forecast && note) {
        QStringList notes{*note, otherTimeNote(mission, flightMinutes, forecast->validUtc)};
        notes.removeAll(QString());
        *note = notes.join(" | ");
    }
    return forecast;
}

} // namespace apron
