// Part of DispatchController: the cockpit plugin and the Weather Watch.
#include "DispatchController.h"
#include "WeatherWatchRunner.h"
#include "domain/AviationCalc.h"
#include "domain/Checklist.h"
#include "domain/NavLog.h"
#include "domain/RouteWeather.h"
#include "domain/RunwayPlanning.h"
#include "services/FmsPlanWriter.h"

#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace apron {

// ---- Live Weather Watch & Cockpit Plugin Link -------------------------------------------------

void DispatchController::connectPluginLink() {
    connect(m_pluginLink, &PluginLinkServer::alertAcknowledged, this, [this](const QString& id, int rev) {
        acknowledgeWeatherWatchAlert(id, rev);
    });
    connect(m_pluginLink, &PluginLinkServer::missionSelectionRequested, this, [this](const QString& id) {
        if (const auto m = findMission(id)) {
            setTrackedMissionId(m->id);
            emit statusMessage("TRACKED MISSION SELECTED FROM X-PLANE: " + m->missionCode);
            if (m_watchRunner->isRunning()) triggerWeatherWatchNow();
        }
    });
    connect(m_pluginLink, &PluginLinkServer::missionStartRequested, this,
            [this](const QString& id, bool aircraftConfigured, const QString& airportIcao, const QString& simUtc) {
                const auto m = findMission(id);
                if (!m || !isActiveStatus(m->status)) {
                    m_pluginLink->sendMissionStarted(id, false, "Mission is not active in Apron Dispatch.");
                    return;
                }
                if (m_trackedMissionId != m->id) {
                    setTrackedMissionId(m->id);
                }
                m_recorder.reset(m->id);
                saveLiveFlight();
                m_startedMissionId = m->id;
                if (!m_xplane->isActive()) connectXPlane();
                syncPluginMissionList();
                const QString msg = QString("Mission %1 started -- ready in Apron Dispatch").arg(m->missionCode);
                m_pluginLink->sendMissionStarted(m->id, true, msg);
                emit statusMessage(QString("MISSION %1 STARTED FROM X-PLANE (%2, %3%4) -- READY TO TRACK.")
                                       .arg(m->missionCode,
                                            airportIcao.isEmpty() ? QStringLiteral("DEP") : airportIcao,
                                            simUtc.isEmpty() ? QStringLiteral("SIM UTC") : simUtc,
                                            aircraftConfigured ? QStringLiteral(", ACFT CONFIGURED") : QString()));
                if (m_watchRunner->isRunning()) triggerWeatherWatchNow();
                emit xplaneTrackingUpdated();
                emit weatherWatchUpdated();
            });
    auto clearMissionSession = [this](const QString& id, const QString& label) {
        if (m_startedMissionId == id) m_startedMissionId.clear();
        if (id == m_trackedMissionId) { // the recording of another mission goes on
            m_recorder.reset(m_trackedMissionId);
            clearWatchForMissionEnd();
            saveLiveFlight();
        }
        syncPluginLinkState();
        syncPluginMissionList();
        if (const auto m = findMission(id)) {
            emit statusMessage(QString("MISSION %1 %2 FROM X-PLANE.").arg(m->missionCode, label));
        }
        emit xplaneTrackingUpdated();
        emit weatherWatchUpdated();
    };
    connect(m_pluginLink, &PluginLinkServer::missionEndRequested, this, [clearMissionSession](const QString& id) {
        clearMissionSession(id, QStringLiteral("ENDED"));
    });
    connect(m_pluginLink, &PluginLinkServer::missionAbortRequested, this, [this, clearMissionSession](const QString& id) {
        const auto m = findMission(id);
        const bool hasUnloggedLanding = (m_trackedMissionId == id) &&
                                        !m_recorder.milestones().landingUtc.isEmpty() &&
                                        m && m->status != MissionStatus::Completed;
        if (hasUnloggedLanding) {
            emit statusMessage(QString("MISSION %1 HAS A LANDING -- RECORD POST-FLIGHT IN APRON DISPATCH BEFORE ENDING.")
                                   .arg(m->missionCode));
            return;
        }
        clearMissionSession(id, QStringLiteral("ABORTED"));
    });
    connect(m_pluginLink, &PluginLinkServer::missionCompleteRequested, this, [this, clearMissionSession](const QString& id) {
        const auto m = findMission(id);
        if (m && m->status == MissionStatus::Completed) {
            clearMissionSession(id, QStringLiteral("COMPLETED"));
            return;
        }
        if (m_trackedMissionId == id && m && !m_recorder.milestones().landingUtc.isEmpty() && m_xplane->aircraftState().valid) {
            m_recorder.allowCompletionAgain();
            const XPlaneAircraftState state = m_xplane->aircraftState();
            completeMissionAtTheStand(state, state.receivedAtUtc.isValid() ? state.receivedAtUtc : QDateTime::currentDateTimeUtc(), true);
            if (const auto after = findMission(id); after && after->status == MissionStatus::Completed) {
                clearMissionSession(id, QStringLiteral("COMPLETED"));
                return;
            }
            emit statusMessage(QString("MISSION %1 CANNOT AUTO-COMPLETE HERE -- RECORD POST-FLIGHT IN APRON DISPATCH "
                                       "(AN AIRPORT THAT IS NOT IN THE DIRECTORY HAS TO BE ADDED FIRST).")
                                   .arg(m->missionCode));
            return;
        }
        clearMissionSession(id, QStringLiteral("ENDED"));
    });
    connect(m_pluginLink, &PluginLinkServer::flightPlanRequested, this, [this](const QString& id) {
        const auto m = findMission(id);
        if (!m) {
            m_pluginLink->sendFlightPlan(id, false, {}, {}, "The mission is not in Apron Dispatch.");
            return;
        }
        const MissionInputs in = inputsFor(*m);
        QString error;
        const auto plan = buildFmsPlan(*m, data().settings.xplaneFolder, &error);
        if (!plan || !routeFitsAirports(m->proposedRoute, in.dep, in.arr)) {
            m_pluginLink->sendFlightPlan(id, false, {}, {}, plan ? "The route is for other airports. Find a new one in the mission form." : error);
            return;
        }
        // Also as a file: for an X-Plane before 12.1, and for an aircraft with an FMC of its own
        writeFmsPlan(*m, data().settings.xplaneFolder, nullptr);
        const QString note = plan->leftOutProcedures.isEmpty()
            ? QString() : QString("Not in X-Plane's data, choose it yourself: %1.").arg(plan->leftOutProcedures.join(", "));
        m_pluginLink->sendFlightPlan(id, true, plan->name, plan->text, note);
        emit statusMessage(QString("FLIGHT PLAN OF %1 SENT TO THE COCKPIT.").arg(m->missionCode));
    });
    m_pluginLink->setAlertClock([this]() { return xplaneWeatherTimeUtc(); });
    connect(m_pluginLink, &PluginLinkServer::pluginConnected, this, [this](const QString& ver) {
        emit statusMessage(QString("X-PLANE PLUGIN CONNECTED (%1).").arg(ver.isEmpty() ? QStringLiteral("v?") : ver));
        emit weatherWatchUpdated();
    });
    connect(m_pluginLink, &PluginLinkServer::pluginDisconnected, this, [this]() {
        emit statusMessage("X-PLANE PLUGIN DISCONNECTED.");
        emit weatherWatchUpdated();
    });
    connect(m_pluginLink, &PluginLinkServer::protocolMismatch, this, [this](int proto) {
        emit statusMessage(QString("X-PLANE PLUGIN PROTOCOL MISMATCH (v%1): PLEASE UPDATE THE X-PLANE PLUGIN.").arg(proto));
    });
}

bool DispatchController::startPluginLink(quint16 port, QString* errorOut) {
    QString err;
    const bool ok = m_pluginLink->start(port, &err);
    if (!ok) {
        if (errorOut) *errorOut = err;
        emit statusMessage("X-PLANE PLUGIN LINK FAILED: " + err);
    } else {
        syncPluginLinkState();
        syncPluginMissionList();
    }
    return ok;
}

void DispatchController::startWeatherWatch() {
    m_watchRunner->setXPlaneFolder(m_store->data().settings.xplaneFolder);
    m_watchRunner->start();
    triggerWeatherWatchNow();
}

void DispatchController::stopWeatherWatch() {
    m_watchRunner->stop();
}

void DispatchController::setWeatherWatchSettings(const WeatherWatchSettings& settings) {
    m_watchSettings = settings;
    if (m_watchRunner->isRunning()) triggerWeatherWatchNow();
}

void DispatchController::triggerWeatherWatchNow() {
    m_watchRunner->submitJob(buildWeatherWatchJob());
}

WeatherWatchJob DispatchController::buildWeatherWatchJob() const {
    WeatherWatchJob job;
    job.generation = m_watchGeneration;
    job.configuredXPlaneFolder = m_store->data().settings.xplaneFolder;
    job.airports = m_store->data().airports;
    job.state = m_watchState;
    job.settings = m_watchSettings;

    WeatherWatchInput& in = job.input;
    in.nowUtc = xplaneWeatherTimeUtc();
    in.connected = isXPlaneConnected();
    in.aircraft = m_xplane->aircraftState();
    in.radarCells = m_xplane->radarCells();

    const auto mission = findMission(m_trackedMissionId);
    if (mission && isActiveStatus(mission->status)) {
        job.mission = *mission;
        job.missionCode = mission->missionCode;
        in.missionActive = true;
        in.missionId = mission->id;
        in.missionRouteKey = routeKeyOf(*mission);

        const Airport* dep = findAirport(mission->departureAirportId);
        const Airport* arr = findAirport(mission->arrivalAirportId);
        const Airport* alt = findAirport(mission->alternateAirportId);
        const Aircraft* ac = findAircraft(mission->aircraftId);
        in.route = buildRouteNodes(&(*mission), dep, arr);
        if (arr) in.arrivalIcao = arr->icao;
        if (alt) in.alternateIcao = alt->icao;

        if (const MissionMetrics* met = metricsFor(mission->id)) {
            in.flightPath = met->path;
            in.arrivalRunway = met->arrRunway.end;
            in.reserveFuelLbs = met->fuel.reserveFuelLbs;
            in.contingencyFuelLbs = met->fuel.contingencyFuelLbs;
            if (const auto fuel = fuelOutlook(*met, currentRouteProgress(), in.aircraft)) {
                in.toGoBurnLbs = static_cast<int>(std::lround(in.aircraft.fuelTotalLbs)) - fuel->atLandingLbs;
                in.toGoMin = fuel->toGoMin;
            }
        }
        if (ac) {
            const Aircraft eff = effectiveAircraft(*ac, performanceTablesFor(ac));
            in.plannedCruiseKts = eff.cruiseSpeedKts > 0 ? eff.cruiseSpeedKts : 350;
            in.cruiseFuelFlowLph = typicalCruiseFuelFlowLph(eff, performanceTablesFor(ac));
            in.maxCrosswindKts = eff.limits.maxCrosswindKts > 0 ? eff.limits.maxCrosswindKts : kDefaultMaxCrosswindKts;
        } else {
            in.maxCrosswindKts = kDefaultMaxCrosswindKts;
        }

        if (isSignedStatus(mission->status) || !mission->weather.fetchedAtUtc.isEmpty()) {
            in.releasedBriefing = mission->weather;
        }
    }
    return job;
}

void DispatchController::onWeatherWatchFinished(const WeatherWatchJobResult& result) {
    // Discard stale results from before a mission switch, reset, or mission end.
    if (result.generation != m_watchGeneration) return;
    if (!result.missionId.isEmpty() && result.missionId != m_trackedMissionId) return;

    WeatherWatchOutput out = result.output;
    // Preserve any acknowledgements that arrived on the main thread while the worker was running.
    for (const WatchAlert& prev : std::as_const(m_watchState.alerts)) {
        if (!prev.acknowledged) continue;
        for (WatchAlert& cur : out.state.alerts) {
            if (cur.id == prev.id && cur.revision == prev.revision) {
                cur.acknowledged = true;
                if (cur.lifecycle == WatchAlertLifecycle::Active) {
                    cur.lifecycle = WatchAlertLifecycle::Acknowledged;
                }
            }
        }
        out.toSend.removeIf([&](const WatchAlert& a) { return a.id == prev.id && a.revision == prev.revision; });
    }

    const bool alertsChanged = !out.toSend.isEmpty() || !out.toClear.isEmpty() ||
                               m_watchState.status != out.state.status;
    m_watchState = std::move(out.state);
    syncPluginLinkState();

    for (const WatchAlert& alert : std::as_const(out.toSend)) {
        m_pluginLink->sendAlert(alert);
    }
    for (const auto& cleared : std::as_const(out.toClear)) {
        m_pluginLink->sendClear(cleared.first, cleared.second);
    }

    if (!out.toSend.isEmpty() && !m_pluginLink->isPluginConnected()) {
        const WatchAlert& top = out.toSend.first();
        emit statusMessage(QString("WEATHER WATCH (%1): %2 -- INSTALL X-PLANE PLUGIN IN FILE > SETTINGS FOR COCKPIT ALERTS.")
                               .arg(toString(top.level).toUpper(), top.title));
    }

    if (alertsChanged) saveLiveFlight();
    emit weatherWatchUpdated();
}

bool DispatchController::acknowledgeWeatherWatchAlert(const QString& id, int revision) {
    if (!acknowledgeWatchAlert(m_watchState, id, revision)) return false;
    syncPluginLinkState();
    saveLiveFlight();
    emit weatherWatchUpdated();
    return true;
}

void DispatchController::syncPluginLinkState() {
    QList<WatchAlert> open;
    for (const WatchAlert& a : std::as_const(m_watchState.alerts)) {
        if (a.isOpen()) open.append(a);
    }
    const auto mission = findMission(m_trackedMissionId);
    const QString code = mission ? mission->missionCode : QString{};
    m_pluginLink->setCurrentState(m_watchState.status, m_watchState.lastCheckedUtc, code, open);
}

void DispatchController::syncPluginMissionList() {
    if (!m_pluginLink) return;
    QList<PluginMissionItem> items;
    // What can still be flown, the nearest departure first. The plugin takes one line of 16 KB: a list of every
    // mission ever flown was too long for it, and then it showed none.
    constexpr qsizetype kMostMissions = 60;
    QList<Mission> missions;
    for (const Mission& m : m_store->data().missions) {
        if (isActiveStatus(m.status) || m.id == m_trackedMissionId) missions << m;
    }
    const auto away = [now = xplaneWeatherTimeUtc(), this](const Mission& m) {
        const QDateTime etd = parseUtcDateTime(m.departureDateTimeUtc);
        return m.id == m_trackedMissionId ? qint64(-1) : etd.isValid() ? qAbs(now.secsTo(etd)) : std::numeric_limits<qint64>::max();
    };
    std::stable_sort(missions.begin(), missions.end(), [&away](const Mission& a, const Mission& b) { return away(a) < away(b); });
    if (missions.size() > kMostMissions) missions.resize(kMostMissions);
    items.reserve(missions.size());
    for (const Mission& m : missions) {
        const Airport* dep = findAirport(m.departureAirportId);
        const Airport* arr = findAirport(m.arrivalAirportId);
        PluginMissionItem item;
        item.id = m.id;
        const QDateTime etd = parseUtcDateTime(m.departureDateTimeUtc);
        item.label = QString("%1 (%2 -> %3) %4 [%5]")
                         .arg(m.missionCode,
                              dep ? dep->icao : "----",
                              arr ? arr->icao : "----",
                              etd.isValid() ? etd.toString("dd MMM HH:mm'Z'") : QStringLiteral("no ETD"),
                              toString(m.status).toUpper());
        items.append(std::move(item));
    }
    m_pluginLink->setMissionList(items, m_trackedMissionId);

    // Also push the tracked mission's briefing departure, weight, fuel, and CG configuration.
    PluginAircraftConfig cfg;
    QList<Checklist> normal, emergencies;
    if (const auto m = findMission(m_trackedMissionId)) {
        cfg.available = true;
        cfg.missionId = m->id;
        cfg.missionCode = m->missionCode;
        cfg.missionStarted = (m_startedMissionId == m->id);
        cfg.missionCompleted = (m->status == MissionStatus::Completed);
        if (const Airport* dep = findAirport(m->departureAirportId)) {
            cfg.departureIcao = dep->icao;
            cfg.departureLat = dep->latitude;
            cfg.departureLon = dep->longitude;
            cfg.hasDeparturePos = (std::abs(dep->latitude) > 1e-5 || std::abs(dep->longitude) > 1e-5);
            cfg.departureParking = m->departureParking.trimmed();
            if (const ParkingSpot* spot = dep->findParkingSpot(cfg.departureParking)) {
                cfg.hasDepartureParkingPos = (std::abs(spot->latitude) > 1e-5 || std::abs(spot->longitude) > 1e-5);
                cfg.departureParkingLat = spot->latitude;
                cfg.departureParkingLon = spot->longitude;
                cfg.departureParkingHdg = spot->headingTrueDeg;
            }
        }
        if (const Airport* arr = findAirport(m->arrivalAirportId)) {
            cfg.arrivalIcao = arr->icao;
            cfg.arrivalLat = arr->latitude;
            cfg.arrivalLon = arr->longitude;
            cfg.hasArrivalPos = (std::abs(arr->latitude) > 1e-5 || std::abs(arr->longitude) > 1e-5);
            cfg.arrivalParking = m->arrivalParking.trimmed();
            if (const ParkingSpot* spot = arr->findParkingSpot(cfg.arrivalParking)) {
                cfg.hasArrivalParkingPos = (std::abs(spot->latitude) > 1e-5 || std::abs(spot->longitude) > 1e-5);
                cfg.arrivalParkingLat = spot->latitude;
                cfg.arrivalParkingLon = spot->longitude;
                cfg.arrivalParkingHdg = spot->headingTrueDeg;
            }
        }
        if (const Airport* alternate = findAirport(m->alternateAirportId)) cfg.alternateIcao = alternate->icao;
        const QDateTime depUtc = parseUtcDateTime(m->departureDateTimeUtc);
        if (depUtc.isValid()) {
            cfg.departureUtc = depUtc.toUTC().toString(Qt::ISODate);
        }
        const Aircraft* ac = findAircraft(m->aircraftId);
        if (ac) {
            cfg.aircraftLabel = ac->icaoType.isEmpty()
                ? ac->tailNumber
                : QString("%1 (%2)").arg(ac->tailNumber, ac->icaoType);
        }
        const MissionMetrics* met = metricsFor(m->id);
        MissionMetrics computed;
        if (!met) {
            computed = computeMetrics(*m);
            met = &computed;
        }
        cfg.loadsInPounds = loadUnit() == LoadUnit::Pounds;
        cfg.weightsInKilograms = weightUnit() == WeightUnit::Kilograms;
        cfg.paxCount = met->paxCount;
        cfg.baggageKg = static_cast<int>(std::lround(met->baggageWeightKg));
        cfg.cargoKg = static_cast<int>(std::lround(met->cargoWeightKg));
        cfg.plannedCruiseAltFt = met->cruiseAltitudeFt;

        const MissionInputs inputs = inputsFor(*m);
        const auto filled = [&](const QString& text) {
            QList<Checklist> lists = parseChecklists(text);
            for (Checklist& list : lists) {
                for (ChecklistItem& item : list.items) {
                    item.text = withMissionFigures(item.text, *m, inputs, *met);
                    item.answer = withMissionFigures(item.answer, *m, inputs, *met);
                }
            }
            return lists;
        };
        normal = filled(checklistsFor(inputs.ac).first);
        emergencies = filled(emergencyChecklistsFor(inputs.ac).first);
        if (met->wb.available) cfg.bowKg = met->wb.spec.bowLbs / kLbsPerKg;
        cfg.payloadKg = met->wb.available && met->wb.payloadLbs > 0
            ? met->wb.payloadLbs / kLbsPerKg
            : met->totalLoadKg;

        if (met->fuel.available && met->fuel.totalRequiredLbs > 0) {
            cfg.fuelLbs = met->fuel.totalRequiredLbs;
            cfg.fuelKg = met->fuel.totalRequiredLbs / kLbsPerKg;
        }

        if (met->wb.cgComputed) {
            const WbCondition& cond = met->wb.ramp.cgArmIn.has_value() ? met->wb.ramp : met->wb.takeoff;
            if (cond.cgArmIn.has_value()) {
                cfg.hasCg = true;
                cfg.cgArmIn = *cond.cgArmIn;
                if (met->wb.spec.bowArmIn > 0.0) {
                    cfg.cgShiftM = (*cond.cgArmIn - met->wb.spec.bowArmIn) * 0.0254;
                }
                if (cond.fwdLimitIn.has_value() && cond.aftLimitIn.has_value() &&
                    *cond.aftLimitIn > *cond.fwdLimitIn + 0.01) {
                    const double frac = (*cond.cgArmIn - *cond.fwdLimitIn) / (*cond.aftLimitIn - *cond.fwdLimitIn);
                    cfg.cgEnvelopePct = std::clamp(frac * 100.0, 0.0, 100.0);
                }
            }
        }

        if (!met->wb.loads.isEmpty()) {
            QList<StationLoad> sorted = met->wb.loads;
            std::stable_sort(sorted.begin(), sorted.end(),
                             [](const StationLoad& a, const StationLoad& b) { return a.armIn < b.armIn; });
            for (const StationLoad& sl : sorted) {
                cfg.stationsKg.append(sl.lbs / kLbsPerKg);
            }
        }
    }
    m_pluginLink->setAircraftConfig(cfg);
    m_pluginLink->setChecklists(normal, emergencies);
}

void DispatchController::clearWatchForMissionEnd() {
    ++m_watchGeneration;
    for (const WatchAlert& a : std::as_const(m_watchState.alerts)) {
        if (a.isOpen()) {
            m_pluginLink->sendClear(a.id, QStringLiteral("mission_ended"));
        }
    }
    m_watchState = WeatherWatchState{};
    m_startedMissionId.clear();
    m_watchTriggeredForSession = false;
}

} // namespace apron
