// Part of DispatchController: airports, runways, stands, the fleet, its maintenance and the aircraft files.
#include "DispatchController.h"
#include "domain/TechnicalLog.h"
#include "domain/AviationCalc.h"
#include "domain/Checklist.h"
#include "domain/AircraftSpec.h"
#include "domain/FuelPlanner.h"
#include "services/RunwayDatabase.h"
#include "services/XPlaneAirportParser.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QSaveFile>
#include <QThread>
#include <QUuid>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <utility>

namespace apron {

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

const QList<Airfield>& DispatchController::airfields() const {
    if (const QDateTime changed = QFileInfo(runwayCachePath()).lastModified(); changed.isValid() && changed != m_airfieldsFrom) {
        if (QFile f(runwayCachePath()); f.open(QIODevice::ReadOnly)) m_airfields = parseAirfields(f.readAll());
        m_airfieldsFrom = changed;
    }
    return m_airfields;
}

QHash<QString, StationWeather> DispatchController::xplaneReportsFor(const QSet<QString>& icaos) const {
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    const bool realWeather = !isXPlaneConnected() || st.weatherSource < 0 || st.weatherSource == 1;
    if (!realWeather) return {}; // X-Plane's reports are of the real weather
    return m_xplaneWxReader.reportsFor(data().settings.xplaneFolder, icaos, xplaneWeatherTimeUtc());
}

QList<NearbyAirport> DispatchController::airportsNear(NearbyRequest request, const Aircraft* aircraft) const {
    constexpr int kAnyRunwayFt = 3000;
    if (request.minRunwayFt <= 0) {
        const auto ac = effectiveAircraft(aircraft, performanceTablesFor(aircraft));
        request.minRunwayFt = ac && ac->minRunwayFt > 0 ? ac->minRunwayFt : kAnyRunwayFt;
    }
    QList<NearbyAirport> out = nearbyAirports(airfields(), data().airports, request);
    QSet<QString> icaos;
    for (const NearbyAirport& a : out) icaos.insert(a.field.icao);
    const auto reports = xplaneReportsFor(icaos);
    for (NearbyAirport& a : out) a.weather = reports.value(a.field.icao);
    return out;
}

QList<NearbyAirport> DispatchController::airportsAroundAircraft() const {
    if (!isXPlaneConnected()) return {};
    const XPlaneAircraftState& st = m_xplane->aircraftState();
    const auto mission = findMission(m_trackedMissionId);
    const Aircraft* own = mission ? findAircraft(mission->aircraftId) : nullptr;
    // The window and every tablet ask for it: once for some seconds and about two miles
    const QString key = QString("%1 %2 %3 %4").arg(std::lround(st.latitude * 30.0)).arg(std::lround(st.longitude * 30.0))
                            .arg(QDateTime::currentSecsSinceEpoch() / 10).arg(own ? own->id : QString());
    if (key == m_aroundKey) return m_around;
    NearbyRequest request;
    request.latitude = st.latitude;
    request.longitude = st.longitude;
    m_around = airportsNear(request, own);
    if (own) {
        const PerformanceTables* tables = performanceTablesFor(own);
        const Aircraft ac = effectiveAircraft(*own, tables);
        for (NearbyAirport& a : m_around) {
            const AlternateLeg leg = planAlternateLeg(ac, tables, std::max(1, static_cast<int>(std::lround(a.distanceNm))), categoryFuel(ac.category).burnLph,
                                                      mission->antiIce);
            a.minutes = leg.minutes;
            a.fuelLeftLbs = static_cast<int>(std::lround(st.fuelTotalLbs)) - leg.fuelLbs;
        }
    }
    m_aroundKey = key;
    return m_around;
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

void DispatchController::saveNotices(const QHash<QString, QList<AirportNotice>>& byIcao) {
    const ChangeHistory::Together together(m_history, "Airport Notices");
    QList<Airport> changed;
    for (auto it = byIcao.cbegin(); it != byIcao.cend(); ++it) {
        const Airport* a = findAirportByIcao(it.key());
        if (!a || (a->notices.isEmpty() && it.value().isEmpty())) continue;
        RecordChange<Airport> change{*a, *a};
        change.after->notices = it.value();
        changed << *change.after;
        m_history.add({"Notices " + a->icao, change});
    }
    if (changed.isEmpty()) return;
    checkStore(m_store->saveAirports(changed));
    syncModels();
    QStringList icaos;
    for (const Airport& a : changed) icaos << a.icao;
    emit statusMessage("NOTICES SAVED: " + icaos.join(", ") + ".");
}

int DispatchController::addNotices(const QList<NoticeOf>& notices) {
    QHash<QString, QList<AirportNotice>> added, all;
    for (const NoticeOf& n : notices) added[n.icao] << n.notice;
    for (auto it = added.cbegin(); it != added.cend(); ++it) {
        if (const Airport* a = findAirportByIcao(it.key())) all[it.key()] = mergeNotices(a->notices, it.value(), QDateTime::currentDateTimeUtc());
    }
    saveNotices(all);
    return static_cast<int>(all.size());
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
    if (change.before) {
        m_history.add({"Delete " + change.before->icao, change});
        m_withoutStands.remove(change.before->icao.trimmed().toUpper()); // looked up again if it comes back
    }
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
            incoming.frequencies = existing->frequencies;
            incoming.landingAids = existing->landingAids;
            incoming.notices = existing->notices;
            incoming.timeZone = existing->timeZone;
            incoming.openingHours = existing->openingHours;
            incoming.fuelPricePerGal = existing->fuelPricePerGal;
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
    return loadXPlaneAirports(m_store->data().settings.xplaneFolder, {code}, errorOut).value(code).stands;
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
    const auto found = loadXPlaneAirports(m_store->data().settings.xplaneFolder, icaos, &err);
    if (!err.isEmpty() && found.isEmpty()) {
        res.error = err;
        return res;
    }

    QList<Airport> updated;
    for (Airport& a : targets) {
        const QString code = a.icao.trimmed().toUpper();
        const auto it = found.constFind(code);
        if (it != found.constEnd() && !it->stands.isEmpty()) {
            a.parkingSpots = it->stands;
            if (!it->frequencies.isEmpty()) a.frequencies = it->frequencies;
            if (!it->landingAids.isEmpty()) a.landingAids = it->landingAids;
            updated.append(a);
            ++res.airportsUpdated;
            res.spots += it->stands.size();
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
        if ((a.parkingSpots.isEmpty() || a.frequencies.isEmpty()) && !code.isEmpty() && !m_withoutStands.contains(code)) icaos.insert(code);
    }
    if (icaos.isEmpty()) return;

    struct Loaded {
        QHash<QString, XPlaneAirport> found;
        QString error;
    };
    const auto loaded = std::make_shared<Loaded>();
    const QString folder = m_store->data().settings.xplaneFolder;
    m_standsThread = QThread::create([loaded, folder, icaos]() {
        loaded->found = loadXPlaneAirports(folder, icaos, &loaded->error);
    });
    connect(m_standsThread, &QThread::finished, this, [this, loaded, folder, icaos]() {
        m_standsThread->deleteLater();
        m_standsThread = nullptr;
        applyLoadedStands(folder, icaos, loaded->found, loaded->error);
    });
    m_standsThread->start(QThread::LowPriority);
}

void DispatchController::applyLoadedStands(const QString& folder, const QSet<QString>& icaos,
                                           const QHash<QString, XPlaneAirport>& found, const QString& error) {
    if (folder != m_store->data().settings.xplaneFolder) return fillMissingStands(); // from the wrong X-Plane
    if (!error.isEmpty()) {
        emit statusMessage("PARKING STANDS NOT ADDED: " + error); // tried again with the next airport
        return;
    }
    for (const QString& code : icaos) {
        const XPlaneAirport a = found.value(code);
        if (a.stands.isEmpty() || a.frequencies.isEmpty()) m_withoutStands.insert(code);
    }
    // The directory as it is now: an airport may have been edited or deleted in the meantime
    QList<Airport> changed;
    int stands = 0, radios = 0, withStands = 0;
    for (Airport a : m_store->data().airports) {
        const auto it = found.constFind(a.icao.trimmed().toUpper());
        if (it == found.constEnd()) continue;
        const bool newStands = a.parkingSpots.isEmpty() && !it->stands.isEmpty();
        const bool newRadio = (a.frequencies.isEmpty() && !it->frequencies.isEmpty()) || (a.landingAids.isEmpty() && !it->landingAids.isEmpty());
        if (!newStands && !newRadio) continue;
        if (newStands) {
            a.parkingSpots = it->stands;
            stands += static_cast<int>(it->stands.size());
            ++withStands;
        }
        if (newRadio) {
            a.frequencies = it->frequencies;
            a.landingAids = it->landingAids;
            ++radios;
        }
        changed.append(a);
    }
    if (!changed.isEmpty()) {
        checkStore(m_store->saveAirports(changed));
        syncModels();
        QStringList added;
        if (stands > 0) added << QString("%1 PARKING STANDS ADDED TO %2 AIRPORT(S)").arg(stands).arg(withStands);
        if (radios > 0) added << QString("RADIO FREQUENCIES ADDED TO %1").arg(radios);
        emit statusMessage(added.join(", ") + " FROM X-PLANE.");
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

std::optional<Aircraft> DispatchController::saveDefect(const QString& aircraftId, Defect defect, QString* errorOut) {
    const Aircraft* found = findAircraft(aircraftId);
    defect.text = defect.text.simplified();
    if (!found || defect.text.isEmpty()) {
        if (errorOut) *errorOut = found ? "Describe the defect." : "Aircraft not found.";
        return std::nullopt;
    }
    Aircraft ac = *found;
    if (defect.reportedOn.isEmpty()) defect.reportedOn = today().toString(Qt::ISODate);
    const auto known = std::find_if(ac.defects.begin(), ac.defects.end(), [&](const Defect& d) { return !defect.id.isEmpty() && d.id == defect.id; });
    if (known != ac.defects.end()) {
        *known = defect;
    } else {
        if (defect.id.isEmpty()) defect.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        ac.defects.append(defect);
    }
    const auto saved = saveAircraft(ac, errorOut);
    if (saved) emit statusMessage(QString("TECHNICAL LOG OF %1: %2.").arg(ac.tailNumber, defectText(defect, today())));
    return saved;
}

QList<LogbookEntry> DispatchController::logbook() const {
    return buildLogbook(data());
}

// ---- Aircraft files -----------------------------------------------------------------------------

const PerformanceTables* DispatchController::performanceTablesFor(const Aircraft* aircraft) const {
    return performanceTablesFor(aircraft, aircraft ? aircraft->burnCorrectionPct : 0);
}

const PerformanceTables* DispatchController::performanceTablesFor(const Aircraft* aircraft, int burnCorrectionPct) const {
    const PerformanceTables* file = findPerformanceTables(m_aircraftFiles.types, aircraft);
    if (!file || burnCorrectionPct == 0) return file;
    // identity() changes with the content of the file, so a copy made once stays right
    const auto key = std::pair(file->identity(), burnCorrectionPct);
    auto it = m_correctedTables.find(key);
    if (it == m_correctedTables.end()) it = m_correctedTables.emplace(key, withBurnCorrection(*file, burnCorrectionPct)).first;
    return &it->second;
}

namespace {

// Its own text, else that of another aircraft of the same type, with a note saying whose it is
std::pair<QString, QString> textOfType(const QList<Aircraft>& fleet, const Aircraft* aircraft, QString Aircraft::*text, const QString& what) {
    if (!aircraft) return {};
    if (!(aircraft->*text).trimmed().isEmpty()) return {aircraft->*text, {}};
    if (aircraft->icaoType.isEmpty()) return {};
    for (const Aircraft& other : fleet) {
        if (other.icaoType.compare(aircraft->icaoType, Qt::CaseInsensitive) != 0 || (other.*text).trimmed().isEmpty()) continue;
        return {other.*text, QString("The %1 of %2, the same type.").arg(what, other.tailNumber)};
    }
    return {};
}

} // namespace

std::pair<QString, QString> DispatchController::checklistsFor(const Aircraft* aircraft) const {
    const auto found = textOfType(data().aircraft, aircraft, &Aircraft::checklists, "checklists");
    if (!found.first.isEmpty()) return found;
    return {standardChecklists(), "Standard checklists for any aircraft. Write those of yours in the aircraft window, under Checklists."};
}

std::pair<QString, QString> DispatchController::emergencyChecklistsFor(const Aircraft* aircraft) const {
    if (aircraft && !aircraft->emergencyChecklists.trimmed().isEmpty()) return {aircraft->emergencyChecklists, {}};
    if (const PerformanceTables* file = performanceTablesFor(aircraft); file && !file->emergencyChecklists.isEmpty()) {
        return {file->emergencyChecklists, QString("From the aircraft file %1.").arg(file->name)};
    }
    return textOfType(data().aircraft, aircraft, &Aircraft::emergencyChecklists, "emergency checklists");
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

bool DispatchController::saveAircraftFile(const QString& path, const QByteArray& json, QString* errorOut) {
    const QString folder = QFileInfo(path).path();
    QString error;
    QSaveFile out(path);
    if (!QDir().mkpath(folder)) error = "Could not create the folder " + QDir::toNativeSeparators(folder);
    else if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size() || !out.commit()) error = out.errorString();
    if (!error.isEmpty()) {
        if (errorOut) *errorOut = error;
        return false;
    }
    reloadAircraftFiles();
    return true;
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
    type->fileName = target.fileName();
    if (!saveAircraftFile(target.filePath(), json, errorOut)) return std::nullopt;
    emit statusMessage("AIRCRAFT FILE ADDED: " + type->name.toUpper());
    return type;
}

} // namespace apron
