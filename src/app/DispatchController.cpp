#include "DispatchController.h"
#include "WeatherWatchRunner.h"
#include "domain/CalendarFile.h"
#include "domain/MissionChanges.h"
#include "domain/TechnicalLog.h"
#include "domain/AircraftSpec.h"
#include "domain/AviationCalc.h"
#include "domain/Economy.h"
#include "services/RunwayDatabase.h"
#include "services/WeatherService.h"
#include "domain/Language.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QMap>
#include <QSet>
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
    connectPluginLink();

    connect(m_xplane, &XPlaneClient::aircraftStateUpdated,
            this, &DispatchController::onXPlaneStateUpdated);
    connect(m_xplane, &XPlaneClient::linkStateChanged, this,
            [this](XPlaneLinkState st, const QString& summary) {
                emit statusMessage(tl("X-PLANE LINK: ") + summary);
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
                const bool asked = m_realWorldAsked.remove(missionId);
                if (asked) notes << tl("Real-world weather, as asked");
                else if (briefing.source.isEmpty()) notes << tl("Latest weather from the internet: X-Plane did not answer and has no weather files for the departure time");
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
                m_realWorldAsked.remove(missionId);
                emit statusMessage(tl("WEATHER FETCH FAILED: ") + error);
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
            emit statusMessage(tl("AUTOMATIC RUNWAY DOWNLOAD FAILED (WILL RETRY LATER): ") + error);
            return;
        }
        RunwayImportResult r;
        r.error = tl("Download failed: ") + error;
        emit statusMessage(tl("RUNWAY DATABASE DOWNLOAD FAILED: ") + error);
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
        emit statusMessage(tl("NOT SAVED: ") + res.error);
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
    m_burn.clear();
    for (const auto& ac : snapshot.aircraft) {
        m_burn.insert(ac.id, burnHistory(ac.id, snapshot.missions, [this](const QString& id) { return metricsFor(id); }));
    }
    for (const auto& m : snapshot.missions) {
        // Inspections depend on the flights before, which are known only now
        if (m_maintenance.contains(m.aircraftId) && isActiveStatus(m.status) && m_schedule.usedBefore(m).flights > 0) {
            m_metrics[m.id] = computeMissionMetrics(m, inputsFor(m));
        }
        const QList<MissionAlert> alerts = m_schedule.alertsFor(m, arrivals.value(m.id)) + burnAlert(m) + tankeringAlert(m, m_metrics[m.id]);
        if (!alerts.isEmpty()) m_metrics[m.id].alerts += alerts;
    }
}

void DispatchController::syncModels() {
    setLoadUnit(data().settings.loadsInPounds ? LoadUnit::Pounds : LoadUnit::Kilograms);
    setWeightUnit(data().settings.weightsInKilograms ? WeightUnit::Kilograms : WeightUnit::Pounds);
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
    // A flown mission keeps the plan that it was flown with
    if (in.ac) in.burnCorrectionPct = m.postFlight.recorded ? m.postFlight.burnCorrectionPct : in.ac->burnCorrectionPct;
    in.tables = performanceTablesFor(in.ac, in.burnCorrectionPct);
    in.airlineName = data().settings.airlineName;
    in.airlineLogo = data().settings.airlineLogo;
    in.airlineColour = data().settings.airlineColour;
    in.landingFactor = data().settings.landingFactor;
    in.minimums = data().settings.minimums;
    for (const CrewMember& c : data().crew) {
        if (c.name == m.captainName) in.picLicence = c.licence;
        if (c.name == m.firstOfficerName) in.sicLicence = c.licence;
    }
    in.trip = m_schedule.tripOf(m);
    in.inTanks = fuelInTanksBefore(data().missions, m);
    if (isDiverted(m)) {
        const Airport* at = findAirport(endAirportId(m));
        in.landedIcao = at ? at->icao : tl("ANOTHER AIRPORT");
    }
    if (in.ac) {
        const auto it = m_maintenance.constFind(in.ac->id);
        if (it != m_maintenance.constEnd()) in.maintenance = *it;
        else if (!in.ac->maintenance.isEmpty()) in.maintenance = maintenanceStatuses(*in.ac, data().missions, today());
        if (!in.maintenance.isEmpty()) in.usedBefore = m_schedule.usedBefore(m);
    }
    applyNotices(in, m);
    return in;
}

MissionMetrics DispatchController::computeMetrics(const Mission& mission) const {
    MissionMetrics m = computeMissionMetrics(mission, inputsFor(mission));
    m.alerts += m_schedule.alertsFor(mission, m.etaUtc) + burnAlert(mission) + tankeringAlert(mission, m);
    return m;
}

QList<CrewStatusRow> DispatchController::crewStatus(const QDateTime& now) const {
    QList<CrewStatusRow> out;
    const auto add = [&](const QString& name, const QString& position) {
        const QString clean = name.trimmed();
        const auto same = [&](const CrewStatusRow& r) { return r.name.compare(clean, Qt::CaseInsensitive) == 0; };
        if (!clean.isEmpty() && std::none_of(out.cbegin(), out.cend(), same)) out.append({clean, position, m_schedule.pilotStatus(clean, now)});
    };
    for (const CrewMember& c : data().crew) if (c.position != "Cabin Crew") add(c.name, c.position);
    for (const Mission& m : data().missions) {
        if (m.status == MissionStatus::Cancelled || m.status == MissionStatus::Draft) continue;
        const PostFlightRecord& r = m.postFlight;
        add(r.recorded && !r.actualPic.trimmed().isEmpty() ? r.actualPic : m.captainName, {});
        add(r.recorded && !r.actualSic.trimmed().isEmpty() ? r.actualSic : m.firstOfficerName, {});
    }
    return out;
}

QList<MissionAlert> DispatchController::tankeringAlert(const Mission& mission, const MissionMetrics& metrics) const {
    const EconomySettings& economy = data().settings.economy;
    if (!economy.enabled || !isActiveStatus(mission.status) || mission.status == MissionStatus::InFlight) return {};
    const MissionInputs in = inputsFor(mission);
    const auto offer = tankeringOffer(economy, in, metrics);
    if (!offer) return {};
    return {{AlertLevel::Info, tl("CHEAPER FUEL AT DEPARTURE"),
             tl("A gallon costs %1 at %2 and %3 at %4. Up to %5 more for the next flight save about %6. Enter them as Extra Fuel.").arg(fuelPriceAt(economy, in.dep), 0, 'f', 2).arg(in.dep->icao).arg(fuelPriceAt(economy, in.arr), 0, 'f', 2).arg(in.arr->icao).arg(weightText(offer->extraLbs).toUpper()).arg(moneyText(offer->saving, economy.currency))}};
}

QList<MissionAlert> DispatchController::burnAlert(const Mission& mission) const {
    const Aircraft* ac = isActiveStatus(mission.status) ? findAircraft(mission.aircraftId) : nullptr;
    if (!ac) return {};
    const BurnHistory burn = burnHistoryOf(ac->id);
    if (!burn.differsFrom(ac->burnCorrectionPct)) return {};
    const bool more = burn.measuredPct > ac->burnCorrectionPct;
    return {{more ? AlertLevel::Warning : AlertLevel::Info, more ? tl("BURNS MORE FUEL THAN PLANNED") : tl("BURNS LESS FUEL THAN PLANNED"),
             tl("%1: %2 The correction in use is %3. Set it to %4 in the aircraft's form (Fuel & Burn).")
                 .arg(ac->tailNumber, describeBurn(burn), signedPercent(ac->burnCorrectionPct), signedPercent(burn.measuredPct))}};
}

AircraftUse DispatchController::usedBefore(const Mission& mission) const { return m_schedule.usedBefore(mission); }

const MissionMetrics* DispatchController::metricsFor(const QString& missionId) const {
    const auto it = m_metrics.constFind(missionId);
    return it == m_metrics.constEnd() ? nullptr : &it.value();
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
    for (const Aircraft& ac : m_store->data().aircraft) {
        for (const Defect& d : ac.defects) if (isOnTheGround(defectState(d, today()))) ++stats.maintenanceDue;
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
                return tl("No dispatcher is set. Enter the dispatcher name and licence in "
                       "File > Settings before signing a briefing.");
            }
            QString pic = m.captainName.trimmed();
            if (pic.isEmpty()) pic = data.defaultCaptain.trimmed();
            if (pic.isEmpty()) {
                return tl("No pilot in command is assigned. Enter the captain on the mission "
                       "(or a default captain in the airline profile) before signing.");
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
            m.signedAircraftFile = tables ? tables->identity() : QString("none");
        }
    } else if (!isSignedStatus(m.status)) {
        clearSignOff(m);
    }
    return {};
}

std::optional<Mission> DispatchController::persistMission(Mission mission, const QString& message) {
    const auto before = findMission(mission.id);
    const QStringList changes = !before ? QStringList{tl("Added")} : describeChanges(*before, mission, [this](const QString& id) {
        const Airport* airport = findAirport(id);
        const Aircraft* aircraft = airport ? nullptr : findAircraft(id);
        return airport ? airport->icao : aircraft ? aircraft->tailNumber : QString("?");
    });
    addToHistory(mission, changes, data().settings.dispatcherName, QDateTime::currentDateTimeUtc());
    const StoreResult res = m_store->saveMission(mission);
    checkStore(res);
    const QString what = !before ? tl("Add ") : before->status != mission.status ? tl("Status of ") : tl("Edit ");
    m_history.add({what + mission.missionCode, RecordChange<Mission>{before, mission}});
    syncModels();
    emit missionSaved(mission.id);
    if (!message.isEmpty()) emit statusMessage(message);
    return mission;
}

std::optional<Mission> DispatchController::checkedMission(Mission mission, const QList<Airport>& pendingAirports,
                                                         QString* message, QString* errorOut) const {
    auto fail = [errorOut](const QString& e) -> std::optional<Mission> {
        if (errorOut) *errorOut = e;
        return std::nullopt;
    };
    const auto known = [&](const QString& id) {
        return id.isEmpty() || findAirport(id) ||
               std::any_of(pendingAirports.cbegin(), pendingAirports.cend(), [&](const Airport& a) { return a.id == id; });
    };

    mission.missionCode = mission.missionCode.trimmed().toUpper();
    if (mission.missionCode.isEmpty()) return fail(tl("A mission code is required."));
    if (isMissionCodeTaken(mission.missionCode, mission.id)) {
        return fail(tl("Mission code %1 is already used by another mission.").arg(mission.missionCode));
    }
    if (!known(mission.departureAirportId)) {
        return fail(tl("The departure airport is not in the directory."));
    }
    if (!known(mission.arrivalAirportId)) {
        return fail(tl("The arrival airport is not in the directory."));
    }
    if (!known(mission.alternateAirportId)) {
        return fail(tl("The alternate airport is not in the directory."));
    }
    if (!mission.aircraftId.isEmpty() && !findAircraft(mission.aircraftId)) {
        return fail(tl("The assigned aircraft is not in the fleet registry."));
    }

    const auto existing = mission.id.isEmpty() ? std::nullopt : findMission(mission.id);
    QString note;
    if (!existing) {
        if (mission.status != MissionStatus::Draft && mission.status != MissionStatus::Scheduled) {
            return fail(tl("A new mission starts as Draft or Scheduled. Brief and release it from the Briefing tab."));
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
            return fail(tl("A mission cannot go from %1 to %2.")
                            .arg(statusText(existing->status), statusText(mission.status)));
        }
        // A sign-off covers the plan as it was signed. Any planning change withdraws it.
        if ((mission.status == MissionStatus::Briefed || mission.status == MissionStatus::Released) &&
            mission.status == existing->status &&
            dispatchFingerprint(mission) != existing->signedFingerprint) {
            note = tl(" %1 WITHDRAWN: PLAN CHANGED AFTER SIGN-OFF -- STATUS BACK TO SCHEDULED, RE-BRIEF REQUIRED.")
                       .arg(statusText(existing->status).toUpper());
            mission.status = MissionStatus::Scheduled;
        }
        const QString err = applySignOffRules(mission, existing->status);
        if (!err.isEmpty()) return fail(err);
        if (mission.status == MissionStatus::InFlight || mission.status == MissionStatus::Completed) {
            mission.signedFingerprint = dispatchFingerprint(mission);
        }
    }

    if (message) *message = tl("%1 MISSION %2.%3").arg(existing ? tl("UPDATED") : tl("CREATED"), mission.missionCode, note);
    return mission;
}

std::optional<Mission> DispatchController::saveMission(Mission mission, QString* errorOut) {
    QString message;
    auto checked = checkedMission(std::move(mission), {}, &message, errorOut);
    if (!checked) return std::nullopt;
    return persistMission(std::move(*checked), message);
}

std::optional<Mission> DispatchController::saveMissionWithAirports(
    Mission mission,
    const QList<Airport>& pendingAirports,
    QString* errorOut
) {
    // Before anything is saved: a mission that is refused leaves no airports behind
    if (!checkedMission(mission, pendingAirports, nullptr, errorOut)) return std::nullopt;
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

QList<Mission> DispatchController::planTrip(const TripRequest& request, QString* errorOut) const {
    const auto fail = [errorOut](const QString& e) {
        if (errorOut) *errorOut = e;
        return QList<Mission>();
    };
    if (request.airports.size() < 2) return fail(tl("A trip needs two airports or more."));
    if (!request.departureUtc.isValid()) return fail(tl("A trip needs a departure time."));
    QStringList unknown;
    for (const QString& icao : request.airports) {
        if (!findAirportByIcao(icao) && !unknown.contains(icao)) unknown << icao;
    }
    if (!unknown.isEmpty()) return fail(tl("Not in the airport directory: %1.").arg(unknown.join(", ")));

    QList<Mission> legs;
    for (int i = 0; i + 1 < request.airports.size(); ++i) {
        const Airport* from = findAirportByIcao(request.airports[i]);
        const Airport* to = findAirportByIcao(request.airports[i + 1]);
        if (from == to) return fail(tl("%1 is there twice in a row.").arg(from->icao));
        Mission leg;
        if (!legs.isEmpty()) leg = nextLegOf(legs.last(), computeMetrics(legs.last()).etaUtc, request.turnaroundMin);
        else leg.departureDateTimeUtc = request.departureUtc.toUTC().toString("yyyy-MM-ddTHH:mm");
        leg.tripId.clear(); // known once the first one is saved
        leg.title = request.title;
        leg.flightType = request.flightType;
        leg.departureAirportId = from->id;
        leg.arrivalAirportId = to->id;
        leg.aircraftId = request.aircraftId;
        leg.captainName = request.captain;
        leg.firstOfficerName = request.firstOfficer;
        if (request.withRoutes) {
            if (const auto route = routeFor(leg, *from, *to, computeMetrics(leg), {}, nullptr)) leg.proposedRoute = *route;
        }
        legs.append(leg);
    }
    return legs;
}

QList<FlightOffer> DispatchController::flightOffers(const OfferRequest& request, QString* notes) const {
    const AppData& all = data();
    QHash<QString, QDateTime> arrivals;
    for (auto it = m_metrics.cbegin(); it != m_metrics.cend(); ++it) arrivals.insert(it.key(), it->etaUtc);
    struct Candidate {
        Aircraft aircraft;
        AircraftPlace place;
    };
    QList<Candidate> candidates;
    QStringList homeless;
    for (const Aircraft& ac : all.aircraft) {
        if (!request.aircraftId.isEmpty() && ac.id != request.aircraftId) continue;
        const AircraftPlace place = placeOf(all, ac, arrivals);
        if (place.airport) candidates.append(Candidate{effectiveAircraft(ac, performanceTablesFor(&ac)), place});
        else homeless << ac.tailNumber;
    }
    QRandomGenerator random(request.seed);
    const std::optional<int> reputation = reputationOf(flownFlights());
    const int priceForIt = reputation ? pricePercentFor(*reputation) : 100;
    QList<FlightOffer> out;
    QSet<QString> seen, flying;
    QMap<QString, QString> refused; // by tail
    for (int attempt = 0; !candidates.isEmpty() && attempt < request.count * 5 && out.size() < request.count; ++attempt) {
        const Candidate& c = candidates[attempt % candidates.size()];
        auto mission = makeOffer(all, c.aircraft, c.place, request, random);
        if (!mission) continue;
        const int haggled = 85 + random.bounded(51); // per cent of the usual price
        const QString key = mission->title + mission->arrivalAirportId;
        if (seen.contains(key)) continue;
        mission->captainName = all.defaultCaptain;
        FlightOffer offer{*mission, computeMetrics(*mission), {}};
        // Only what this aircraft can do
        const auto danger = std::find_if(offer.metrics.alerts.cbegin(), offer.metrics.alerts.cend(), [](const MissionAlert& a) { return a.level == AlertLevel::Danger; });
        if (danger != offer.metrics.alerts.cend()) {
            refused.insert(c.aircraft.tailNumber, danger->title);
            continue;
        }
        if (request.maxMinutes > 0 && offer.metrics.estimatedMinutes > request.maxMinutes) continue;
        if (const EconomySettings& economy = all.settings.economy; economy.enabled) {
            if (mission->flightType != "Owner Flight") {
                offer.mission.agreedPrice = static_cast<int>(c.aircraft.charterPricePerHour * offer.metrics.estimatedMinutes / 60.0 * haggled / 100.0 * priceForIt / 100.0 / 50.0) * 50;
            }
            offer.money = plannedMoney(economy, offer.mission, inputsFor(offer.mission), offer.metrics);
        }
        seen.insert(key);
        flying.insert(c.aircraft.tailNumber);
        out.append(offer);
    }
    std::sort(out.begin(), out.end(), [](const FlightOffer& a, const FlightOffer& b) { return a.mission.departureDateTimeUtc < b.mission.departureDateTimeUtc; });
    if (notes) {
        QStringList said;
        if (all.aircraft.isEmpty()) said << tl("Add an aircraft first.");
        if (reputation) {
            QString text = tl("Your passengers give you %1 stars").arg(starsText(*reputation));
            if (all.settings.economy.enabled && priceForIt != 100) {
                text += tl(": customers pay %1 % %2 than usual").arg(std::abs(priceForIt - 100)).arg(priceForIt > 100 ? tl("more") : tl("less"));
            }
            said << text + ".";
        }
        if (!homeless.isEmpty()) said << tl("Nobody knows where %1 is: enter its home base, an airport of the directory.").arg(homeless.join(", "));
        for (auto it = refused.cbegin(); it != refused.cend(); ++it) {
            if (!flying.contains(it.key())) said << tl("Nothing for %1: %2.").arg(it.key(), it.value());
        }
        if (out.isEmpty() && said.isEmpty()) said << tl("No airport of the directory is in reach with a runway that is long enough. Add some, or allow a longer flight.");
        *notes = said.join(" ");
    }
    return out;
}

std::optional<Mission> DispatchController::createTrip(const TripRequest& request, QString* errorOut) {
    std::optional<Mission> first;
    const QList<Mission> legs = planTrip(request, errorOut);
    const ChangeHistory::Together oneStep(m_history, tl("New trip ") + request.airports.join('-'));
    for (Mission leg : legs) {
        leg.missionCode = nextMissionCode();
        if (first) leg.tripId = first->id;
        const auto saved = saveMission(std::move(leg), errorOut);
        if (!saved) return std::nullopt;
        if (!first) first = saved;
    }
    if (first) emit statusMessage(tl("TRIP CREATED: %1 LEGS FROM %2 ON.").arg(legs.size()).arg(first->missionCode));
    return first;
}

QList<FuelStop> DispatchController::fuelStops(const Mission& mission, int groundMin) const {
    const Airport *from = findAirport(mission.departureAirportId), *to = findAirport(mission.arrivalAirportId);
    const Aircraft* own = findAircraft(mission.aircraftId);
    if (!from || !to || !own) return {};
    const auto ac = effectiveAircraft(own, performanceTablesFor(own));
    FuelStopRequest request;
    request.from = {from->icao.toUpper(), from->latitude, from->longitude, 0, from->elevationFt};
    request.to = {to->icao.toUpper(), to->latitude, to->longitude, 0, to->elevationFt};
    request.minRunwayFt = ac->minRunwayFt;
    request.longestLegNm = ac->maxRangeNm;
    const QList<FuelStopPlace> places = fuelStopPlaces(airfields(), data().airports, request);

    QList<Airport> stops; // as they would be in the directory
    QList<Airport*> toFill;
    QSet<QString> icaos;
    for (const FuelStopPlace& p : places) {
        const Airport* known = findAirport(p.airportId);
        stops.append(known ? *known : airportFromField(p.field, {}));
        if (!known) stops.last().id = QString(kPendingAirportPrefix) + p.field.icao;
        icaos.insert(p.field.icao);
    }
    for (Airport& a : stops) toFill << &a;
    fillRunwaysFromCache(toFill);
    const auto reports = xplaneReportsFor(icaos);

    const auto firstDanger = [](const MissionMetrics& m) {
        for (const MissionAlert& a : m.alerts) if (a.level == AlertLevel::Danger) return a.title;
        return QString();
    };
    const EconomySettings& economy = data().settings.economy;
    QList<FuelStop> out;
    for (int i = 0; i < places.size(); ++i) {
        FuelStop s;
        s.place = places[i];
        s.weather = reports.value(places[i].field.icao);
        SplitMission legs = splitAt(mission, stops[i].id, places[i].firstNm / (places[i].firstNm + places[i].secondNm));
        MissionInputs in = inputsFor(legs.first);
        in.arr = &stops[i];
        s.first = computeMissionMetrics(legs.first, in);
        if (s.first.etaUtc.isValid()) legs.second.departureDateTimeUtc = s.first.etaUtc.addSecs(groundMin * 60).toString("yyyy-MM-ddTHH:mm");
        MissionInputs onward = inputsFor(legs.second);
        onward.dep = &stops[i];
        s.second = computeMissionMetrics(legs.second, onward);
        s.totalMinutes = s.first.estimatedMinutes + groundMin + s.second.estimatedMinutes;
        if (const auto a = plannedMoney(economy, legs.first, in, s.first), b = plannedMoney(economy, legs.second, onward, s.second); a && b) s.fuelPrice = a->fuel + b->fuel;
        s.problem = firstDanger(s.first);
        if (s.problem.isEmpty()) s.problem = firstDanger(s.second);
        out.append(s);
    }
    std::stable_sort(out.begin(), out.end(), [](const FuelStop& a, const FuelStop& b) {
        return std::pair(!a.problem.isEmpty(), a.totalMinutes) < std::pair(!b.problem.isEmpty(), b.totalMinutes);
    });
    return out;
}

std::optional<Mission> DispatchController::addFuelStop(const QString& missionId, const FuelStop& stop, int groundMin, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<Mission> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    const auto found = findMission(missionId);
    if (!found) return fail(tl("The mission is not there any more."));
    if (found->status != MissionStatus::Draft && found->status != MissionStatus::Scheduled) return fail(tl("Only a mission that is not briefed yet can be split."));
    const ChangeHistory::Together oneStep(m_history, tl("Fuel stop at ") + stop.place.field.icao);
    Airport pending = airportFromField(stop.place.field, tl("as a fuel stop"));
    pending.id = QString(kPendingAirportPrefix) + pending.icao;
    const Airport* known = findAirportByIcao(pending.icao);
    const SplitMission legs = splitAt(*found, known ? known->id : pending.id, stop.place.firstNm / (stop.place.firstNm + stop.place.secondNm));
    const auto first = saveMissionWithAirports(legs.first, {pending}, errorOut);
    if (!first) return std::nullopt;
    Mission second = legs.second;
    second.missionCode = nextMissionCode();
    second.departureAirportId = first->arrivalAirportId;
    second.status = found->status;
    const MissionMetrics* flown = metricsFor(first->id);
    second.departureDateTimeUtc = flown && flown->etaUtc.isValid() ? nextLegOf(*first, flown->etaUtc, groundMin).departureDateTimeUtc : first->departureDateTimeUtc;
    const auto saved = saveMission(second, errorOut);
    if (saved) emit statusMessage(tl("FUEL STOP AT %1: %2 GOES ON AS %3.").arg(stop.place.field.icao, first->missionCode, saved->missionCode));
    return saved;
}

QList<Mission> DispatchController::laterLegs(const Mission& mission) const {
    QList<Mission> legs;
    for (const Mission& m : data().missions) {
        if (m.id == mission.id || tripKey(m) != tripKey(mission) || m.departureDateTimeUtc <= mission.departureDateTimeUtc) continue;
        if (isActiveStatus(m.status) && m.status != MissionStatus::InFlight) legs.append(m);
    }
    std::sort(legs.begin(), legs.end(), [](const Mission& a, const Mission& b) { return a.departureDateTimeUtc < b.departureDateTimeUtc; });
    return legs;
}

int DispatchController::moveMissions(const QList<Mission>& missions, int minutes, QString* errorOut) {
    int moved = 0;
    const ChangeHistory::Together oneStep(m_history, tl("Move later legs"));
    for (Mission m : missions) {
        const QDateTime from = parseUtcDateTime(m.departureDateTimeUtc);
        if (!from.isValid()) continue;
        m.departureDateTimeUtc = from.addSecs(minutes * 60).toString("yyyy-MM-ddTHH:mm");
        if (!saveMission(std::move(m), errorOut)) return moved;
        ++moved;
    }
    if (moved > 0) emit statusMessage(tl("MOVED %1 LATER LEG(S) BY %2%3 MIN.").arg(moved).arg(minutes > 0 ? "+" : "").arg(minutes));
    return moved;
}

// The same flight again: not signed, without the weather and the record of the other one.
static Mission copyOf(const Mission& mission) {
    Mission copy = mission;
    copy.id.clear();
    copy.tripId.clear();
    copy.status = MissionStatus::Draft;
    copy.weather = {};
    copy.postFlight = {};
    copy.history.clear();
    clearSignOff(copy);
    for (auto& p : copy.passengers) p.id.clear();
    return copy;
}

QList<QList<Mission>> DispatchController::planRepeats(const RepeatRequest& request) const {
    const auto first = findMission(request.missionId);
    if (!first) return {};
    QList<Mission> flights{*first};
    if (request.wholeTrip) {
        flights.clear();
        for (const Mission& m : data().missions) if (tripKey(m) == tripKey(*first) && m.status != MissionStatus::Cancelled) flights.append(m);
        std::sort(flights.begin(), flights.end(), [](const Mission& a, const Mission& b) { return a.departureDateTimeUtc < b.departureDateTimeUtc; });
    }
    const QDateTime original = flights.isEmpty() ? QDateTime() : parseUtcDateTime(flights.first().departureDateTimeUtc);
    if (!original.isValid()) return {};
    QSet<QString> planned; // creating them a second time adds only what is missing
    const auto keyOf = [](const Mission& m) { return QStringList{m.departureAirportId, m.arrivalAirportId, m.aircraftId, m.departureDateTimeUtc}.join('|'); };
    for (const Mission& m : data().missions) if (m.status != MissionStatus::Cancelled) planned.insert(keyOf(m));

    constexpr int kMostFlights = 100;
    QList<QList<Mission>> out;
    for (QDate day = request.from; day.isValid() && day <= request.to; day = day.addDays(1)) {
        if (!request.weekdays.contains(day.dayOfWeek())) continue;
        const qint64 days = original.date().daysTo(day);
        QList<Mission> copies;
        for (const Mission& m : std::as_const(flights)) {
            Mission copy = copyOf(m);
            const QDateTime departure = parseUtcDateTime(m.departureDateTimeUtc).addDays(days);
            copy.departureDateTimeUtc = departure.toString("yyyy-MM-ddTHH:mm");
            if (m.status != MissionStatus::Draft) copy.status = MissionStatus::Scheduled;
            if (!request.withPassengers) copy.passengers.clear();
            if (departure.isValid() && !planned.contains(keyOf(copy))) copies.append(copy);
        }
        if ((out.size() + 1) * flights.size() > kMostFlights) break;
        if (!copies.isEmpty()) out.append(copies);
    }
    return out;
}

QByteArray DispatchController::calendarOfPlannedFlights(const QDateTime& nowUtc, int* count) const {
    QList<CalendarFlight> flights;
    for (const Mission& m : data().missions) {
        const MissionMetrics* plan = metricsFor(m.id);
        const QDateTime departure = parseUtcDateTime(m.departureDateTimeUtc);
        if (!isActiveStatus(m.status) || !plan || !departure.isValid() || !plan->etaUtc.isValid() || plan->etaUtc < nowUtc) continue;
        const Airport* from = findAirport(m.departureAirportId);
        const Airport* to = findAirport(m.arrivalAirportId);
        const Aircraft* aircraft = findAircraft(m.aircraftId);
        const auto place = [](const Airport* a) { return a ? (a->icao + " " + a->name).trimmed() : tl("airport not chosen"); };
        flights.append({m, place(from), place(to), from ? from->icao : "?", to ? to->icao : "?",
                        aircraft ? (aircraft->tailNumber + " " + aircraft->model).trimmed() : QString(), departure, plan->etaUtc});
    }
    std::sort(flights.begin(), flights.end(), [](const CalendarFlight& a, const CalendarFlight& b) { return a.departure < b.departure; });
    if (count) *count = static_cast<int>(flights.size());
    return calendarFile(flights, data().settings.airlineName, nowUtc);
}

int DispatchController::createRepeats(const RepeatRequest& request, QString* errorOut) {
    const auto first = findMission(request.missionId);
    if (!first) return 0;
    int created = 0;
    const ChangeHistory::Together oneStep(m_history, tl("Repeat ") + first->missionCode);
    for (const QList<Mission>& flights : planRepeats(request)) {
        QString tripId;
        for (Mission m : flights) {
            m.missionCode = nextMissionCode();
            m.tripId = tripId;
            const auto saved = saveMission(std::move(m), errorOut);
            if (!saved) return created;
            if (tripId.isEmpty() && flights.size() > 1) tripId = saved->id;
            ++created;
        }
    }
    emit statusMessage(tl("%1 REPEATED: %2 MISSION(S) ADDED. CTRL+Z TAKES THEM BACK.").arg(first->missionCode).arg(created));
    return created;
}

std::optional<Mission> DispatchController::duplicateMission(const QString& missionId) {
    const auto found = findMission(missionId);
    if (!found) return std::nullopt;

    Mission copy = copyOf(*found);
    copy.missionCode = nextMissionCode();
    copy.title = found->title.isEmpty() ? QString{} : found->title + tl(" (copy)");

    QString err;
    const auto saved = saveMission(std::move(copy), &err);
    if (!saved) {
        emit statusMessage(tl("DUPLICATE FAILED: ") + err);
        return std::nullopt;
    }
    emit statusMessage(tl("DUPLICATED %1 AS %2.").arg(found->missionCode, saved->missionCode));
    return saved;
}

bool DispatchController::deleteMission(const QString& missionId) {
    const auto found = findMission(missionId);
    if (!found) return false;
    const QString code = found->missionCode;
    checkStore(m_store->deleteMission(missionId));
    m_deletedMissions << missionId;
    m_history.add({tl("Delete ") + code, RecordChange<Mission>{*found, std::nullopt}});
    syncModels();
    emit statusMessage(tl("DELETED MISSION ") + code + ".");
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
    if (!found) return fail(tl("Mission not found."));
    if (!canTransition(found->status, to)) {
        return fail(tl("%1 cannot go from %2 to %3.")
                        .arg(found->missionCode, statusText(found->status), statusText(to)));
    }
    if (to == MissionStatus::Completed) {
        return fail(tl("Record the post-flight actuals to complete a flight."));
    }
    if (isSignedStatus(to) && to != MissionStatus::InFlight &&
        (found->departureAirportId.isEmpty() || found->arrivalAirportId.isEmpty() || found->aircraftId.isEmpty())) {
        return fail(tl("Departure, arrival and aircraft must be assigned before the mission can be signed."));
    }

    Mission updated = *found;
    updated.status = to;
    const QString err = applySignOffRules(updated, found->status);
    if (!err.isEmpty()) return fail(err);

    return persistMission(std::move(updated),
                          tl("MISSION %1 STATUS %2 -> %3.")
                              .arg(found->missionCode, statusText(found->status).toUpper(), statusText(to).toUpper()));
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
    if (!found) return fail(tl("Mission not found."));
    if (found->status != MissionStatus::Released && found->status != MissionStatus::InFlight &&
        found->status != MissionStatus::Completed) {
        return fail(tl("Only a released, in-flight or completed mission can have post-flight records."));
    }
    const QStringList problems = validatePostFlight(record);
    if (!problems.isEmpty()) return fail(problems.join("\n"));

    Mission updated = *found;
    updated.postFlight = record;
    updated.postFlight.recorded = true;
    const Aircraft* aircraft = findAircraft(found->aircraftId);
    updated.postFlight.burnCorrectionPct = found->postFlight.recorded ? found->postFlight.burnCorrectionPct
                                           : aircraft               ? aircraft->burnCorrectionPct : 0;
    updated.status = MissionStatus::Completed;
    updated.signedFingerprint = dispatchFingerprint(updated);

    if (found->status != MissionStatus::Completed) saveTrackOf(missionId); // not when an old record is corrected
    const auto block = blockMinutes(record);
    const auto saved = persistMission(std::move(updated),
                                      tl("FLIGHT %1 COMPLETED: BLOCK %2, FUEL USED %3.").arg(found->missionCode, block ? formatDuration(*block) : QString("--")).arg(weightText(fuelUsedLbs(record)).toUpper()));
    if (missionId == m_trackedMissionId) {
        clearWatchForMissionEnd();
        saveLiveFlight(); // it is in the logbook now
        syncPluginLinkState();
        syncPluginMissionList();
        emit weatherWatchUpdated();
    }
    return saved;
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
    emit statusMessage(tl("SETTINGS SAVED."));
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
    emit statusMessage(tl("AIRLINE PROFILE SAVED."));
    return true;
}

void DispatchController::setDefaultCaptain(const QString& captainPic) {
    const QString trimmed = captainPic.trimmed();
    checkStore(m_store->saveSettings(trimmed, data().settings));
    syncModels();
    emit statusMessage(trimmed.isEmpty()
                           ? tl("DEFAULT CAPTAIN (PIC) CLEARED.")
                           : tl("DEFAULT CAPTAIN (PIC) SET TO: ") + trimmed);
}

bool DispatchController::exportBackup(const QString& filePath, QString* errorOut) {
    if (!m_store->exportBackupJson(filePath, errorOut)) return false;
    emit statusMessage(tl("BACKUP SAVED TO: ") + filePath);
    return true;
}

bool DispatchController::importBackup(const QString& filePath, QString* errorOut) {
    if (!m_store->importBackupJson(filePath, errorOut)) return false;
    m_history.clear();
    syncModels();
    emit statusMessage(tl("RESTORED BACKUP FROM: ") + filePath + tl(" (PREVIOUS DATA SAVED IN BACKUPS FOLDER)."));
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
    if (isMissionCodeTaken(m.missionCode, id)) return tl("another mission has the code %1 now.").arg(m.missionCode);
    for (const QString& airport : {m.departureAirportId, m.arrivalAirportId, m.alternateAirportId}) {
        if (!airport.isEmpty() && !findAirport(airport)) return tl("one of its airports was deleted.");
    }
    if (!m.aircraftId.isEmpty() && !findAircraft(m.aircraftId)) return tl("its aircraft was deleted.");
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
        if (other.id != wanted->id && other.tailNumber.compare(wanted->tailNumber, Qt::CaseInsensitive) == 0) return tl("another aircraft has its tail number now.");
    }
    Aircraft a = *wanted;
    return m_store->saveAircraft(a).error;
}

QString DispatchController::restore(const RecordChange<Airport>& change, bool undo) {
    const auto& wanted = undo ? change.before : change.after;
    if (!wanted) return m_store->deleteAirport((undo ? change.after : change.before)->id).error;
    if (const Airport* other = findAirportByIcao(wanted->icao); other && other->id != wanted->id) return tl("another airport has its ICAO code now.");
    Airport a = *wanted;
    return m_store->saveAirport(a).error;
}

bool DispatchController::reverse(bool undo) {
    auto change = m_history.take(undo);
    if (!change) return false;
    const QString text = change->groupText.isEmpty() ? change->text : change->groupText;
    QString error;
    while (change) {
        error = std::visit([&](const auto& what) { return restore(what, undo); }, change->what);
        if (!error.isEmpty()) break;
        const int group = change->group;
        m_history.keep(std::move(*change), undo);
        change = m_history.continues(group, undo) ? m_history.take(undo) : std::nullopt;
    }
    syncModels();
    fillMissingStands(); // an airport may be back as it was before its stands were read
    const QString label = undo ? tl("UNDO") : tl("REDO");
    emit statusMessage(error.isEmpty() ? QString("%1: %2.").arg(label, text.toUpper()) : tl("%1 NOT POSSIBLE (%2): %3").arg(label, text.toUpper(), error));
    return error.isEmpty();
}

} // namespace apron
