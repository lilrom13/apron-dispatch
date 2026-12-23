// Part of DispatchController: following a flight in X-Plane: the link, its recording, and the end of the mission.
#include "DispatchController.h"
#include "WeatherWatchRunner.h"
#include "domain/DepartureCheck.h"
#include "domain/Economy.h"
#include "domain/AviationCalc.h"
#include "services/TrackFile.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace apron {

QString DispatchController::chooseDefaultTrackedMissionId() const {
    const auto& missions = m_store->data().missions;
    const QDateTime oldest = QDateTime::currentDateTimeUtc().addSecs(-12 * 3600);
    for (MissionStatus preferred : {MissionStatus::InFlight, MissionStatus::Released,
                                    MissionStatus::Briefed, MissionStatus::Scheduled, MissionStatus::Draft}) {
        const Mission* first = nullptr;
        QDateTime firstEtd;
        for (const auto& m : missions) {
            if (m.status != preferred) continue;
            if (!first) first = &m;
            // The next one to leave, not one that was forgotten
            const QDateTime etd = parseUtcDateTime(m.departureDateTimeUtc);
            if (!etd.isValid() || etd < oldest || (firstEtd.isValid() && etd >= firstEtd)) continue;
            first = &m;
            firstEtd = etd;
        }
        if (first) return first->id;
    }
    return missions.isEmpty() ? QString{} : missions.first().id;
}

void DispatchController::connectXPlane() {
    if (m_trackedMissionId.isEmpty() || !findMission(m_trackedMissionId).has_value()) {
        m_trackedMissionId = chooseDefaultTrackedMissionId();
        m_recorder.setMissionId(m_trackedMissionId);
    }
    const DispatchSettings& st = m_store->data().settings;
    const QString host = st.xplaneHost.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : st.xplaneHost.trimmed();
    const quint16 port = (st.xplaneUdpPort > 0 && st.xplaneUdpPort <= 65535)
        ? static_cast<quint16>(st.xplaneUdpPort)
        : static_cast<quint16>(49000);
    m_xplane->connectToSim(host, port);
}

void DispatchController::disconnectXPlane() {
    m_xplane->disconnectFromSim();
}

void DispatchController::setTrackedMissionId(const QString& missionId) {
    if (m_trackedMissionId == missionId) return;
    clearWatchForMissionEnd();
    m_trackedMissionId = missionId;
    m_recorder.reset(m_trackedMissionId);
    m_watchState.missionId = missionId;
    saveLiveFlight();
    syncPluginLinkState();
    syncPluginMissionList();
    emit xplaneTrackingUpdated();
    emit weatherWatchUpdated();
}

void DispatchController::clearFlightTrackAndMilestones() {
    clearWatchForMissionEnd();
    m_recorder.reset(m_trackedMissionId);
    m_watchState.missionId = m_trackedMissionId;
    saveLiveFlight();
    syncPluginLinkState();
    m_xplane->clearRadarCells();
    emit xplaneTrackingUpdated();
    emit weatherWatchUpdated();
}

namespace {
DebriefSection moneySection(const std::optional<FlightMoney>& planned, const FlightMoney& flown, const QString& currency) {
    DebriefSection s{"MONEY", {}, "With the prices of today."};
    const auto row = [&](const QString& name, int FlightMoney::*part) {
        const int now = flown.*part;
        const int more = planned ? now - (*planned).*part : 0;
        s.rows << DebriefRow{name, planned ? moneyText((*planned).*part, currency) : QString(), moneyText(now, currency),
                             more == 0 ? QString() : (more > 0 ? "+" : "") + moneyText(more, currency)};
    };
    row("Income", &FlightMoney::income);
    row("Fuel", &FlightMoney::fuel);
    row("Aircraft", &FlightMoney::aircraft);
    row("Crew", &FlightMoney::crew);
    row("Fees", &FlightMoney::fees);
    const int more = planned ? flown.result() - planned->result() : 0;
    s.rows << DebriefRow{"Result", planned ? moneyText(planned->result(), currency) : QString(), moneyText(flown.result(), currency),
                         more == 0 ? QString() : (more > 0 ? "+" : "") + moneyText(more, currency),
                         flown.result() < 0 ? DebriefTone::Bad : DebriefTone::Good};
    return s;
}
} // namespace

QString DispatchController::trackFilePath(const QString& missionId) const {
    static const QRegularExpression kPlainName("^[A-Za-z0-9_-]{1,80}$"); // ids can come from an imported file
    if (!kPlainName.match(missionId).hasMatch()) return {};
    return QFileInfo(m_store->storageLocation()).absolutePath() + "/tracks/" + missionId + ".json";
}

bool DispatchController::hasSavedTrack(const QString& missionId) const {
    const QString path = trackFilePath(missionId);
    return !path.isEmpty() && QFile::exists(path);
}

QList<TrackPoint> DispatchController::savedTrack(const QString& missionId) const { return loadTrackFile(trackFilePath(missionId)); }

Debrief DispatchController::debriefOf(const QString& missionId) const {
    const auto mission = findMission(missionId);
    if (!mission) return {};
    const QString path = trackFilePath(missionId);
    const Airport* planned = isDiverted(*mission) ? findAirport(mission->arrivalAirportId) : nullptr;
    const MissionMetrics plan = computeMetrics(*mission);
    const MissionInputs in = inputsFor(*mission);
    const Airport* landed = findAirport(endAirportId(*mission));
    const QList<TrackPoint> track = loadTrackFile(path);
    const FlightLog log = loadFlightLog(path);
    Debrief d = buildDebrief(*mission, plan, in.dep, landed, track, log, planned ? planned->icao : QString());
    if (d.available && log.takeoff.known()) {
        const QList<NavLogRow> navLog = buildNavLog(*mission, in, plan);
        DebriefSection points = navLogSection(navLog, followNavLog(navLog, buildRouteNodes(&*mission, in.dep, in.arr), track, log.takeoff.epochSec));
        if (!points.rows.isEmpty()) d.sections << points;
    }
    const EconomySettings& economy = data().settings.economy;
    const auto expected = plannedMoney(economy, *mission, in, plan), real = flownMoney(economy, *mission, in, plan);
    if (d.available && real) d.sections << moneySection(expected, *real, economy.currency);
    return d;
}

QList<FlownFlight> DispatchController::flownFlights() const {
    QList<FlownFlight> out;
    for (const Mission& m : data().missions) {
        const auto block = blockMinutes(m.postFlight);
        const MissionMetrics* plan = metricsFor(m.id);
        if (m.status != MissionStatus::Completed || !m.postFlight.recorded || !block || !plan) continue;
        auto log = m_flightLogs.constFind(m.id);
        if (log == m_flightLogs.constEnd()) log = m_flightLogs.insert(m.id, hasSavedTrack(m.id) ? loadFlightLog(trackFilePath(m.id)) : FlightLog{});
        const Airport* from = findAirport(m.departureAirportId);
        const Airport* to = findAirport(endAirportId(m));
        const Airport* planned = isDiverted(m) ? findAirport(m.arrivalAirportId) : nullptr;
        const Debrief d = buildDebrief(m, *plan, from, to, {}, *log, planned ? planned->icao : QString());
        FlownFlight f;
        f.missionId = m.id;
        f.missionCode = m.missionCode;
        f.departureIcao = from ? from->icao : "----";
        f.arrivalIcao = to ? to->icao : "----";
        if (from && to) {
            f.placed = true;
            f.departureLat = from->latitude;
            f.departureLon = from->longitude;
            f.arrivalLat = to->latitude;
            f.arrivalLon = to->longitude;
        }
        f.aircraftId = m.aircraftId;
        f.pic = m.postFlight.actualPic.trimmed().isEmpty() ? m.captainName.trimmed() : m.postFlight.actualPic.trimmed();
        f.sic = m.postFlight.actualSic.trimmed();
        f.offBlockUtc = parseUtcDateTime(m.postFlight.offBlockUtc);
        f.blockMinutes = *block;
        f.distanceNm = isDiverted(m) && from && to ? calculateDistanceNm(*from, *to) : plan->distanceNm;
        f.fuelUsedLbs = fuelUsedLbs(m.postFlight);
        f.arrivalDelayMin = d.arrivalDelayMin;
        f.landingFpm = d.landingFpm;
        if (d.passengers) f.passengerPoints = d.passengers->points;
        if (const auto money = flownMoney(data().settings.economy, m, inputsFor(m), *plan)) f.result = money->result();
        if (const auto burn = burnSample(m, plan)) f.fuelDifferencePct = qRound(100.0 * (burn->burnedLbs - burn->plannedLbs) / burn->plannedLbs);
        out.append(f);
    }
    std::stable_sort(out.begin(), out.end(), [](const FlownFlight& a, const FlownFlight& b) { return a.offBlockUtc < b.offBlockUtc; });
    return out;
}

DispatchController::LiveNavLog DispatchController::liveNavLog(const Mission& mission) const {
    const MissionInputs in = inputsFor(mission);
    const MissionMetrics* known = metricsFor(mission.id);
    LiveNavLog out{buildNavLog(mission, in, known ? *known : computeMetrics(mission)), {}};
    const FlightMoment& takeoff = m_recorder.log().takeoff;
    if (mission.id != m_trackedMissionId || !m_recorder.milestones().airborneSeen || !takeoff.known()) return out;
    out.flown = followNavLog(out.plan, buildRouteNodes(&mission, in.dep, in.arr), m_recorder.track(), takeoff.epochSec);
    return out;
}

std::optional<double> DispatchController::hardLandingFpm(const QString& missionId) const {
    if (missionId != m_trackedMissionId) return std::nullopt;
    const TouchdownReading& td = m_recorder.log().touchdown;
    return td.rateFpm > kHardLandingFpm ? std::optional(td.rateFpm) : std::nullopt;
}

void DispatchController::saveTrackOf(const QString& missionId) {
    const QString path = trackFilePath(missionId);
    if (path.isEmpty() || isReadOnly() || missionId != m_trackedMissionId || !m_recorder.milestones().airborneSeen) return;
    m_flightLogs.remove(missionId);
    const QList<TrackPoint> flight = m_recorder.flownTrack();
    QString error;
    if (flight.size() >= 2 && !saveTrackFile(path, flight, &error, m_recorder.log())) emit statusMessage("FLOWN TRACK NOT SAVED: " + error);
}

QString DispatchController::liveRecordingPath() const {
    return QFileInfo(m_store->storageLocation()).absolutePath() + "/live-flight.json";
}

void DispatchController::saveLiveFlight() {
    if (isReadOnly()) return; // it belongs to the copy of the program that has the data file
    const auto mission = findMission(m_trackedMissionId);
    const bool hasWatchAlerts = std::any_of(m_watchState.alerts.cbegin(), m_watchState.alerts.cend(),
                                            [](const WatchAlert& a) { return a.lifecycle != WatchAlertLifecycle::Candidate; });
    if (!mission || !isActiveStatus(mission->status) || (!m_recorder.milestones().hasAnyMilestone() && !hasWatchAlerts)) {
        QFile::remove(liveRecordingPath());
        m_savedMilestones = {};
        return;
    }
    m_savedMilestones = m_recorder.milestones();
    m_liveSavedUtc = QDateTime::currentDateTimeUtc();
    QString error;
    if (!saveLiveRecording(liveRecordingPath(), {m_recorder.milestones(), m_recorder.track(), m_liveSavedUtc, m_watchState, m_recorder.log()}, &error)) {
        emit statusMessage("FLIGHT RECORDING NOT SAVED: " + error);
    }
}

void DispatchController::restoreLiveFlight() {
    if (isReadOnly()) return;
    const auto recording = loadLiveRecording(liveRecordingPath());
    const auto mission = recording ? findMission(recording->milestones.missionId) : std::nullopt;
    if (!mission || !isActiveStatus(mission->status)) return;
    // A flight with its landing waits for its post-flight record. An unfinished one only counts when it can still be the
    // same flight: not when the mission is started again another day, or after a taxi that led nowhere.
    constexpr qint64 kTaxiSec = 3600, kFlightSec = 24 * 3600;
    const LiveFlightMilestones& ms = recording->milestones;
    const qint64 age = recording->savedUtc.secsTo(QDateTime::currentDateTimeUtc());
    if (ms.landingUtc.isEmpty() && age > (ms.airborneSeen ? kFlightSec : kTaxiSec)) return;
    m_trackedMissionId = ms.missionId;
    m_savedMilestones = ms;
    m_recorder.restore(ms, recording->track, findAirport(mission->departureAirportId), recording->log);
    m_liveSavedUtc = recording->savedUtc;
    if (recording->weatherWatch.missionId == ms.missionId) {
        m_watchState = recording->weatherWatch;
        syncPluginLinkState();
    }
    const QString text = QString("FLIGHT RECORDING OF %1 RESTORED (OFF BLOCK %2).")
                             .arg(mission->missionCode, formatUtcDateTime(ms.offBlockUtc));
    QTimer::singleShot(0, this, [this, text]() { emit statusMessage(text); }); // when the window is there
}

std::optional<Aircraft> DispatchController::plannedAircraft(const Mission& mission) const {
    const Aircraft* own = findAircraft(mission.aircraftId);
    return effectiveAircraft(own, performanceTablesFor(own));
}

RouteProgress DispatchController::currentRouteProgress() const {
    const auto m = findMission(m_trackedMissionId);
    const Airport* dep = m ? findAirport(m->departureAirportId) : nullptr;
    const Airport* arr = m ? findAirport(m->arrivalAirportId) : nullptr;
    const std::optional<Aircraft> ac = m ? plannedAircraft(*m) : std::nullopt;
    return computeRouteProgress(m_xplane->aircraftState(), m ? &(*m) : nullptr, dep, arr, ac ? &*ac : nullptr);
}

MissionEndCheck DispatchController::currentMissionEndCheck() const {
    const auto m = findMission(m_trackedMissionId);
    if (!m) return {};
    const Airport* arr = findAirport(m->arrivalAirportId);
    return evaluateMissionEnd(*m, arr, m_recorder.milestones(), m_xplane->aircraftState(), m_store->data().airports);
}

// At once for a new time, else now and then for the track and the fuel.
void DispatchController::saveLiveFlightWhenDue(bool trackGrew) {
    const LiveFlightMilestones& now = m_recorder.milestones();
    if (!now.hasAnyMilestone()) return;
    LiveFlightMilestones lastSaved = m_savedMilestones;
    lastSaved.missionId = now.missionId;
    lastSaved.fuelInLbs = now.fuelInLbs;
    constexpr qint64 kSaveEverySec = 30;
    const bool due = !m_liveSavedUtc.isValid() || std::abs(m_liveSavedUtc.secsTo(QDateTime::currentDateTimeUtc())) >= kSaveEverySec;
    const bool changed = trackGrew || m_savedMilestones.fuelInLbs != now.fuelInLbs;
    if (lastSaved != now || (due && changed)) saveLiveFlight();
}

// Automatic end-of-mission detection: after landing, stopped at any stand of the destination or of the alternate with
// all engines shut down AND parking brake set. At another airport only when the pilot asks for it in the cockpit.
void DispatchController::completeMissionAtTheStand(const XPlaneAircraftState& state, const QDateTime& nowUtc, bool askedFor) {
    if (!m_autoTransitionFromSim) return;
    const auto tracked = findMission(m_trackedMissionId);
    if (!tracked || (tracked->status != MissionStatus::InFlight && tracked->status != MissionStatus::Released)) return;
    const MissionEndCheck end = evaluateMissionEnd(*tracked, findAirport(tracked->arrivalAirportId), m_recorder.milestones(), state,
                                                   m_store->data().airports);
    if (!(askedFor ? end.canCompleteHere() : end.shouldComplete()) || !m_recorder.canCompleteByItself()) return;

    PostFlightRecord rec = m_recorder.finish(*tracked, m_store->data().defaultCaptain, state, nowUtc, end.parkedAt());
    rec.landedAirportId = end.landedAirportId;
    QString err;
    const auto done = recordPostFlight(m_trackedMissionId, rec, &err);
    if (!done) {
        emit statusMessage(QString("MISSION %1 NOT COMPLETED BY ITSELF: %2 RECORD THE POST-FLIGHT.").arg(tracked->missionCode, err));
        return;
    }
    const auto blk = blockMinutes(rec);
    const QString summary = QString("Mission %1 completed at %2 (block %3, fuel %4 lb)")
                                .arg(done->missionCode, end.parkedAt(), blk ? formatDuration(*blk) : QString("--"),
                                     QString::number(fuelUsedLbs(rec)));
    if (m_pluginLink) m_pluginLink->sendMissionCompleted(done->id, summary);
    emit missionAutoCompleted(done->id, summary);
}

std::optional<QStringList> DispatchController::departureProblems() const {
    const auto mission = findMission(m_trackedMissionId);
    const MissionMetrics* plan = metricsFor(m_trackedMissionId);
    if (!mission || !plan || mission->status == MissionStatus::Completed || mission->status == MissionStatus::Cancelled) return std::nullopt;
    const LiveFlightMilestones& flown = m_recorder.milestones();
    if ((flown.missionId == mission->id && flown.airborneSeen) || m_xplane->linkState() != XPlaneLinkState::Live) return std::nullopt;
    const auto planned = plannedAircraft(*mission);
    return apron::departureProblems(*plan, findAirport(mission->departureAirportId), planned ? &*planned : nullptr, m_xplane->aircraftState());
}

std::optional<ArrivalBrief> DispatchController::arrivalBrief(const RouteProgress& progress) const {
    const auto mission = findMission(m_trackedMissionId);
    const MissionMetrics* plan = metricsFor(m_trackedMissionId);
    if (!mission || !plan || !isXPlaneConnected() || m_xplane->aircraftState().onGround) return std::nullopt;
    // The report is read once a minute: the window, the cockpit and every tablet ask for this
    const QString key = QString("%1 %2 %3").arg(mission->id, mission->arrivalAirportId).arg(QDateTime::currentSecsSinceEpoch() / 60);
    if (key != m_arrivalWeatherKey) {
        m_arrivalWeatherKey = key;
        m_arrivalWeather.reset();
        const XPlaneRouteWeatherReport report = resolveXPlaneRouteWeather(mission->id);
        for (const RouteWeatherStation& s : report.stations) {
            if (s.role == "ARR" && !s.weather.metarRaw.isEmpty()) m_arrivalWeather = s.weather;
        }
    }
    return apron::arrivalBrief(*mission, inputsFor(*mission), *plan, progress, m_xplane->aircraftState(), m_arrivalWeather);
}

std::optional<Schedule::ArrivalOutlook> DispatchController::arrivalOutlook(const RouteProgress& progress) const {
    const auto mission = findMission(m_trackedMissionId);
    const XPlaneAircraftState& state = m_xplane->aircraftState();
    const MissionMetrics* plan = metricsFor(m_trackedMissionId);
    if (!mission || !plan || !state.valid || state.onGround || state.simReplay || progress.eteRemainingMin <= 0) return std::nullopt;
    const QDateTime planned = plan->etaUtc.addSecs(-progress.eteRemainingMin * 60);
    const QDateTime cockpit = cockpitClockUtc(state, planned);
    const QDateTime now = cockpit.isValid() ? cockpit : state.receivedAtUtc;
    return m_schedule.arrivalOutlook(*mission, now.addSecs(progress.eteRemainingMin * 60));
}

void DispatchController::onXPlaneStateUpdated(const XPlaneAircraftState& state) {
    if (!state.valid) return;
    if (state.simReplay) { // looking at a flight again is no second flight
        emit xplaneTrackingUpdated();
        return;
    }

    const QDateTime nowUtc = state.receivedAtUtc.isValid() ? state.receivedAtUtc : QDateTime::currentDateTimeUtc();
    const auto trackedMission = findMission(m_trackedMissionId);
    const bool wasAtTheStand = m_recorder.milestones().offBlockUtc.isEmpty();
    const FlightRecorder::Step step = m_recorder.update(
        state, nowUtc,
        trackedMission ? findAirport(trackedMission->departureAirportId) : nullptr,
        trackedMission ? findAirport(trackedMission->arrivalAirportId) : nullptr);
    if (step.landingEstimated) emit statusMessage("LANDED WHILE X-PLANE WAS NOT CONNECTED: THE LANDING TIME IS AN ESTIMATE.");
    if (step.startedAgain) saveLiveFlight();
    if (wasAtTheStand && !m_recorder.milestones().offBlockUtc.isEmpty()) {
        if (const auto problems = departureProblems(); problems && !problems->isEmpty()) {
            emit statusMessage("LEAVING THE STAND, BUT CHECK: " + problems->join(" ").toUpper());
        }
    }
    if (step.recorded) {
        saveLiveFlightWhenDue(step.trackGrew);
        // Auto-transition a Released mission to In Flight once airborne in X-Plane
        if (m_autoTransitionFromSim && step.tookOff && trackedMission && trackedMission->status == MissionStatus::Released) {
            transitionMissionStatus(m_trackedMissionId, MissionStatus::InFlight);
        }
        completeMissionAtTheStand(state, nowUtc);
    }

    emit xplaneTrackingUpdated();

    // Every few seconds the next point and the fuel for the window in the cockpit
    if (trackedMission && m_pluginLink->isPluginConnected() && (!m_flightLinesUtc.isValid() || std::abs(m_flightLinesUtc.secsTo(nowUtc)) >= 5)) {
        m_flightLinesUtc = nowUtc;
        const MissionInputs in = inputsFor(*trackedMission);
        const RouteProgress progress = computeRouteProgress(state, &*trackedMission, in.dep, in.arr, in.ac);
        const MissionMetrics* plan = metricsFor(trackedMission->id);
        const LiveNavLog log = liveNavLog(*trackedMission);
        QStringList lines = cockpitFlightLines(progress, log.plan, log.flown, plan ? fuelOutlook(*plan, progress, state) : std::nullopt, state);
        if (const auto problems = departureProblems()) {
            for (const QString& problem : *problems) lines << "CHECK: " + problem; // the plugin shows these in amber
            if (problems->isEmpty()) lines << "Fuel, load and aircraft are as planned.";
        }
        if (const auto arrival = arrivalBrief(progress); arrival && !lines.isEmpty()) {
            for (const QString& line : {describeDescent(*arrival), describeLanding(*arrival)}) {
                if (!line.isEmpty()) lines << line;
            }
        }
        m_pluginLink->sendFlightLines(trackedMission->id, lines);
    }

    // Run weather watch immediately on first live telemetry, state transitions (pause/unpause,
    // real-weather toggle, takeoff/landing), or when sim time accelerates by >= 5 min.
    if (m_watchRunner->isRunning()) {
        const QDateTime wxTime = xplaneWeatherTimeUtc();
        const bool simJumped = m_watchState.lastCheckedUtc.isValid() && wxTime.isValid() &&
                               std::abs(m_watchState.lastCheckedUtc.secsTo(wxTime)) >= m_watchSettings.simAcceleratedCheckSec;
        if (!m_watchTriggeredForSession || step.modeChanged || simJumped) {
            m_watchTriggeredForSession = true;
            triggerWeatherWatchNow();
        }
    }
}

} // namespace apron
