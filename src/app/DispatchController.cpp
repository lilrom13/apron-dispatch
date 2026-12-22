#include "DispatchController.h"
#include "WeatherWatchRunner.h"
#include "services/TrackFile.h"
#include "domain/AviationCalc.h"
#include "domain/Geo.h"
#include "domain/RunwayPlanning.h"
#include "domain/SimBriefLink.h"
#include "services/LnmPlanParser.h"
#include "services/RunwayDatabase.h"
#include "services/WeatherService.h"
#include "services/XPlaneAirportParser.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <utility>

namespace apron {

namespace {

void clearSignOff(Mission& m) {
    m.briefedAtUtc.clear();
    m.dispatcherName.clear();
    m.dispatcherLicense.clear();
    m.picSignature.clear();
    m.dispatchReleaseCode.clear();
    m.signedFingerprint.clear();
    m.signedAircraftFile.clear();
}

QString nowStamp() {
    return QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm") + "Z";
}

} // namespace

DispatchController::DispatchController(std::unique_ptr<IDataStore> store, QObject* parent)
    : QObject(parent), m_store(std::move(store)) {
    m_missionModel = new MissionTableModel(this);
    m_airportModel = new AirportTableModel(this);
    m_fleetModel = new FleetTableModel(this);
    m_weather = new WeatherApiClient(this);
    m_simBrief = new SimBriefClient(this);
    m_runwayClient = new RunwayDataClient(this);
    m_xplane = new XPlaneClient(this);
    const QString tileCacheDir = QFileInfo(m_store->storageLocation()).absolutePath() + "/osm-tiles";
    m_osmTiles = new OsmTileProvider(tileCacheDir, this);
    const QString appVer = QCoreApplication::applicationVersion().isEmpty()
        ? QStringLiteral("0.1.0")
        : QCoreApplication::applicationVersion();
    m_pluginLink = new PluginLinkServer(appVer, this);
    m_watchRunner = new WeatherWatchRunner(this);

    connect(m_watchRunner, &WeatherWatchRunner::checkDue, this, &DispatchController::triggerWeatherWatchNow);
    connect(m_watchRunner, &WeatherWatchRunner::evaluationFinished, this, &DispatchController::onWeatherWatchFinished);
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
                m_flightTrack.clear();
                m_flightMilestones = LiveFlightMilestones{};
                m_flightMilestones.missionId = m->id;
                m_prevXPlaneState.reset();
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
        m_flightTrack.clear();
        m_flightMilestones = LiveFlightMilestones{};
        m_flightMilestones.missionId = m_trackedMissionId;
        m_prevXPlaneState.reset();
        clearWatchForMissionEnd();
        saveLiveFlight();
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
                                        !m_flightMilestones.landingUtc.isEmpty() &&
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
        if (m_trackedMissionId == id && m && !m_flightMilestones.landingUtc.isEmpty() && m_xplane->aircraftState().valid) {
            // Re-run telemetry handler once so auto-completion logs the flight if criteria are met.
            onXPlaneStateUpdated(m_xplane->aircraftState());
            if (const auto after = findMission(id); after && after->status == MissionStatus::Completed) {
                clearMissionSession(id, QStringLiteral("COMPLETED"));
                return;
            }
            emit statusMessage(QString("MISSION %1 CANNOT AUTO-COMPLETE YET -- RECORD POST-FLIGHT IN APRON DISPATCH.")
                                   .arg(m->missionCode));
            return;
        }
        clearMissionSession(id, QStringLiteral("ENDED"));
    });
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

    connect(m_xplane, &XPlaneClient::aircraftStateUpdated,
            this, &DispatchController::onXPlaneStateUpdated);
    connect(m_xplane, &XPlaneClient::linkStateChanged, this,
            [this](XPlaneLinkState st, const QString& summary) {
                emit statusMessage("X-PLANE LINK: " + summary);
                if (st != XPlaneLinkState::Live) {
                    m_watchTriggeredForSession = false;
                }
                emit xplaneTrackingUpdated();
                if (m_watchRunner->isRunning()) triggerWeatherWatchNow();
            });
    connect(m_xplane, &XPlaneClient::radarCellsUpdated, this, [this](int) {
        emit xplaneTrackingUpdated();
    });

    connect(m_weather, &WeatherApiClient::weatherReady, this,
            [this](const QString& missionId, const WeatherBriefing& briefing, const QString& note) {
                QStringList notes;
                if (!note.isEmpty()) notes << note;
                // Without a source it is the online weather of right now, whatever time the simulator is set to
                if (briefing.source.isEmpty()) notes << "Latest weather from the internet: X-Plane did not answer and has no weather files for the departure time";
                applyWeather(missionId, briefing, notes.join("; "));
            });
    m_weatherWait = new QTimer(this);
    m_weatherWait->setSingleShot(true);
    m_weatherWait->setInterval(2500);
    connect(m_weatherWait, &QTimer::timeout, this, &DispatchController::finishWeatherWait);
    connect(m_xplane, &XPlaneClient::aircraftStateUpdated, this, [this]() {
        if (m_weatherWait->isActive() && xplaneWeatherTimeKnown()) finishWeatherWait();
    });
    connect(m_weather, &WeatherApiClient::weatherFailed, this,
            [this](const QString& missionId, const QString& error) {
                emit statusMessage("WEATHER FETCH FAILED: " + error);
                emit weatherFailed(missionId, error);
            });
    connect(m_runwayClient, &RunwayDataClient::progress, this, &DispatchController::runwayDownloadProgress);
    connect(m_runwayClient, &RunwayDataClient::downloaded, this, [this](const QByteArray& csv) {
        // Background downloads report in the status bar only; nobody asked for a result dialog.
        if (m_runwayDownloadIsAutomatic) {
            importRunwayDatabase(csv, true, true);
            return;
        }
        emit runwayDownloadFinished(importRunwayDatabase(csv, true));
    });
    connect(m_runwayClient, &RunwayDataClient::failed, this, [this](const QString& error) {
        if (m_runwayDownloadIsAutomatic) {
            emit statusMessage("AUTOMATIC RUNWAY DOWNLOAD FAILED (WILL RETRY LATER): " + error);
            return;
        }
        RunwayImportResult r;
        r.error = "Download failed: " + error;
        emit statusMessage("RUNWAY DATABASE DOWNLOAD FAILED: " + error);
        emit runwayDownloadFinished(r);
    });

    m_aircraftFolders = {QFileInfo(m_store->storageLocation()).absolutePath() + "/aircraft-types"};
    m_aircraftFiles = loadAircraftTypes(m_aircraftFolders);
    restoreLiveFlight();
    syncModels(); // also chooses the mission to follow when none was restored
}

DispatchController::~DispatchController() {
    if (m_standsThread) {
        m_standsThread->disconnect(this);
        m_standsThread->requestInterruption();
        m_standsThread->wait();
        delete m_standsThread;
    }
    saveLiveFlight();
    if (isReadOnly()) return; // the deletions were not saved
    for (const QString& id : std::as_const(m_deletedMissions)) {
        if (const QString track = trackFilePath(id); !findMission(id) && !track.isEmpty()) QFile::remove(track);
    }
}

QString DispatchController::backendName() const { return m_store->backendName(); }
QString DispatchController::storageLocation() const { return m_store->storageLocation(); }
QString DispatchController::loadWarning() const { return m_store->loadWarning(); }
bool DispatchController::isReadOnly() const { return m_store->isReadOnly(); }
const AppData& DispatchController::data() const { return m_store->data(); }

QDate DispatchController::today() {
    return QDateTime::currentDateTimeUtc().date();
}

bool DispatchController::checkStore(const StoreResult& res) {
    if (!res.ok) {
        emit statusMessage("NOT SAVED: " + res.error);
        emit storageError(res.error);
    }
    return res.ok;
}

// ---- Caches & models ------------------------------------------------------------------------

void DispatchController::rebuildMetricsCache() {
    const AppData& snapshot = m_store->data();
    const QDate day = today();
    m_maintenance.clear();
    for (const auto& ac : snapshot.aircraft) {
        if (!ac.maintenance.isEmpty()) {
            m_maintenance.insert(ac.id, maintenanceStatuses(ac, snapshot.missions, day));
        }
    }
    m_schedule = {};
    m_metrics.clear();
    m_metrics.reserve(snapshot.missions.size());
    for (const auto& m : snapshot.missions) {
        m_metrics.insert(m.id, computeMissionMetrics(m, inputsFor(m)));
    }
    QHash<QString, QDateTime> arrivals;
    for (auto it = m_metrics.cbegin(); it != m_metrics.cend(); ++it) arrivals.insert(it.key(), it->etaUtc);
    m_schedule = Schedule(snapshot, arrivals);
    for (const auto& m : snapshot.missions) {
        // Inspections depend on the flights before, which are known only now
        if (m_maintenance.contains(m.aircraftId) && isActiveStatus(m.status) && m_schedule.usedBefore(m).flights > 0) {
            m_metrics[m.id] = computeMissionMetrics(m, inputsFor(m));
        }
        const QList<MissionAlert> alerts = m_schedule.alertsFor(m, arrivals.value(m.id));
        if (!alerts.isEmpty()) m_metrics[m.id].alerts += alerts;
    }
}

void DispatchController::syncModels() {
    rebuildMetricsCache();
    const AppData& snapshot = m_store->data();
    if (!findMission(m_trackedMissionId)) setTrackedMissionId(chooseDefaultTrackedMissionId());
    m_missionModel->setDataSnapshot(snapshot, m_metrics);
    m_airportModel->setAirports(snapshot.airports);
    m_fleetModel->setAircraft(snapshot.aircraft, m_aircraftFiles.types);
    syncPluginMissionList();
    emit dataChanged();
}

std::optional<Mission> DispatchController::findMission(const QString& id) const {
    for (const auto& m : m_store->data().missions) {
        if (m.id == id) return m;
    }
    return std::nullopt;
}

const Airport* DispatchController::findAirport(const QString& id) const {
    if (id.isEmpty()) return nullptr;
    for (const auto& a : m_store->data().airports) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

const Airport* DispatchController::findAirportByIcao(const QString& icao) const {
    const QString code = icao.trimmed();
    if (code.isEmpty()) return nullptr;
    for (const auto& a : m_store->data().airports) {
        if (a.icao.compare(code, Qt::CaseInsensitive) == 0) return &a;
    }
    return nullptr;
}

const Aircraft* DispatchController::findAircraft(const QString& id) const {
    if (id.isEmpty()) return nullptr;
    for (const auto& ac : m_store->data().aircraft) {
        if (ac.id == id) return &ac;
    }
    return nullptr;
}

MissionInputs DispatchController::inputsFor(const Mission& m) const {
    MissionInputs in;
    in.dep = findAirport(m.departureAirportId);
    in.arr = findAirport(m.arrivalAirportId);
    in.alt = findAirport(m.alternateAirportId);
    in.ac = findAircraft(m.aircraftId);
    in.tables = performanceTablesFor(in.ac);
    in.airlineName = data().settings.airlineName;
    in.airlineLogo = data().settings.airlineLogo;
    in.landingFactor = data().settings.landingFactor;
    for (const CrewMember& c : data().crew) {
        if (c.name == m.captainName) in.picLicence = c.licence;
        if (c.name == m.firstOfficerName) in.sicLicence = c.licence;
    }
    if (in.ac) {
        const auto it = m_maintenance.constFind(in.ac->id);
        if (it != m_maintenance.constEnd()) in.maintenance = *it;
        else if (!in.ac->maintenance.isEmpty()) in.maintenance = maintenanceStatuses(*in.ac, data().missions, today());
        if (!in.maintenance.isEmpty()) in.usedBefore = m_schedule.usedBefore(m);
    }
    return in;
}

MissionMetrics DispatchController::computeMetrics(const Mission& mission) const {
    MissionMetrics m = computeMissionMetrics(mission, inputsFor(mission));
    m.alerts += m_schedule.alertsFor(mission, m.etaUtc);
    return m;
}

AircraftUse DispatchController::usedBefore(const Mission& mission) const { return m_schedule.usedBefore(mission); }

const MissionMetrics* DispatchController::metricsFor(const QString& missionId) const {
    const auto it = m_metrics.constFind(missionId);
    return it == m_metrics.constEnd() ? nullptr : &it.value();
}

// ---- Aircraft files -----------------------------------------------------------------------------

const PerformanceTables* DispatchController::performanceTablesFor(const Aircraft* aircraft) const {
    return findPerformanceTables(m_aircraftFiles.types, aircraft);
}

void DispatchController::reloadAircraftFiles() {
    m_aircraftFiles = loadAircraftTypes(m_aircraftFolders);
    watchAircraftFolders();
    syncModels();
}

void DispatchController::watchAircraftFiles(const QString& documentsFolder) {
    if (!m_aircraftWatcher) {
        m_aircraftWatcher = new QFileSystemWatcher(this);
        m_aircraftReload = new QTimer(this);
        m_aircraftReload->setSingleShot(true);
        m_aircraftReload->setInterval(700);
        const auto later = [this]() { m_aircraftReload->start(); };
        connect(m_aircraftWatcher, &QFileSystemWatcher::directoryChanged, this, later);
        connect(m_aircraftWatcher, &QFileSystemWatcher::fileChanged, this, later);
        connect(m_aircraftReload, &QTimer::timeout, this, &DispatchController::onAircraftFolderChanged);
    }
    if (!documentsFolder.isEmpty() && !m_aircraftFolders.contains(documentsFolder)) {
        if (QDir().mkpath(documentsFolder)) {
            m_aircraftFolders.prepend(documentsFolder);
        } else {
            emit statusMessage("COULD NOT CREATE " + QDir::toNativeSeparators(documentsFolder) + ", AIRCRAFT FILES STAY IN " +
                               QDir::toNativeSeparators(aircraftFilesFolder()));
        }
    }
    reloadAircraftFiles();
}

// Again after every reading: a file that was replaced, or a folder made since, is not watched yet.
void DispatchController::watchAircraftFolders() {
    if (!m_aircraftWatcher) return;
    QStringList paths;
    for (const QString& folder : std::as_const(m_aircraftFolders)) {
        const QDir dir(folder);
        if (!dir.exists()) continue;
        paths << folder;
        for (const QFileInfo& f : dir.entryInfoList({"*.json"}, QDir::Files)) paths << f.filePath();
    }
    const QStringList watched = m_aircraftWatcher->files() + m_aircraftWatcher->directories();
    paths.removeIf([&](const QString& p) { return watched.contains(p); });
    if (!paths.isEmpty()) m_aircraftWatcher->addPaths(paths);
}

void DispatchController::onAircraftFolderChanged() {
    const AircraftTypes before = m_aircraftFiles;
    AircraftTypes now = loadAircraftTypes(m_aircraftFolders);
    watchAircraftFolders();
    const auto namesMissingIn = [](const AircraftTypes& from, const AircraftTypes& in) {
        QStringList names;
        for (const PerformanceTables& t : from.types) {
            if (std::none_of(in.types.begin(), in.types.end(), [&](const auto& o) { return o.checksum == t.checksum; })) names << t.name.toUpper();
        }
        return names;
    };
    const QStringList added = namesMissingIn(now, before);
    const QStringList removed = namesMissingIn(before, now);
    const bool sameOrder = std::equal(now.types.begin(), now.types.end(), before.types.begin(), before.types.end(),
                                      [](const auto& a, const auto& b) { return a.checksum == b.checksum && a.fileName == b.fileName; });
    if (sameOrder && now.problems == before.problems) return; // for example our own copy of an added file

    m_aircraftFiles = std::move(now);
    syncModels();
    if (!m_aircraftFiles.problems.isEmpty() && m_aircraftFiles.problems != before.problems) {
        emit statusMessage("AIRCRAFT FILE NOT USED: " + m_aircraftFiles.problems.first());
    } else if (!added.isEmpty()) {
        emit statusMessage("AIRCRAFT FILE LOADED: " + added.join(", "));
    } else if (!removed.isEmpty()) {
        emit statusMessage("AIRCRAFT FILE REMOVED: " + removed.join(", "));
    } else if (m_aircraftFiles.problems.isEmpty()) {
        emit statusMessage("ALL AIRCRAFT FILES ARE IN ORDER.");
    }
    emit aircraftFilesChanged();
}

QString DispatchController::prepareAircraftFilesFolder() {
    if (QDir().mkpath(aircraftFilesFolder())) watchAircraftFolders();
    return aircraftFilesFolder();
}

QString DispatchController::aircraftFileTarget(const QString& filePath) const {
    const QString name = "/" + QFileInfo(filePath).completeBaseName() + ".json";
    for (const QString& folder : m_aircraftFolders) {
        if (QFileInfo::exists(folder + name)) return folder + name;
    }
    return aircraftFilesFolder() + name;
}

std::optional<PerformanceTables> DispatchController::importAircraftFile(const QString& filePath, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<PerformanceTables> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    QFile in(filePath);
    if (!in.open(QIODevice::ReadOnly)) return fail(in.errorString());
    const QByteArray json = in.readAll();
    in.close();
    auto type = readAircraftType(json, errorOut);
    if (!type) return std::nullopt;

    const QFileInfo target(aircraftFileTarget(filePath));
    if (!QDir().mkpath(target.path())) return fail("Could not create the folder " + QDir::toNativeSeparators(target.path()));
    type->fileName = target.fileName();
    QSaveFile out(target.filePath());
    if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size() || !out.commit()) return fail(out.errorString());
    reloadAircraftFiles();
    emit statusMessage("AIRCRAFT FILE ADDED: " + type->name.toUpper());
    return type;
}

OpsStats DispatchController::computeOpsStats() const {
    OpsStats stats;
    for (const auto& m : m_store->data().missions) {
        if (!isActiveStatus(m.status)) continue;
        ++stats.activeMissions;
        stats.totalPax += m.passengers.size();
        if (m.payload.hasPayload) {
            ++stats.withPayload;
            stats.activeCargoKg += m.payload.weightKg;
        }
        if (const MissionMetrics* met = metricsFor(m.id)) {
            stats.dangerCount += met->countAlerts(AlertLevel::Danger);
            stats.alertCount += met->countAlerts(AlertLevel::Danger) + met->countAlerts(AlertLevel::Warning);
        }
    }
    for (const auto& list : m_maintenance) {
        for (const auto& st : list) {
            if (st.state == MaintenanceState::Overdue || st.state == MaintenanceState::DueSoon) ++stats.maintenanceDue;
        }
    }
    return stats;
}

// ---- Lifecycle --------------------------------------------------------------------------------

QString DispatchController::nextMissionCode() const {
    const QString prefix = QString("%1-%2-").arg(data().settings.airlineCode, QDateTime::currentDateTimeUtc().toString("yyMM"));
    const QRegularExpression re("^" + QRegularExpression::escape(prefix) + "(\\d+)");
    int highest = 0;
    for (const auto& m : m_store->data().missions) {
        const auto match = re.match(m.missionCode);
        if (match.hasMatch()) highest = std::max(highest, match.captured(1).toInt());
    }
    QString code;
    int seq = highest + 1;
    do {
        code = prefix + QString("%1").arg(seq++, 3, 10, QChar('0'));
    } while (isMissionCodeTaken(code));
    return code;
}

bool DispatchController::isMissionCodeTaken(const QString& code, const QString& excludeMissionId) const {
    const QString wanted = code.trimmed();
    for (const auto& m : m_store->data().missions) {
        if (m.id != excludeMissionId && m.missionCode.compare(wanted, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
}

QList<MissionStatus> DispatchController::allowedTransitionsFor(const QString& missionId) const {
    const auto m = findMission(missionId);
    return m ? allowedTransitions(m->status) : QList<MissionStatus>{};
}

QString DispatchController::applySignOffRules(Mission& m, MissionStatus from) const {
    const AppData& data = this->data();
    const bool wasSigned = isSignedStatus(from);
    if (isSignedStatus(m.status) && m.status != MissionStatus::Completed) {
        if (!wasSigned || m.briefedAtUtc.isEmpty()) {
            const QString dispatcher = data.settings.dispatcherName.trimmed();
            if (dispatcher.isEmpty()) {
                return "No dispatcher is set. Enter the dispatcher name and licence in "
                       "File > Settings before signing a briefing.";
            }
            QString pic = m.captainName.trimmed();
            if (pic.isEmpty()) pic = data.defaultCaptain.trimmed();
            if (pic.isEmpty()) {
                return "No pilot in command is assigned. Enter the captain on the mission "
                       "(or a default captain in the airline profile) before signing.";
            }
            m.briefedAtUtc = nowStamp();
            m.dispatcherName = dispatcher;
            m.dispatcherLicense = data.settings.dispatcherLicense.trimmed();
            m.picSignature = pic;
        }
        if (m.dispatchReleaseCode.isEmpty()) {
            m.dispatchReleaseCode = "REL-" + data.settings.airlineCode + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(6).toUpper();
        }
        m.signedFingerprint = dispatchFingerprint(m);
        if (m.status != from && m.status != MissionStatus::InFlight) { // signed or released with the figures of now
            const PerformanceTables* tables = performanceTablesFor(findAircraft(m.aircraftId));
            m.signedAircraftFile = tables ? tables->identity() : "none";
        }
    } else if (!isSignedStatus(m.status)) {
        clearSignOff(m);
    }
    return {};
}

std::optional<Mission> DispatchController::persistMission(Mission mission, const QString& message) {
    const auto before = findMission(mission.id);
    const StoreResult res = m_store->saveMission(mission);
    checkStore(res);
    const QString what = !before ? "Add " : before->status != mission.status ? "Status of " : "Edit ";
    m_history.add({what + mission.missionCode, RecordChange<Mission>{before, mission}});
    syncModels();
    emit missionSaved(mission.id);
    if (!message.isEmpty()) emit statusMessage(message);
    return mission;
}

std::optional<Mission> DispatchController::saveMission(Mission mission, QString* errorOut) {
    auto fail = [errorOut](const QString& e) -> std::optional<Mission> {
        if (errorOut) *errorOut = e;
        return std::nullopt;
    };

    mission.missionCode = mission.missionCode.trimmed().toUpper();
    if (mission.missionCode.isEmpty()) return fail("A mission code is required.");
    if (isMissionCodeTaken(mission.missionCode, mission.id)) {
        return fail(QString("Mission code %1 is already used by another mission.").arg(mission.missionCode));
    }
    if (!mission.departureAirportId.isEmpty() && !findAirport(mission.departureAirportId)) {
        return fail("The departure airport is not in the directory.");
    }
    if (!mission.arrivalAirportId.isEmpty() && !findAirport(mission.arrivalAirportId)) {
        return fail("The arrival airport is not in the directory.");
    }
    if (!mission.alternateAirportId.isEmpty() && !findAirport(mission.alternateAirportId)) {
        return fail("The alternate airport is not in the directory.");
    }
    if (!mission.aircraftId.isEmpty() && !findAircraft(mission.aircraftId)) {
        return fail("The assigned aircraft is not in the fleet registry.");
    }

    const auto existing = mission.id.isEmpty() ? std::nullopt : findMission(mission.id);
    QString note;
    if (!existing) {
        if (mission.status != MissionStatus::Draft && mission.status != MissionStatus::Scheduled) {
            return fail("A new mission starts as Draft or Scheduled. Brief and release it from the Briefing tab.");
        }
        clearSignOff(mission);
        mission.postFlight = {};
    } else {
        // Sign-off, weather and post-flight data are owned by their own commands, not by edits.
        mission.briefedAtUtc = existing->briefedAtUtc;
        mission.dispatcherName = existing->dispatcherName;
        mission.dispatcherLicense = existing->dispatcherLicense;
        mission.picSignature = existing->picSignature;
        mission.dispatchReleaseCode = existing->dispatchReleaseCode;
        mission.signedFingerprint = existing->signedFingerprint;
        mission.signedAircraftFile = existing->signedAircraftFile;
        mission.weather = existing->weather;
        mission.postFlight = existing->postFlight;
        if (mission.status != existing->status && !canTransition(existing->status, mission.status)) {
            return fail(QString("A mission cannot go from %1 to %2.")
                            .arg(toString(existing->status), toString(mission.status)));
        }
        // A sign-off covers the plan as it was signed. Any planning change withdraws it.
        if ((mission.status == MissionStatus::Briefed || mission.status == MissionStatus::Released) &&
            mission.status == existing->status &&
            dispatchFingerprint(mission) != existing->signedFingerprint) {
            note = QString(" %1 WITHDRAWN: PLAN CHANGED AFTER SIGN-OFF -- STATUS BACK TO SCHEDULED, RE-BRIEF REQUIRED.")
                       .arg(toString(existing->status).toUpper());
            mission.status = MissionStatus::Scheduled;
        }
        const QString err = applySignOffRules(mission, existing->status);
        if (!err.isEmpty()) return fail(err);
        if (mission.status == MissionStatus::InFlight || mission.status == MissionStatus::Completed) {
            mission.signedFingerprint = dispatchFingerprint(mission);
        }
    }

    const QString message = QString("%1 MISSION %2.%3")
                                .arg(existing ? "UPDATED" : "CREATED", mission.missionCode, note);
    return persistMission(std::move(mission), message);
}

std::optional<Mission> DispatchController::saveMissionWithAirports(
    Mission mission,
    const QList<Airport>& pendingAirports,
    QString* errorOut
) {
    // Save only the pending airports the mission still uses, reusing directory entries when an
    // airport with the same ICAO now exists.
    QHash<QString, QString> idMap;
    QList<Airport> toSave;
    for (const Airport& pending : pendingAirports) {
        const bool used = pending.id == mission.departureAirportId || pending.id == mission.arrivalAirportId ||
                          pending.id == mission.alternateAirportId;
        if (!used) continue;
        if (const Airport* existing = findAirportByIcao(pending.icao)) {
            idMap.insert(pending.id, existing->id);
        } else {
            Airport a = pending;
            a.id.clear();
            toSave.append(a);
            idMap.insert(pending.id, QString{}); // filled after saving
        }
    }
    if (!toSave.isEmpty()) {
        QList<Airport*> ptrs;
        for (auto& a : toSave) ptrs << &a;
        fillRunwaysFromCache(ptrs);
        QList<QString> pendingIds;
        for (const Airport& pending : pendingAirports) {
            if (idMap.contains(pending.id) && idMap.value(pending.id).isEmpty()) pendingIds << pending.id;
        }
        checkStore(m_store->saveAirports(toSave));
        for (int i = 0; i < toSave.size() && i < pendingIds.size(); ++i) {
            idMap.insert(pendingIds[i], toSave[i].id);
        }
        downloadMissingRunways();
        fillMissingStands();
    }
    auto remap = [&idMap](QString& id) {
        if (idMap.contains(id)) id = idMap.value(id);
    };
    remap(mission.departureAirportId);
    remap(mission.arrivalAirportId);
    remap(mission.alternateAirportId);
    if (!toSave.isEmpty()) syncModels();
    return saveMission(std::move(mission), errorOut);
}

std::optional<Mission> DispatchController::buildNextLeg(const QString& missionId) const {
    const auto found = findMission(missionId);
    if (!found) return std::nullopt;
    const MissionMetrics* metrics = metricsFor(missionId);
    return nextLegOf(*found, metrics ? metrics->etaUtc : QDateTime());
}

std::optional<Mission> DispatchController::duplicateMission(const QString& missionId) {
    const auto found = findMission(missionId);
    if (!found) return std::nullopt;

    Mission copy = *found;
    copy.id.clear();
    copy.missionCode = nextMissionCode();
    copy.title = found->title.isEmpty() ? QString{} : found->title + " (copy)";
    copy.status = MissionStatus::Draft;
    copy.weather = {};
    copy.postFlight = {};
    clearSignOff(copy);
    for (auto& p : copy.passengers) p.id.clear();

    QString err;
    const auto saved = saveMission(std::move(copy), &err);
    if (!saved) {
        emit statusMessage("DUPLICATE FAILED: " + err);
        return std::nullopt;
    }
    emit statusMessage(QString("DUPLICATED %1 AS %2.").arg(found->missionCode, saved->missionCode));
    return saved;
}

bool DispatchController::deleteMission(const QString& missionId) {
    const auto found = findMission(missionId);
    if (!found) return false;
    const QString code = found->missionCode;
    checkStore(m_store->deleteMission(missionId));
    m_deletedMissions << missionId;
    m_history.add({"Delete " + code, RecordChange<Mission>{*found, std::nullopt}});
    syncModels();
    emit statusMessage("DELETED MISSION " + code + ".");
    return true;
}

std::optional<Mission> DispatchController::transitionMissionStatus(
    const QString& missionId,
    MissionStatus to,
    QString* errorOut
) {
    auto fail = [errorOut](const QString& e) -> std::optional<Mission> {
        if (errorOut) *errorOut = e;
        return std::nullopt;
    };
    const auto found = findMission(missionId);
    if (!found) return fail("Mission not found.");
    if (!canTransition(found->status, to)) {
        return fail(QString("%1 cannot go from %2 to %3.")
                        .arg(found->missionCode, toString(found->status), toString(to)));
    }
    if (to == MissionStatus::Completed) {
        return fail("Record the post-flight actuals to complete a flight.");
    }
    if (isSignedStatus(to) && to != MissionStatus::InFlight &&
        (found->departureAirportId.isEmpty() || found->arrivalAirportId.isEmpty() || found->aircraftId.isEmpty())) {
        return fail("Departure, arrival and aircraft must be assigned before the mission can be signed.");
    }

    Mission updated = *found;
    updated.status = to;
    const QString err = applySignOffRules(updated, found->status);
    if (!err.isEmpty()) return fail(err);

    return persistMission(std::move(updated),
                          QString("MISSION %1 STATUS %2 -> %3.")
                              .arg(found->missionCode, toString(found->status).toUpper(), toString(to).toUpper()));
}

std::optional<Mission> DispatchController::recordPostFlight(
    const QString& missionId,
    const PostFlightRecord& record,
    QString* errorOut
) {
    auto fail = [errorOut](const QString& e) -> std::optional<Mission> {
        if (errorOut) *errorOut = e;
        return std::nullopt;
    };
    const auto found = findMission(missionId);
    if (!found) return fail("Mission not found.");
    if (found->status != MissionStatus::Released && found->status != MissionStatus::InFlight &&
        found->status != MissionStatus::Completed) {
        return fail("Only a released, in-flight or completed mission can have post-flight records.");
    }
    const QStringList problems = validatePostFlight(record);
    if (!problems.isEmpty()) return fail(problems.join("\n"));

    Mission updated = *found;
    updated.postFlight = record;
    updated.postFlight.recorded = true;
    updated.status = MissionStatus::Completed;
    updated.signedFingerprint = dispatchFingerprint(updated);

    if (found->status != MissionStatus::Completed) saveTrackOf(missionId); // not when an old record is corrected
    const auto block = blockMinutes(record);
    const auto saved = persistMission(std::move(updated),
                                      QString("FLIGHT %1 COMPLETED: BLOCK %2, FUEL USED %3 LB.")
                                          .arg(found->missionCode, block ? formatDuration(*block) : QString("--"))
                                          .arg(fuelUsedLbs(record)));
    if (missionId == m_trackedMissionId) {
        clearWatchForMissionEnd();
        saveLiveFlight(); // it is in the logbook now
        syncPluginLinkState();
        syncPluginMissionList();
        emit weatherWatchUpdated();
    }
    return saved;
}

// ---- Weather ----------------------------------------------------------------------------------

bool DispatchController::xplaneWeatherTimeKnown() const {
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    return isXPlaneConnected() && st.weatherSource >= 0 && st.weatherTimeSourceKnown && st.simZuluSec >= 0.0 &&
           st.simLocalSec >= 0.0 && st.simLocalDayOfYear >= 0;
}

void DispatchController::fetchWeather(const QString& missionId) {
    if (!findMission(missionId)) return;
    if (xplaneWeatherTimeKnown()) return fetchWeatherNow(missionId);
    if (!m_weatherWaiting.contains(missionId)) m_weatherWaiting << missionId;
    if (m_weatherWait->isActive()) return;
    emit statusMessage("FETCHING WEATHER: LOOKING FOR X-PLANE ...");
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

void DispatchController::fetchWeatherNow(const QString& missionId) {
    const auto m = findMission(missionId);
    if (!m) return;
    QStringList icaos;
    for (const QString& id : {m->departureAirportId, m->arrivalAirportId, m->alternateAirportId}) {
        if (const Airport* a = findAirport(id)) icaos << a->icao;
    }
    if (icaos.isEmpty()) {
        emit weatherFailed(missionId, "The mission has no airports to fetch weather for.");
        return;
    }
    if (isXPlaneConnected()) return fetchWeatherFromXPlane(*m, icaos, resolveXPlaneRouteWeather(m->id));
    // X-Plane not answering (not started, or no flight loaded): its weather files for the departure time
    if (const QDateTime etd = parseUtcDateTime(m->departureDateTimeUtc); etd.isValid()) {
        const XPlaneRouteWeatherReport files = m_xplaneWxReader.resolveRouteAndVicinityWeather(
            m_store->data().settings.xplaneFolder, &*m, m_store->data().airports, nullptr, false, etd);
        const bool hasOne = std::any_of(files.stations.cbegin(), files.stations.cend(), [&](const RouteWeatherStation& s) {
            return s.fromXPlaneRealWeather && icaos.contains(s.icao, Qt::CaseInsensitive);
        });
        if (!files.metarFilePath.isEmpty() && hasOne) return fetchWeatherFromXPlane(*m, icaos, files);
    }
    emit statusMessage("FETCHING METAR/TAF FOR " + icaos.join(", ") + " ...");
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
            ". After a change of time X-Plane needs a minute to download the reports; then fetch again.";
        emit statusMessage("WEATHER FETCH FAILED: " + error);
        emit weatherFailed(mission.id, error);
        return;
    }

    // X-Plane has no TAFs, and the ones online are for the real time
    constexpr qint64 kTafWindowSec = 3600;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QDateTime weatherTime = report.reportsUtc.isValid() ? report.reportsUtc : xplaneWeatherTimeUtc();
    if (!report.simulatorOwnWeather && std::abs(weatherTime.secsTo(now)) <= kTafWindowSec) {
        emit statusMessage("FETCHING TAF FOR " + icaos.join(", ") + " ...");
        m_weather->fetchTafs(mission.id, icaos, metars, report.sourceDescription);
        return;
    }
    WeatherBriefing briefing = buildWeatherBriefing(icaos, metars, {}, now);
    briefing.source = report.sourceDescription;
    QStringList notes{"No TAF: the simulator does not use the current weather"};
    if (!isXPlaneConnected()) notes.prepend("X-Plane did not answer: from its weather files for the departure time");
    for (const StationWeather& s : std::as_const(briefing.stations)) {
        if (!s.metarRaw.isEmpty()) continue;
        const QString nearest = nearestReport(report, s.icao);
        notes << "no report in X-Plane for " + s.icao + (nearest.isEmpty() ? QString() : " (nearest: " + nearest + ")");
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
    emit statusMessage(QString("WEATHER UPDATED FOR %1 AT %2 (%3 STATION%4%5).%6")
                           .arg(m.missionCode, formatUtcTimeOnly(parseUtcDateTime(briefing.fetchedAtUtc)))
                           .arg(briefing.stations.size())
                           .arg(briefing.stations.size() == 1 ? "" : "S")
                           .arg(briefing.source.isEmpty() ? QString() : ", " + briefing.source.toUpper())
                           .arg(note.isEmpty() ? QString() : " " + note.toUpper()));
    emit weatherUpdated(missionId, note);
}

// ---- Little Navmap ----------------------------------------------------------------------------

Airport DispatchController::airportFromLnmWaypoint(const RouteWaypoint& wp, const QString& importedFrom) {
    Airport created;
    created.icao = wp.ident.trimmed().toUpper();
    created.name = wp.name.isEmpty() ? (created.icao + " Airport") : wp.name;
    created.city = created.icao;
    created.country = QString("Imported (%1)").arg(importedFrom == "Little Navmap" ? "LNM" : importedFrom);
    created.latitude = wp.latitude;
    created.longitude = wp.longitude;
    // For airport waypoints LNM stores the field elevation; 0 ft is a valid elevation.
    created.elevationFt = wp.altitudeFt;
    created.notes = QString("Auto-created from a %1 flight plan.").arg(importedFrom);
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
    emit statusMessage("FETCHING THE SIMBRIEF FLIGHT PLAN...");
    m_simBrief->fetch(pilot, [this](const std::optional<SimBriefPlan>& plan, const QString& error) {
        if (plan) {
            emit statusMessage("SIMBRIEF FLIGHT PLAN RECEIVED.");
            emit simBriefReady(*plan);
        } else {
            emit statusMessage("SIMBRIEF IMPORT FAILED.");
            emit simBriefFailed(error);
        }
    });
}

QUrl DispatchController::simBriefDispatchUrlFor(const QString& missionId, QString* error) const {
    const auto m = findMission(missionId);
    if (!m) {
        if (error) *error = "No mission selected.";
        return {};
    }
    const MissionMetrics* met = metricsFor(m->id);
    MissionMetrics computed;
    if (!met) {
        computed = computeMetrics(*m);
        met = &computed;
    }
    const SimBriefRequest request = simBriefRequestFor(*m, findAirport(m->departureAirportId), findAirport(m->arrivalAirportId),
                                                       findAirport(m->alternateAirportId), findAircraft(m->aircraftId), met);
    return simBriefDispatchUrl(request, error);
}

QString DispatchController::defaultSimBriefPilot() const {
    QString pilot;
    for (const CrewMember& c : data().crew) {
        if (!c.simbriefId.isEmpty() && (pilot.isEmpty() || c.name == data().defaultCaptain)) pilot = c.simbriefId;
    }
    return pilot;
}

void DispatchController::fetchSimBriefPlanForMission(const QString& missionId, const QString& pilot) {
    emit statusMessage("FETCHING THE SIMBRIEF FLIGHT PLAN...");
    m_simBrief->fetch(pilot, [this, missionId](const std::optional<SimBriefPlan>& plan, const QString& error) {
        QString why = error;
        QStringList warnings;
        if (plan && applySimBriefPlanToMission(missionId, *plan, &why, &warnings)) {
            emit simBriefApplied(missionId, warnings);
            return;
        }
        emit statusMessage("SIMBRIEF PLAN NOT TAKEN.");
        emit simBriefFailed(why);
    });
}

std::optional<Mission> DispatchController::applySimBriefPlanToMission(const QString& missionId, const SimBriefPlan& plan,
                                                                      QString* errorOut, QStringList* warnings) {
    const auto found = findMission(missionId);
    if (!found) {
        if (errorOut) *errorOut = "Mission not found.";
        return std::nullopt;
    }
    const auto icao = [this](const QString& id) {
        const Airport* a = findAirport(id);
        return a ? a->icao.toUpper() : QString("----");
    };
    const QString planDep = plan.plan.departureAirport ? plan.plan.departureAirport->ident.toUpper() : QString();
    const QString planArr = plan.plan.destinationAirport ? plan.plan.destinationAirport->ident.toUpper() : QString();
    const QString misDep = icao(found->departureAirportId), misArr = icao(found->arrivalAirportId);
    if (planDep != misDep || planArr != misArr) {
        if (errorOut) {
            *errorOut = QString("Your latest SimBrief plan is %1 to %2, but mission %3 is %4 to %5.\n"
                                "Generate the plan for this mission in SimBrief first.")
                            .arg(planDep, planArr, found->missionCode, misDep, misArr);
        }
        return std::nullopt;
    }

    Mission target = *found;
    QStringList notes;
    const QString oldDate = found->departureDateTimeUtc.left(10);
    if (!plan.departureTimeUtc.isEmpty()) {
        if (!oldDate.isEmpty() && plan.departureTimeUtc.left(10) != oldDate) {
            notes << QString("The departure date changes from %1 to %2.").arg(oldDate, plan.departureTimeUtc.left(10));
        }
        target.departureDateTimeUtc = plan.departureTimeUtc;
    }
    if (const Aircraft* ac = findAircraft(found->aircraftId)) {
        const auto plain = [](QString reg) { return reg.remove('-').toUpper(); };
        if (!plan.aircraftReg.isEmpty() && plain(plan.aircraftReg) != plain(ac->tailNumber)) {
            notes << QString("SimBrief planned %1, the mission flies %2.").arg(plan.aircraftReg, ac->tailNumber);
        } else if (!plan.aircraftIcaoType.isEmpty() && plan.aircraftIcaoType.compare(ac->icaoType, Qt::CaseInsensitive) != 0) {
            notes << QString("SimBrief planned a %1, the mission flies a %2.").arg(plan.aircraftIcaoType, ac->icaoType);
        }
    }
    target.proposedRoute = plan.plan.route;
    if (!plan.plan.route.departureRunway.isEmpty()) target.departureRunway = normalizeRunwayIdent(plan.plan.route.departureRunway);
    if (!plan.plan.route.destinationRunway.isEmpty()) target.arrivalRunway = normalizeRunwayIdent(plan.plan.route.destinationRunway);
    if (const QString altId = ensureAirportFromWaypoint(plan.plan.alternateAirport); !altId.isEmpty()) target.alternateAirportId = altId;
    // The figures of the last SimBrief plan replace those of an earlier one.
    QStringList lines = target.operationalNotes.split('\n');
    lines.removeIf([](const QString& l) { return l.startsWith("SIMBRIEF"); });
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    lines << plan.summary();
    target.operationalNotes = lines.join('\n').trimmed();

    const auto saved = saveMission(std::move(target), errorOut);
    if (saved) {
        emit statusMessage(QString("SIMBRIEF PLAN TAKEN INTO MISSION %1 (%2 NM).").arg(saved->missionCode).arg(plan.plan.route.routeDistanceNm));
        if (warnings) *warnings = notes;
    }
    return saved;
}

PlanDraft DispatchController::buildDraftMissionFromSimBrief(const SimBriefPlan& plan) {
    PlanDraft draft = draftFromPlan(plan.plan, "SimBrief");
    Mission& m = draft.mission;
    if (!plan.departureTimeUtc.isEmpty()) m.departureDateTimeUtc = plan.departureTimeUtc;
    m.operationalNotes = plan.summary(); // to compare with the plan of this program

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
    m.title = QString("%1 to %2 (%3)")
                  .arg(parsed->route.departureIdent, parsed->route.destinationIdent, parsed->route.flightRules);
    m.status = MissionStatus::Draft;
    m.flightType = "Charter";
    m.departureAirportId = resolve(parsed->departureAirport);
    m.arrivalAirportId = resolve(parsed->destinationAirport);
    m.alternateAirportId = resolve(parsed->alternateAirport);
    m.departureDateTimeUtc = QDateTime::currentDateTimeUtc().addDays(1).toString("yyyy-MM-ddTHH:mm");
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
        if (errorOut) *errorOut = "Mission not found.";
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
        emit statusMessage(QString("ATTACHED LNM ROUTE (%1 NM) TO MISSION %2.")
                               .arg(parsed->route.routeDistanceNm)
                               .arg(saved->missionCode));
    }
    return saved;
}

// ---- Airports & runways ----------------------------------------------------------------------

QString DispatchController::runwayCachePath() const {
    return QFileInfo(m_store->storageLocation()).absolutePath() + "/ourairports-runways.csv";
}

bool DispatchController::hasRunwayCache() const {
    return QFile::exists(runwayCachePath());
}

void DispatchController::fillRunwaysFromCache(QList<Airport*> airports) const {
    QSet<QString> idents;
    for (const Airport* a : airports) {
        if (a && a->runways.isEmpty() && !a->icao.isEmpty()) idents.insert(a->icao.toUpper());
    }
    if (idents.isEmpty() || !hasRunwayCache()) return;
    QFile f(runwayCachePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    const auto parsed = parseOurAirportsRunways(f.readAll(), idents);
    for (Airport* a : airports) {
        if (a && a->runways.isEmpty()) a->runways = parsed.value(a->icao.toUpper());
    }
}

std::optional<Airport> DispatchController::saveAirport(Airport airport, QString* errorOut) {
    airport.icao = airport.icao.trimmed().toUpper();
    if (const Airport* clash = findAirportByIcao(airport.icao); clash && clash->id != airport.id) {
        if (errorOut) *errorOut = QString("%1 is already in the directory (%2).").arg(airport.icao, clash->name);
        return std::nullopt;
    }
    const bool isNew = airport.id.isEmpty();
    fillRunwaysFromCache({&airport}); // no-op when the airport has runways
    const Airport* old = findAirport(airport.id);
    RecordChange<Airport> change{old ? std::optional(*old) : std::nullopt, std::nullopt};
    checkStore(m_store->saveAirport(airport));
    change.after = airport;
    m_history.add({(isNew ? "Add " : "Edit ") + airport.icao, change});
    syncModels();
    emit statusMessage(QString("%1 AIRPORT %2%3%4.")
                           .arg(isNew ? "ADDED" : "UPDATED", airport.icao,
                                airport.city.isEmpty() ? QString{} : " (" + airport.city + ")",
                                airport.runways.isEmpty() ? QString{}
                                                          : QString(", %1 RUNWAY(S)").arg(airport.runways.size())));
    downloadMissingRunways();
    fillMissingStands();
    return airport;
}

DeleteResult DispatchController::deleteAirport(const QString& airportId) {
    QString label;
    RecordChange<Airport> change;
    if (const Airport* a = findAirport(airportId)) {
        label = a->icao + " (" + a->name + ")";
        change.before = *a;
    }
    const DeleteResult res = m_store->deleteAirport(airportId);
    if (!res.ok && res.error.startsWith("Cannot delete")) {
        emit statusMessage("DELETE BLOCKED: " + res.error);
        return res;
    }
    checkStore(res);
    if (change.before) m_history.add({"Delete " + change.before->icao, change});
    syncModels();
    emit statusMessage("DELETED AIRPORT " + label + ".");
    return {};
}

AirportImportResult DispatchController::importAirportsFromApi(const QList<Airport>& incomingList) {
    AirportImportResult result;
    QList<Airport> batch;
    for (Airport incoming : incomingList) {
        incoming.icao = incoming.icao.trimmed().toUpper();
        if (incoming.icao.isEmpty()) continue;
        bool duplicateInBatch = false;
        for (const auto& b : batch) duplicateInBatch |= (b.icao == incoming.icao);
        if (duplicateInBatch) continue;

        if (const Airport* existing = findAirportByIcao(incoming.icao)) {
            incoming.id = existing->id;
            if (existing->longestRunwayFt.has_value()) incoming.longestRunwayFt = existing->longestRunwayFt;
            if (!existing->runways.isEmpty()) incoming.runways = existing->runways;
            if (!existing->parkingSpots.isEmpty()) incoming.parkingSpots = existing->parkingSpots;
            if (!existing->fboName.isEmpty()) incoming.fboName = existing->fboName;
            if (!existing->notes.isEmpty()) incoming.notes = existing->notes;
            if (!existing->city.isEmpty()) incoming.city = existing->city;
            if (!incoming.elevationFt.has_value()) incoming.elevationFt = existing->elevationFt;
            ++result.updated;
        } else {
            incoming.id.clear();
            ++result.added;
        }
        batch.append(incoming);
    }
    QList<Airport*> ptrs;
    for (auto& a : batch) ptrs << &a;
    fillRunwaysFromCache(ptrs);
    for (const auto& a : batch) result.withRunways += a.runways.isEmpty() ? 0 : 1;

    checkStore(m_store->saveAirports(batch));
    syncModels();
    emit statusMessage(QString("AIRPORTSAPI IMPORT COMPLETE: %1 ADDED, %2 UPDATED%3.")
                           .arg(result.added)
                           .arg(result.updated)
                           .arg(hasRunwayCache() ? QString(", %1 WITH RUNWAY DATA").arg(result.withRunways)
                                                 : QString(" (NO RUNWAY DATABASE YET)")));
    downloadMissingRunways();
    fillMissingStands();
    return result;
}

void DispatchController::downloadRunwayDatabase() {
    emit statusMessage("DOWNLOADING OURAIRPORTS RUNWAY DATABASE ...");
    m_runwayDownloadIsAutomatic = false;
    m_runwayClient->download();
}

QList<ParkingSpot> DispatchController::loadXPlaneParkingSpotsForIcao(const QString& icao, QString* errorOut) const {
    const QString code = icao.trimmed().toUpper();
    if (code.isEmpty()) return {};
    const auto found = loadXPlaneParkingSpots(m_store->data().settings.xplaneFolder, {code}, errorOut);
    return found.value(code);
}

ParkingImportResult DispatchController::importXPlaneParkingSpots(const QString& singleAirportId) {
    ParkingImportResult res;
    QSet<QString> icaos;
    QList<Airport> targets;
    for (const Airport& a : m_store->data().airports) {
        if (!singleAirportId.isEmpty() && a.id != singleAirportId) continue;
        const QString code = a.icao.trimmed().toUpper();
        if (code.isEmpty()) continue;
        icaos.insert(code);
        targets.append(a);
    }
    if (targets.isEmpty()) {
        res.error = "No matching airports in directory.";
        return res;
    }

    QString err;
    const auto found = loadXPlaneParkingSpots(m_store->data().settings.xplaneFolder, icaos, &err);
    if (!err.isEmpty() && found.isEmpty()) {
        res.error = err;
        return res;
    }

    QList<Airport> updated;
    for (Airport& a : targets) {
        const QString code = a.icao.trimmed().toUpper();
        const auto it = found.constFind(code);
        if (it != found.constEnd() && !it.value().isEmpty()) {
            a.parkingSpots = it.value();
            updated.append(a);
            ++res.airportsUpdated;
            res.spots += it.value().size();
        } else {
            res.notFound.append(code);
        }
    }

    if (!updated.isEmpty()) {
        checkStore(m_store->saveAirports(updated));
        syncModels();
    }
    res.ok = true;
    emit statusMessage(QString("X-PLANE PARKING IMPORT: %1 STANDS ACROSS %2 AIRPORT(S).")
                           .arg(res.spots)
                           .arg(res.airportsUpdated));
    return res;
}

void DispatchController::enableAutomaticRunways(const QUrl& source) {
    if (!source.isEmpty()) m_runwayClient->setSource(source);
    m_autoRunways = true;
    fillMissingRunways();
}

void DispatchController::fillMissingRunways() {
    if (!m_autoRunways || isReadOnly()) return;
    QList<Airport> missing;
    for (const auto& a : m_store->data().airports) {
        if (a.runways.isEmpty()) missing.append(a);
    }
    if (missing.isEmpty()) return;

    QList<Airport*> ptrs;
    for (auto& a : missing) ptrs << &a;
    fillRunwaysFromCache(ptrs);
    missing.removeIf([](const Airport& a) { return a.runways.isEmpty(); });
    if (!missing.isEmpty()) {
        checkStore(m_store->saveAirports(missing));
        syncModels();
        emit statusMessage(QString("RUNWAYS ADDED TO %1 AIRPORT(S).").arg(missing.size()));
    }
    downloadMissingRunways();
}

void DispatchController::enableAutomaticStands() {
    m_autoStands = true;
    fillMissingStands();
}

void DispatchController::fillMissingStands() {
    // Airports added while a search runs are looked up when it ends.
    if (!m_autoStands || isReadOnly() || m_standsThread) return;
    QSet<QString> icaos;
    for (const Airport& a : m_store->data().airports) {
        const QString code = a.icao.trimmed().toUpper();
        if (a.parkingSpots.isEmpty() && !code.isEmpty() && !m_withoutStands.contains(code)) icaos.insert(code);
    }
    if (icaos.isEmpty()) return;

    struct Loaded {
        QHash<QString, QList<ParkingSpot>> found;
        QString error;
    };
    const auto loaded = std::make_shared<Loaded>();
    const QString folder = m_store->data().settings.xplaneFolder;
    m_standsThread = QThread::create([loaded, folder, icaos]() {
        loaded->found = loadXPlaneParkingSpots(folder, icaos, &loaded->error);
    });
    connect(m_standsThread, &QThread::finished, this, [this, loaded, folder, icaos]() {
        m_standsThread->deleteLater();
        m_standsThread = nullptr;
        applyLoadedStands(folder, icaos, loaded->found, loaded->error);
    });
    m_standsThread->start(QThread::LowPriority);
}

void DispatchController::applyLoadedStands(const QString& folder, const QSet<QString>& icaos,
                                           const QHash<QString, QList<ParkingSpot>>& found, const QString& error) {
    if (folder != m_store->data().settings.xplaneFolder) return fillMissingStands(); // from the wrong X-Plane
    if (!error.isEmpty()) {
        emit statusMessage("PARKING STANDS NOT ADDED: " + error); // tried again with the next airport
        return;
    }
    for (const QString& code : icaos) {
        if (!found.contains(code)) m_withoutStands.insert(code);
    }
    // The directory as it is now: an airport may have been edited or deleted in the meantime
    QList<Airport> changed;
    int stands = 0;
    for (Airport a : m_store->data().airports) {
        const auto it = found.constFind(a.icao.trimmed().toUpper());
        if (it == found.constEnd() || !a.parkingSpots.isEmpty()) continue;
        a.parkingSpots = *it;
        stands += static_cast<int>(it->size());
        changed.append(a);
    }
    if (!changed.isEmpty()) {
        checkStore(m_store->saveAirports(changed));
        syncModels();
        emit statusMessage(QString("%1 PARKING STANDS ADDED TO %2 AIRPORT(S) FROM X-PLANE.").arg(stands).arg(changed.size()));
    }
    fillMissingStands();
}

void DispatchController::downloadMissingRunways() {
    // A download already running covers every airport in the directory when it completes.
    if (!m_autoRunways || isReadOnly() || m_runwayClient->isBusy()) return;
    const auto& airports = m_store->data().airports;
    if (std::none_of(airports.begin(), airports.end(), [](const Airport& a) { return a.runways.isEmpty(); })) return;

    // Private strips are never listed: ask again only once the cached list has aged.
    constexpr int kRunwayCacheMaxAgeDays = 30;
    const QFileInfo cache(runwayCachePath());
    if (cache.exists() && cache.lastModified().daysTo(QDateTime::currentDateTime()) < kRunwayCacheMaxAgeDays) return;

    emit statusMessage("DOWNLOADING RUNWAYS FROM OURAIRPORTS IN THE BACKGROUND ...");
    m_runwayDownloadIsAutomatic = true;
    m_runwayClient->download();
}

RunwayImportResult DispatchController::importRunwayDatabase(const QByteArray& csv, bool updateCache, bool onlyMissing) {
    RunwayImportResult r;
    QSet<QString> idents;
    for (const auto& a : m_store->data().airports) {
        if (!onlyMissing || a.runways.isEmpty()) idents.insert(a.icao.toUpper());
    }

    QString parseError;
    const auto parsed = parseOurAirportsRunways(csv, idents, &parseError);
    if (!parseError.isEmpty()) {
        r.error = parseError;
        emit statusMessage("RUNWAY IMPORT FAILED: " + parseError);
        return r;
    }
    r.ok = true;

    if (updateCache) {
        QSaveFile cache(runwayCachePath());
        if (cache.open(QIODevice::WriteOnly)) {
            cache.write(csv);
            cache.commit();
        }
    }

    QList<Airport> changed;
    for (const auto& a : m_store->data().airports) {
        if (onlyMissing && !a.runways.isEmpty()) continue;
        const auto it = parsed.constFind(a.icao.toUpper());
        if (it == parsed.constEnd() || it->isEmpty()) {
            r.notFound << a.icao;
            continue;
        }
        Airport updated = a;
        updated.runways = *it;
        changed.append(updated);
        ++r.airportsUpdated;
        r.runways += it->size();
    }
    if (!changed.isEmpty()) checkStore(m_store->saveAirports(changed));
    syncModels();
    emit statusMessage(QString("RUNWAY DATABASE IMPORTED: %1 RUNWAYS AT %2 AIRPORTS%3.")
                           .arg(r.runways)
                           .arg(r.airportsUpdated)
                           .arg(r.notFound.isEmpty() ? QString{}
                                                     : QString(", NOT LISTED: %1").arg(r.notFound.join(" "))));
    return r;
}

// ---- Fleet & maintenance ---------------------------------------------------------------------

std::optional<Aircraft> DispatchController::saveAircraft(Aircraft aircraft, QString* errorOut) {
    aircraft.tailNumber = aircraft.tailNumber.trimmed().toUpper();
    if (aircraft.tailNumber.isEmpty()) {
        if (errorOut) *errorOut = "A tail number is required.";
        return std::nullopt;
    }
    for (const auto& other : data().aircraft) {
        if (other.id != aircraft.id && other.tailNumber.compare(aircraft.tailNumber, Qt::CaseInsensitive) == 0) {
            if (errorOut) *errorOut = QString("Tail number %1 is already registered (%2).").arg(aircraft.tailNumber, other.model);
            return std::nullopt;
        }
    }
    const bool isNew = aircraft.id.isEmpty();
    const Aircraft* old = findAircraft(aircraft.id);
    RecordChange<Aircraft> change{old ? std::optional(*old) : std::nullopt, std::nullopt};
    checkStore(m_store->saveAircraft(aircraft));
    change.after = aircraft;
    m_history.add({(isNew ? "Add " : "Edit ") + aircraft.tailNumber, change});
    syncModels();
    emit statusMessage((isNew ? "ADDED AIRCRAFT " : "UPDATED AIRCRAFT ") + aircraft.tailNumber + ".");
    return aircraft;
}

DeleteResult DispatchController::deleteAircraft(const QString& aircraftId) {
    QString label;
    RecordChange<Aircraft> change;
    if (const Aircraft* ac = findAircraft(aircraftId)) {
        label = ac->tailNumber + " (" + ac->model + ")";
        change.before = *ac;
    }
    const DeleteResult res = m_store->deleteAircraft(aircraftId);
    if (!res.ok && res.error.startsWith("Cannot delete")) {
        emit statusMessage("DELETE BLOCKED: " + res.error);
        return res;
    }
    checkStore(res);
    if (change.before) m_history.add({"Delete " + change.before->tailNumber, change});
    syncModels();
    emit statusMessage("DELETED AIRCRAFT " + label + ".");
    return {};
}

QList<MaintenanceStatus> DispatchController::maintenanceFor(const QString& aircraftId) const {
    const Aircraft* ac = findAircraft(aircraftId);
    return ac ? maintenanceStatuses(*ac, data().missions, today()) : QList<MaintenanceStatus>{};
}

AirframeTotals DispatchController::airframeTotalsFor(const QString& aircraftId) const {
    const Aircraft* ac = findAircraft(aircraftId);
    return ac ? airframeTotals(*ac, data().missions) : AirframeTotals{};
}

std::optional<Aircraft> DispatchController::markMaintenanceDone(
    const QString& aircraftId,
    const QString& itemId,
    QString* errorOut
) {
    const Aircraft* found = findAircraft(aircraftId);
    if (!found) {
        if (errorOut) *errorOut = "Aircraft not found.";
        return std::nullopt;
    }
    Aircraft ac = *found;
    const AirframeTotals totals = airframeTotals(ac, data().missions);
    for (auto& item : ac.maintenance) {
        if (item.id != itemId) continue;
        item.lastDoneHours = totals.hours;
        item.lastDoneCycles = totals.cycles;
        item.lastDoneDate = today().toString(Qt::ISODate);
        const auto saved = saveAircraft(ac, errorOut);
        if (saved) {
            emit statusMessage(QString("%1: %2 SIGNED OFF AT %3 H / %4 CYC.")
                                   .arg(ac.tailNumber, item.name.toUpper())
                                   .arg(totals.hours, 0, 'f', 1)
                                   .arg(totals.cycles));
        }
        return saved;
    }
    if (errorOut) *errorOut = "Maintenance item not found.";
    return std::nullopt;
}

QList<LogbookEntry> DispatchController::logbook() const {
    return buildLogbook(data());
}

// ---- Settings & backup ------------------------------------------------------------------------

bool DispatchController::saveSettings(const QString& defaultCaptain, const DispatchSettings& settings, QString* errorOut) {
    const StoreResult res = m_store->saveSettings(defaultCaptain, settings);
    syncModels();
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        checkStore(res);
        return false;
    }
    m_watchRunner->setXPlaneFolder(settings.xplaneFolder);
    emit statusMessage("SETTINGS SAVED.");
    m_withoutStands.clear(); // it may be another X-Plane now
    fillMissingStands();
    return true;
}

bool DispatchController::saveAirline(const QString& defaultCaptain, const DispatchSettings& settings,
                                     const QList<CrewMember>& crew, QString* errorOut) {
    StoreResult res = m_store->saveSettings(defaultCaptain, settings);
    if (res.ok) res = m_store->saveCrew(crew);
    syncModels();
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        checkStore(res);
        return false;
    }
    emit statusMessage("AIRLINE PROFILE SAVED.");
    return true;
}

void DispatchController::setDefaultCaptain(const QString& captainPic) {
    const QString trimmed = captainPic.trimmed();
    checkStore(m_store->saveSettings(trimmed, data().settings));
    syncModels();
    emit statusMessage(trimmed.isEmpty()
                           ? "DEFAULT CAPTAIN (PIC) CLEARED."
                           : "DEFAULT CAPTAIN (PIC) SET TO: " + trimmed);
}

bool DispatchController::exportBackup(const QString& filePath, QString* errorOut) {
    if (!m_store->exportBackupJson(filePath, errorOut)) return false;
    emit statusMessage("BACKUP SAVED TO: " + filePath);
    return true;
}

bool DispatchController::importBackup(const QString& filePath, QString* errorOut) {
    if (!m_store->importBackupJson(filePath, errorOut)) return false;
    m_history.clear();
    syncModels();
    emit statusMessage("RESTORED BACKUP FROM: " + filePath + " (PREVIOUS DATA SAVED IN BACKUPS FOLDER).");
    fillMissingRunways();
    fillMissingStands();
    return true;
}

// ---- Undo and redo ----------------------------------------------------------------------------

QString DispatchController::restore(const RecordChange<Mission>& change, bool undo) {
    const auto& wanted = undo ? change.before : change.after;
    const QString id = (change.before ? change.before : change.after)->id;
    if (!wanted) return m_store->deleteMission(id).error;
    Mission m = *wanted;
    m.id = id;
    if (isMissionCodeTaken(m.missionCode, id)) return QString("another mission has the code %1 now.").arg(m.missionCode);
    for (const QString& airport : {m.departureAirportId, m.arrivalAirportId, m.alternateAirportId}) {
        if (!airport.isEmpty() && !findAirport(airport)) return "one of its airports was deleted.";
    }
    if (!m.aircraftId.isEmpty() && !findAircraft(m.aircraftId)) return "its aircraft was deleted.";
    // Weather fetched since then is still good for the same route.
    if (const auto now = findMission(id); now && routeKeyOf(*now) == routeKeyOf(m) && now->alternateAirportId == m.alternateAirportId) m.weather = now->weather;
    const StoreResult res = m_store->saveMission(m);
    if (res.ok) emit missionSaved(id);
    return res.error;
}

QString DispatchController::restore(const RecordChange<Aircraft>& change, bool undo) {
    const auto& wanted = undo ? change.before : change.after;
    if (!wanted) return m_store->deleteAircraft((undo ? change.after : change.before)->id).error;
    for (const Aircraft& other : data().aircraft) {
        if (other.id != wanted->id && other.tailNumber.compare(wanted->tailNumber, Qt::CaseInsensitive) == 0) return "another aircraft has its tail number now.";
    }
    Aircraft a = *wanted;
    return m_store->saveAircraft(a).error;
}

QString DispatchController::restore(const RecordChange<Airport>& change, bool undo) {
    const auto& wanted = undo ? change.before : change.after;
    if (!wanted) return m_store->deleteAirport((undo ? change.after : change.before)->id).error;
    if (const Airport* other = findAirportByIcao(wanted->icao); other && other->id != wanted->id) return "another airport has its ICAO code now.";
    Airport a = *wanted;
    return m_store->saveAirport(a).error;
}

bool DispatchController::reverse(bool undo) {
    auto change = m_history.take(undo);
    if (!change) return false;
    const QString text = change->text;
    const QString error = std::visit([&](const auto& what) { return restore(what, undo); }, change->what);
    if (error.isEmpty()) m_history.keep(std::move(*change), undo);
    syncModels();
    fillMissingStands(); // an airport may be back as it was before its stands were read
    const QString label = undo ? "UNDO" : "REDO";
    emit statusMessage(error.isEmpty() ? QString("%1: %2.").arg(label, text.toUpper()) : QString("%1 NOT POSSIBLE (%2): %3").arg(label, text.toUpper(), error));
    return error.isEmpty();
}

// ---- X-Plane Live Flight Tracking & Simulator Weather -----------------------------------------

QString DispatchController::chooseDefaultTrackedMissionId() const {
    const auto& missions = m_store->data().missions;
    for (MissionStatus preferred : {MissionStatus::InFlight, MissionStatus::Released,
                                    MissionStatus::Briefed, MissionStatus::Scheduled, MissionStatus::Draft}) {
        for (const auto& m : missions) {
            if (m.status == preferred) return m.id;
        }
    }
    return missions.isEmpty() ? QString{} : missions.first().id;
}

void DispatchController::connectXPlane() {
    if (m_trackedMissionId.isEmpty() || !findMission(m_trackedMissionId).has_value()) {
        m_trackedMissionId = chooseDefaultTrackedMissionId();
        m_flightMilestones.missionId = m_trackedMissionId;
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
    m_flightTrack.clear();
    m_flightMilestones = LiveFlightMilestones{};
    m_flightMilestones.missionId = missionId;
    m_watchState.missionId = missionId;
    m_prevXPlaneState.reset();
    saveLiveFlight();
    syncPluginLinkState();
    syncPluginMissionList();
    emit xplaneTrackingUpdated();
    emit weatherWatchUpdated();
}

void DispatchController::clearFlightTrackAndMilestones() {
    clearWatchForMissionEnd();
    m_flightTrack.clear();
    m_flightMilestones = LiveFlightMilestones{};
    m_flightMilestones.missionId = m_trackedMissionId;
    m_watchState.missionId = m_trackedMissionId;
    m_prevXPlaneState.reset();
    saveLiveFlight();
    syncPluginLinkState();
    m_xplane->clearRadarCells();
    emit xplaneTrackingUpdated();
    emit weatherWatchUpdated();
}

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

void DispatchController::saveTrackOf(const QString& missionId) {
    const QString path = trackFilePath(missionId);
    if (path.isEmpty() || isReadOnly() || missionId != m_trackedMissionId || !m_flightMilestones.airborneSeen) return;
    // The map keeps the whole session; this flight starts when the aircraft leaves its stand.
    const QDateTime offBlock = parseUtcDateTime(m_flightMilestones.offBlockUtc);
    const qint64 start = offBlock.isValid() ? offBlock.toSecsSinceEpoch() - 60 : 0;
    QList<TrackPoint> flight;
    for (const TrackPoint& p : std::as_const(m_flightTrack)) {
        if (p.epochSec >= start) flight << p;
    }
    QString error;
    if (flight.size() >= 2 && !saveTrackFile(path, flight, &error)) emit statusMessage("FLOWN TRACK NOT SAVED: " + error);
}

QString DispatchController::liveRecordingPath() const {
    return QFileInfo(m_store->storageLocation()).absolutePath() + "/live-flight.json";
}

void DispatchController::saveLiveFlight() {
    if (isReadOnly()) return; // it belongs to the copy of the program that has the data file
    const auto mission = findMission(m_trackedMissionId);
    const bool hasWatchAlerts = std::any_of(m_watchState.alerts.cbegin(), m_watchState.alerts.cend(),
                                            [](const WatchAlert& a) { return a.lifecycle != WatchAlertLifecycle::Candidate; });
    if (!mission || !isActiveStatus(mission->status) || (!m_flightMilestones.hasAnyMilestone() && !hasWatchAlerts)) {
        QFile::remove(liveRecordingPath());
        m_savedMilestones = {};
        return;
    }
    m_savedMilestones = m_flightMilestones;
    m_liveSavedUtc = QDateTime::currentDateTimeUtc();
    QString error;
    if (!saveLiveRecording(liveRecordingPath(), {m_flightMilestones, m_flightTrack, m_liveSavedUtc, m_watchState}, &error)) {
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
    const Airport* dep = findAirport(mission->departureAirportId);
    m_trackedMissionId = ms.missionId;
    m_flightMilestones = m_savedMilestones = ms;
    // Never restore a ground/pre-takeoff path across restarts; sanitize any teleport jumps on airborne tracks.
    m_flightTrack = ms.airborneSeen ? sanitizeFlightTrack(recording->track, dep, true) : QList<TrackPoint>{};
    m_liveSavedUtc = recording->savedUtc;
    if (recording->weatherWatch.missionId == ms.missionId) {
        m_watchState = recording->weatherWatch;
        syncPluginLinkState();
    }
    const QString text = QString("FLIGHT RECORDING OF %1 RESTORED (OFF BLOCK %2).")
                             .arg(mission->missionCode, formatUtcDateTime(ms.offBlockUtc));
    QTimer::singleShot(0, this, [this, text]() { emit statusMessage(text); }); // when the window is there
}

RouteProgress DispatchController::currentRouteProgress() const {
    const auto m = findMission(m_trackedMissionId);
    const Airport* dep = m ? findAirport(m->departureAirportId) : nullptr;
    const Airport* arr = m ? findAirport(m->arrivalAirportId) : nullptr;
    const Aircraft* own = m ? findAircraft(m->aircraftId) : nullptr;
    const std::optional<Aircraft> ac = effectiveAircraft(own, performanceTablesFor(own));
    return computeRouteProgress(m_xplane->aircraftState(), m ? &(*m) : nullptr, dep, arr, ac ? &*ac : nullptr);
}

MissionEndCheck DispatchController::currentMissionEndCheck() const {
    const auto m = findMission(m_trackedMissionId);
    if (!m) return {};
    const Airport* arr = findAirport(m->arrivalAirportId);
    return evaluateMissionEnd(*m, arr, m_flightMilestones, m_xplane->aircraftState());
}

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

WeatherFieldPtr DispatchController::xplaneWeatherField(WeatherLayer layer, int level) const {
    return m_xplaneForecastReader.loadField(
        XPlaneWeatherReader::detectXPlaneFolder(m_store->data().settings.xplaneFolder), xplaneWeatherTimeUtc(), layer, level);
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
    const WeatherForecastPtr forecast = xplaneForecast();
    if (!forecast || nodes.size() < 2) return {};
    // Some 50 fields are read for it, so the last one is kept.
    const QString key = routeKeyOf(mission) + forecast->validUtc.toString(Qt::ISODate);
    if (key != m_sectionKey) {
        m_section = buildRouteCrossSection(nodes, [this](WeatherLayer layer, int level) { return xplaneWeatherField(layer, level); });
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
    if (const WeatherForecastPtr forecast = xplaneForecast()) {
        v.validUtc = forecast->validUtc;
        constexpr qint64 kReachSec = 3 * 3600; // as long as a forecast file counts elsewhere
        const QDateTime departure = parseUtcDateTime(mission.departureDateTimeUtc);
        if (departure.isValid() && (v.validUtc < departure.addSecs(-kReachSec) ||
                                    v.validUtc > departure.addSecs(metrics.estimatedMinutes * 60 + kReachSec))) {
            v.note = "NOT FOR THE TIME OF THIS FLIGHT, DEPARTURE " + formatUtcDateTime(mission.departureDateTimeUtc);
        }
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
    return findSignificantWeather(chartAreaWithMargins(area), cruiseFt, nodes, [this](WeatherLayer layer, int level) {
        return xplaneWeatherField(layer, level);
    });
}

WeatherForecastPtr DispatchController::xplaneForecast(QString* note) const {
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    constexpr int kRealWeather = 1;
    const bool ownWeather = isXPlaneConnected() && st.weatherSource >= 0 && st.weatherSource != kRealWeather;
    WeatherForecastPtr forecast = m_xplaneForecastReader.load(
        XPlaneWeatherReader::detectXPlaneFolder(m_store->data().settings.xplaneFolder), xplaneWeatherTimeUtc());
    if (note) *note = !forecast ? "NO X-PLANE FILE FOR THIS TIME" : ownWeather ? "NOT USED BY THE SIM: REAL WEATHER IS OFF" : "";
    return forecast;
}

void DispatchController::onXPlaneStateUpdated(const XPlaneAircraftState& state) {
    if (!state.valid) return;

    const QDateTime nowUtc = state.receivedAtUtc.isValid() ? state.receivedAtUtc : QDateTime::currentDateTimeUtc();
    const bool prevAirborne = m_flightMilestones.airborneSeen;
    const bool watchModeChanged = !m_prevXPlaneState.has_value() ||
                                  m_prevXPlaneState->simPaused != state.simPaused ||
                                  m_prevXPlaneState->weatherSource != state.weatherSource ||
                                  m_prevXPlaneState->onGround != state.onGround;

    const auto trackedMission = findMission(m_trackedMissionId);
    const Airport* dep = trackedMission ? findAirport(trackedMission->departureAirportId) : nullptr;
    const bool depHasCoords = dep && (std::abs(dep->latitude) > 1e-5 || std::abs(dep->longitude) > 1e-5);

    // If the simulator teleports across airports/locations (or abruptly resets from airborne to a ramp > 2 NM away),
    // discard the stale pre-teleport track & milestones.
    const bool airborneGroundTeleport = m_prevXPlaneState.has_value() && m_prevXPlaneState->valid &&
                                        !m_prevXPlaneState->onGround && state.onGround &&
                                        geo::greatCircleNm(m_prevXPlaneState->latitude, m_prevXPlaneState->longitude,
                                                           state.latitude, state.longitude) > 2.0;
    if (airborneGroundTeleport ||
        (!m_flightTrack.isEmpty() &&
         isTrackTeleportJump(m_flightTrack.last(), state.latitude, state.longitude, nowUtc.toSecsSinceEpoch()))) {
        m_flightTrack.clear();
        m_flightMilestones = LiveFlightMilestones{};
        m_flightMilestones.missionId = m_trackedMissionId;
        m_prevXPlaneState.reset();
        saveLiveFlight();
    }

    // Do not record any path or departure milestones while parked/taxiing at an unrelated airport before start.
    // If tracking begins while already airborne, record immediately.
    const bool atWrongAirportBeforeStart = state.onGround &&
                                           depHasCoords &&
                                           m_flightTrack.isEmpty() &&
                                           !m_flightMilestones.airborneSeen &&
                                           (geo::greatCircleNm(state.latitude, state.longitude, dep->latitude, dep->longitude) >
                                            kDepartureTrackRadiusNm);

    if (atWrongAirportBeforeStart) {
        m_prevXPlaneState = state;
    } else {
        updateFlightMilestones(m_flightMilestones, m_prevXPlaneState, state, nowUtc);
        m_prevXPlaneState = state;

        // Record breadcrumb trail when moved >= 0.15 NM or every 15s while moving
        bool shouldSample = m_flightTrack.isEmpty();
        if (!shouldSample) {
            const TrackPoint& last = m_flightTrack.last();
            const double movedNm = geo::greatCircleNm(last.latitude, last.longitude, state.latitude, state.longitude);
            const qint64 elapsedSec = nowUtc.toSecsSinceEpoch() - last.epochSec;
            shouldSample = (movedNm >= 0.15) || (state.groundSpeedKts >= 5.0 && elapsedSec >= 15);
        }
        if (shouldSample) {
            TrackPoint tp;
            tp.latitude = state.latitude;
            tp.longitude = state.longitude;
            tp.altitudeMslFt = state.altitudeMslFt;
            tp.groundSpeedKts = state.groundSpeedKts;
            tp.windDirDeg = state.windDirTrueDeg;
            tp.windSpeedKts = state.windSpeedKts;
            tp.precipRatio = std::max(state.precipOnAircraftRatio, state.regionRainRatio);
            tp.epochSec = nowUtc.toSecsSinceEpoch();
            m_flightTrack.append(tp);
            constexpr int kMaxTrackPoints = 3500;
            thinTrack(m_flightTrack, kMaxTrackPoints);
        }

        // At once for a new time, else now and then for the track and the fuel
        LiveFlightMilestones lastSaved = m_savedMilestones;
        lastSaved.missionId = m_flightMilestones.missionId;
        lastSaved.fuelInLbs = m_flightMilestones.fuelInLbs;
        constexpr qint64 kSaveEverySec = 30;
        const bool due = !m_liveSavedUtc.isValid() || std::abs(m_liveSavedUtc.secsTo(QDateTime::currentDateTimeUtc())) >= kSaveEverySec;
        const bool changed = shouldSample || m_savedMilestones.fuelInLbs != m_flightMilestones.fuelInLbs;
        if (m_flightMilestones.hasAnyMilestone() && (lastSaved != m_flightMilestones || (due && changed))) saveLiveFlight();

        // Auto-transition a Released mission to In Flight once airborne in X-Plane
        if (m_autoTransitionFromSim && !prevAirborne && m_flightMilestones.airborneSeen && !m_trackedMissionId.isEmpty()) {
            if (const auto tracked = findMission(m_trackedMissionId);
                tracked.has_value() && tracked->status == MissionStatus::Released) {
                transitionMissionStatus(m_trackedMissionId, MissionStatus::InFlight);
            }
        }
        // Automatic end-of-mission detection: after landing, stopped at destination (and briefed arrival
        // parking stand when specified) with all engines shut down AND parking brake set.
        if (m_autoTransitionFromSim && !m_trackedMissionId.isEmpty()) {
            if (const auto tracked = findMission(m_trackedMissionId);
                tracked.has_value() &&
                (tracked->status == MissionStatus::InFlight || tracked->status == MissionStatus::Released)) {
                const Airport* arr = findAirport(tracked->arrivalAirportId);
                const MissionEndCheck endChk = evaluateMissionEnd(*tracked, arr, m_flightMilestones, state);
                if (endChk.shouldComplete()) {
                    const QString stamp = nowUtc.toUTC().toString("yyyy-MM-ddTHH:mm");
                    if (m_flightMilestones.onBlockUtc.isEmpty() ||
                        parseUtcDateTime(m_flightMilestones.onBlockUtc) < parseUtcDateTime(m_flightMilestones.landingUtc)) {
                        m_flightMilestones.onBlockUtc = stamp;
                        if (parseUtcDateTime(m_flightMilestones.onBlockUtc) < parseUtcDateTime(m_flightMilestones.landingUtc)) {
                            m_flightMilestones.onBlockUtc = m_flightMilestones.landingUtc;
                        }
                    }
                    m_flightMilestones.fuelInLbs = static_cast<int>(std::lround(std::max(0.0, state.fuelTotalLbs)));

                    PostFlightRecord rec = m_flightMilestones.toPostFlightRecord(*tracked, m_store->data().defaultCaptain);
                    if (rec.actualPic.trimmed().isEmpty()) rec.actualPic = "PIC";
                    if (rec.fuelOutLbs <= 0) rec.fuelOutLbs = rec.fuelInLbs;
                    if (rec.fuelInLbs > rec.fuelOutLbs) rec.fuelInLbs = rec.fuelOutLbs;
                    rec.remarks = QString("Auto-completed on arrival at %1 (engines off, parking brake set).")
                                      .arg(endChk.parkedAt());

                    QString err;
                    if (const auto done = recordPostFlight(m_trackedMissionId, rec, &err)) {
                        const auto blk = blockMinutes(rec);
                        const QString where = endChk.parkedAt();
                        const QString summary = QString("Mission %1 completed at %2 (block %3, fuel %4 lb)")
                                                    .arg(done->missionCode,
                                                         where,
                                                         blk ? formatDuration(*blk) : QString("--"),
                                                         QString::number(fuelUsedLbs(rec)));
                        if (m_pluginLink) m_pluginLink->sendMissionCompleted(done->id, summary);
                        emit missionAutoCompleted(done->id, summary);
                    }
                }
            }
        }
    }

    emit xplaneTrackingUpdated();

    // Run weather watch immediately on first live telemetry, state transitions (pause/unpause,
    // real-weather toggle, takeoff/landing), or when sim time accelerates by >= 5 min.
    if (m_watchRunner->isRunning()) {
        const QDateTime wxTime = xplaneWeatherTimeUtc();
        const bool simJumped = m_watchState.lastCheckedUtc.isValid() && wxTime.isValid() &&
                               std::abs(m_watchState.lastCheckedUtc.secsTo(wxTime)) >= m_watchSettings.simAcceleratedCheckSec;
        if (!m_watchTriggeredForSession || watchModeChanged || simJumped) {
            m_watchTriggeredForSession = true;
            triggerWeatherWatchNow();
        }
    }
}

// ---- Live Weather Watch & Cockpit Plugin Link -------------------------------------------------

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
    const auto& missions = m_store->data().missions;
    items.reserve(missions.size());
    for (const Mission& m : missions) {
        const Airport* dep = findAirport(m.departureAirportId);
        const Airport* arr = findAirport(m.arrivalAirportId);
        PluginMissionItem item;
        item.id = m.id;
        item.label = QString("%1 (%2 -> %3) [%4]")
                         .arg(m.missionCode,
                              dep ? dep->icao : "----",
                              arr ? arr->icao : "----",
                              toString(m.status).toUpper());
        items.append(std::move(item));
    }
    m_pluginLink->setMissionList(items, m_trackedMissionId);

    // Also push the tracked mission's briefing departure, weight, fuel, and CG configuration.
    PluginAircraftConfig cfg;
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
        cfg.paxCount = met->paxCount;
        cfg.baggageKg = met->baggageWeightKg;
        cfg.cargoKg = met->cargoWeightKg;
        cfg.plannedCruiseAltFt = met->cruiseAltitudeFt;
        cfg.payloadKg = met->wb.available && met->wb.payloadLbs > 0
            ? met->wb.payloadLbs * 0.45359237
            : static_cast<double>(met->totalLoadKg);

        if (met->fuel.available && met->fuel.totalRequiredLbs > 0) {
            cfg.fuelLbs = met->fuel.totalRequiredLbs;
            cfg.fuelKg = met->fuel.totalRequiredLbs * 0.45359237;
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
                cfg.stationsKg.append(sl.lbs * 0.45359237);
            }
        }
    }
    m_pluginLink->setAircraftConfig(cfg);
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
