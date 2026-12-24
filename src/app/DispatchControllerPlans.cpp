// Part of DispatchController: missions from Little Navmap and SimBrief plans.
#include "DispatchController.h"
#include "domain/LittleNavmapLink.h"
#include "domain/RunwayPlanning.h"
#include "services/LnmPlanParser.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QFileInfo>
#include <algorithm>
#include <utility>

namespace apron {

// ---- Own routes ---------------------------------------------------------------------------------

std::optional<ProposedRoute> DispatchController::routeFor(const Mission& mission, const Airport& departure, const Airport& arrival,
                                                          const MissionMetrics& metrics, const QString& typed, QString* errorOut) const {
    const auto fail = [errorOut](const QString& why) -> std::optional<ProposedRoute> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    const QString xplane = XPlaneWeatherReader::detectXPlaneFolder(data().settings.xplaneFolder);
    if (xplane.isEmpty()) return fail(tl("X-Plane was not found, and the route comes from its navigation data. Choose its folder in File > Settings."));
    if (m_navDataFrom != xplane || m_navData.isEmpty()) {
        m_navData = loadNavData(xplane);
        m_navDataFrom = xplane;
    }
    if (m_navData.isEmpty()) return fail(tl("X-Plane's navigation data was not found in ") + xplane + "/Resources/default data.");

    RouteRequest r;
    r.departure = departure;
    r.arrival = arrival;
    r.departureRunway = metrics.depRunway.end ? normalizeRunwayIdent(metrics.depRunway.end->ident) : QString();
    r.arrivalRunway = metrics.arrRunway.end ? normalizeRunwayIdent(metrics.arrRunway.end->ident) : QString();
    r.cruiseFt = metrics.cruiseAltitudeFt;
    const QByteArray from = readCifp(xplane, departure.icao), to = readCifp(xplane, arrival.icao);
    // What the user types may be for another runway
    r.departures = departuresOf(from, typed.isEmpty() ? r.departureRunway : QString());
    r.arrivals = arrivalsOf(to, typed.isEmpty() ? r.arrivalRunway : QString());
    std::optional<ProposedRoute> route;
    if (typed.isEmpty()) {
        route = findRoute(m_navData, r);
        if (!route) return fail(tl("There is no way between these airports in X-Plane's navigation data."));
    } else {
        const TypedRoute read = readRoute(m_navData, r, typed);
        if (!read.route.hasRoute) return fail(read.error);
        route = read.route;
    }
    route->flightRules = mission.proposedRoute.flightRules;
    return route;
}

// ---- Little Navmap ----------------------------------------------------------------------------

Airport DispatchController::airportFromLnmWaypoint(const RouteWaypoint& wp, const QString& importedFrom) {
    Airport created;
    created.icao = wp.ident.trimmed().toUpper();
    created.name = wp.name.isEmpty() ? (created.icao + tl(" Airport")) : wp.name;
    created.city = created.icao;
    created.country = tl("Imported (%1)").arg(importedFrom == "Little Navmap" ? "LNM" : importedFrom);
    created.latitude = wp.latitude;
    created.longitude = wp.longitude;
    // For airport waypoints LNM stores the field elevation; 0 ft is a valid elevation.
    created.elevationFt = wp.altitudeFt;
    created.notes = tl("Auto-created from a %1 flight plan.").arg(importedFrom);
    return created;
}

QString DispatchController::ensureAirportFromWaypoint(const std::optional<RouteWaypoint>& wp) {
    if (!wp.has_value() || wp->ident.isEmpty()) return {};
    if (const Airport* existing = findAirportByIcao(wp->ident)) return existing->id;

    Airport created = airportFromLnmWaypoint(*wp);
    fillRunwaysFromCache({&created});
    checkStore(m_store->saveAirport(created));
    downloadMissingRunways();
    fillMissingStands();
    return created.id;
}

std::optional<PlanDraft> DispatchController::buildDraftMissionFromLnmPlan(
    const QString& filePath,
    QString* errorOut
) {
    const auto parsed = loadLnmPlanFile(filePath, errorOut);
    if (!parsed) return std::nullopt;
    return draftFromPlan(*parsed, "Little Navmap");
}

void DispatchController::fetchSimBriefPlan(const QString& pilot) {
    emit statusMessage(tl("FETCHING THE SIMBRIEF FLIGHT PLAN..."));
    m_simBrief->fetch(pilot, [this](const std::optional<SimBriefPlan>& plan, const QString& error) {
        if (plan) {
            emit statusMessage(tl("SIMBRIEF FLIGHT PLAN RECEIVED."));
            emit simBriefReady(*plan);
        } else {
            emit statusMessage(tl("SIMBRIEF IMPORT FAILED."));
            emit simBriefFailed(error);
        }
    });
}

QString DispatchController::littleNavmapPath() const {
    const QString saved = data().settings.littleNavmapPath;
    if (!saved.isEmpty() && QFileInfo(saved).isExecutable()) return saved;
    return defaultLittleNavmapPath();
}

QString DispatchController::defaultSimBriefPilot() const {
    QString pilot;
    for (const CrewMember& c : data().crew) {
        if (!c.simbriefId.isEmpty() && (pilot.isEmpty() || c.name == data().defaultCaptain)) pilot = c.simbriefId;
    }
    return pilot;
}

void DispatchController::fetchLatestSimBriefPlan(const QString& pilot,
                                                 std::function<void(const std::optional<SimBriefPlan>&, const QString&)> done) {
    emit statusMessage(tl("FETCHING THE SIMBRIEF FLIGHT PLAN..."));
    m_simBrief->fetch(pilot, std::move(done));
}

PlanDraft DispatchController::buildDraftMissionFromSimBrief(const SimBriefPlan& plan) {
    PlanDraft draft = draftFromPlan(plan.plan, "SimBrief");
    Mission& m = draft.mission;
    if (!plan.departureTimeUtc.isEmpty()) m.departureDateTimeUtc = plan.departureTimeUtc;
    m.operationalNotes = plan.summary(); // to compare with the plan of this program
    addNotices(plan.notices);
    for (Airport& a : draft.pendingAirports) {
        QList<AirportNotice> own;
        for (const NoticeOf& n : plan.notices) if (n.icao == a.icao) own << n.notice;
        a.notices = mergeNotices({}, own, QDateTime::currentDateTimeUtc());
    }

    const auto& fleet = data().aircraft;
    const auto use = [&](auto matches) {
        const auto it = std::find_if(fleet.begin(), fleet.end(), matches);
        if (it != fleet.end()) m.aircraftId = it->id;
        return it != fleet.end();
    };
    const auto plain = [](QString reg) { return reg.remove('-').toUpper(); };
    if (plan.aircraftReg.isEmpty() || !use([&](const Aircraft& a) { return plain(a.tailNumber) == plain(plan.aircraftReg); })) {
        if (!plan.aircraftIcaoType.isEmpty()) use([&](const Aircraft& a) { return a.icaoType.compare(plan.aircraftIcaoType, Qt::CaseInsensitive) == 0; });
    }
    return draft;
}

PlanDraft DispatchController::draftFromPlan(const LnmPlanParseResult& plan, const QString& importedFrom) {
    const LnmPlanParseResult* parsed = &plan;
    PlanDraft draft;
    auto resolve = [&](const std::optional<RouteWaypoint>& wp) -> QString {
        if (!wp.has_value() || wp->ident.isEmpty()) return {};
        if (const Airport* existing = findAirportByIcao(wp->ident)) return existing->id;
        for (const auto& p : draft.pendingAirports) {
            if (p.icao.compare(wp->ident, Qt::CaseInsensitive) == 0) return p.id;
        }
        Airport pending = airportFromLnmWaypoint(*wp, importedFrom);
        pending.id = QString(kPendingAirportPrefix) + pending.icao;
        draft.pendingAirports.append(pending);
        return pending.id;
    };

    const AppData& snapshot = m_store->data();
    Mission& m = draft.mission;
    m.missionCode = nextMissionCode();
    m.title = tl("%1 to %2 (%3)")
                  .arg(parsed->route.departureIdent, parsed->route.destinationIdent, parsed->route.flightRules);
    m.status = MissionStatus::Draft;
    m.flightType = "Charter";
    m.departureAirportId = resolve(parsed->departureAirport);
    m.arrivalAirportId = resolve(parsed->destinationAirport);
    m.alternateAirportId = resolve(parsed->alternateAirport);
    m.departureDateTimeUtc = QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm"); // as any new mission
    m.captainName = snapshot.defaultCaptain;
    m.proposedRoute = parsed->route;

    for (const auto& ac : snapshot.aircraft) {
        if (performanceTablesFor(&ac)) { // the one that gets the best plan
            m.aircraftId = ac.id;
            break;
        }
    }
    if (m.aircraftId.isEmpty() && !snapshot.aircraft.isEmpty()) {
        m.aircraftId = snapshot.aircraft.first().id;
    }
    return draft;
}

std::optional<Mission> DispatchController::attachLnmPlanToMission(
    const QString& missionId,
    const QString& filePath,
    QString* errorOut
) {
    const auto parsed = loadLnmPlanFile(filePath, errorOut);
    if (!parsed) return std::nullopt;

    auto found = findMission(missionId);
    if (!found) {
        if (errorOut) *errorOut = tl("Mission not found.");
        return std::nullopt;
    }

    Mission target = *found;
    target.proposedRoute = parsed->route;
    const QString depId = ensureAirportFromWaypoint(parsed->departureAirport);
    const QString arrId = ensureAirportFromWaypoint(parsed->destinationAirport);
    const QString altId = ensureAirportFromWaypoint(parsed->alternateAirport);
    if (!depId.isEmpty()) target.departureAirportId = depId;
    if (!arrId.isEmpty()) target.arrivalAirportId = arrId;
    if (!altId.isEmpty()) target.alternateAirportId = altId;

    const auto saved = saveMission(std::move(target), errorOut);
    if (saved) {
        emit statusMessage(tl("ATTACHED LNM ROUTE (%1 NM) TO MISSION %2.")
                               .arg(parsed->route.routeDistanceNm)
                               .arg(saved->missionCode));
    }
    return saved;
}

} // namespace apron
