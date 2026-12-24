#include "JsonDataStore.h"
#include "domain/AviationCalc.h"
#include "domain/WeightBalance.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSysInfo>
#include <QUuid>
#include <algorithm>

namespace apron {

namespace {

constexpr int kBackupsToKeep = 10;

void sortAirports(QList<Airport>& airports) {
    std::sort(airports.begin(), airports.end(), [](const Airport& a, const Airport& b) { return a.icao < b.icao; });
}

void sortAircraft(QList<Aircraft>& aircraft) {
    std::sort(aircraft.begin(), aircraft.end(),
              [](const Aircraft& a, const Aircraft& b) { return a.tailNumber < b.tailNumber; });
}

} // namespace

JsonDataStore::JsonDataStore(const QString& filePath) : m_filePath(filePath), m_lock(filePath + ".lock") {
    m_lock.setStaleLockTime(0); // never too old: only the end of the program that made it frees the file
    reload();
}

bool JsonDataStore::ownsTheFile() {
    if (m_lock.isLocked()) return true;
    QDir().mkpath(QFileInfo(m_filePath).absolutePath());
    // Where no lock can be made, nothing can be saved either, and saving says why.
    return m_lock.tryLock(0) || m_lock.error() != QLockFile::LockFailedError;
}

QString JsonDataStore::makeId(const QString& prefix) {
    return prefix + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

QString JsonDataStore::nowIsoUtc() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
}

QString JsonDataStore::backupDirectory() const {
    return QFileInfo(m_filePath).absolutePath() + "/backups";
}

bool JsonDataStore::loadFile(const QString& path, AppData& out, QString* error) const {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = tl("JSON parse error: ") + err.errorString();
        return false;
    }
    return deserialize(doc.object(), out, error);
}

QString JsonDataStore::quarantineDamagedFile() const {
    const QFileInfo info(m_filePath);
    const QString target = QString("%1/%2.corrupt-%3.json")
                               .arg(info.absolutePath(), info.completeBaseName(),
                                    QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss"));
    return QFile::copy(m_filePath, target) ? target : QString{};
}

void JsonDataStore::writeDailyBackup() const {
    if (!QFile::exists(m_filePath)) return;
    QDir dir(backupDirectory());
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) return;

    const QString base = QFileInfo(m_filePath).completeBaseName();
    const QString today = QDateTime::currentDateTimeUtc().toString("yyyyMMdd");
    const QString target = dir.filePath(QString("%1-daily-%2.json").arg(base, today));
    if (!QFile::exists(target)) QFile::copy(m_filePath, target);

    // Keep the newest daily backups only (names sort by date). Restore safety copies
    // ("-before-restore-") are kept separately and never pruned.
    QStringList files = dir.entryList({base + "-daily-*.json"}, QDir::Files, QDir::Name);
    while (files.size() > kBackupsToKeep) {
        dir.remove(files.takeFirst());
    }
}

bool JsonDataStore::reload() {
    m_loadWarning.clear();
    m_readOnly = false;

    if (!ownsTheFile()) {
        // Only looks: no repair, no backup, no new file.
        AppData shown;
        m_data = loadFile(m_filePath, shown, nullptr) ? std::move(shown) : createSeedData();
        m_readOnly = true;
        m_loadWarning = tl("Apron Dispatch is already open with this data file:\n%1\n\n"
                                "Use the window that is open. This one is read-only: it shows the data as it is now, "
                                "and nothing you change here is saved.").arg(QDir::toNativeSeparators(m_filePath));
        qint64 pid = 0;
        QString host, program;
        if (m_lock.getLockInfo(&pid, &host, &program) && !host.isEmpty() && host != QSysInfo::machineHostName()) {
            m_loadWarning += tl("\n\nIt is open on the computer %1. If that computer stopped without closing the program, "
                                     "delete this file:\n%2").arg(host, QDir::toNativeSeparators(m_filePath + ".lock"));
        }
        return false;
    }

    if (!QFile::exists(m_filePath)) {
        m_data = createSeedData();
        QString err;
        if (!persist(m_filePath, &err)) {
            m_loadWarning = tl("Could not create the data file: ") + err;
        }
        return true;
    }

    AppData parsed;
    QString error;
    QFile probe(m_filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        // The file exists but cannot be read (locked, permissions). Never overwrite it.
        m_data = createSeedData();
        m_readOnly = true;
        m_loadWarning = tl("The data file could not be opened (%1).\n%2\n\n"
                                "Sample data is shown and nothing will be saved until the file can be read "
                                "and the application is restarted.")
                            .arg(probe.errorString(), m_filePath);
        return false;
    }
    probe.close();

    if (loadFile(m_filePath, parsed, &error)) {
        if (parsed.schemaVersion > AppData::kCurrentSchemaVersion) {
            m_data = std::move(parsed);
            m_readOnly = true;
            m_loadWarning = tl("The data file was written by a newer version of Apron Dispatch "
                                    "(schema %1). It is opened read-only so newer fields are not lost.")
                                .arg(m_data.schemaVersion);
            return false;
        }
        m_data = std::move(parsed);
        writeDailyBackup();
        return true;
    }

    // Damaged file: keep a copy before anything else touches it.
    const QString quarantined = quarantineDamagedFile();
    if (quarantined.isEmpty()) {
        m_data = createSeedData();
        m_readOnly = true;
        m_loadWarning = tl("The data file is damaged (%1) and a safety copy could not be made.\n%2\n\n"
                                "Sample data is shown read-only; the original file is untouched.")
                            .arg(error, m_filePath);
        return false;
    }

    // Try the newest daily backup before falling back to sample data.
    QDir dir(backupDirectory());
    const QString base = QFileInfo(m_filePath).completeBaseName();
    const QStringList backups = dir.entryList({base + "-daily-*.json"}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QString& name : backups) {
        AppData fromBackup;
        if (loadFile(dir.filePath(name), fromBackup, nullptr)) {
            m_data = std::move(fromBackup);
            QString err;
            persist(m_filePath, &err);
            m_loadWarning = tl("The data file was damaged (%1).\nIt was copied to:\n%2\n\n"
                                    "Data was restored from the backup %3. Changes made after that backup are only "
                                    "in the damaged copy.")
                                .arg(error, quarantined, name);
            return false;
        }
    }

    m_data = createSeedData();
    QString err;
    persist(m_filePath, &err);
    m_loadWarning = tl("The data file was damaged (%1) and no usable backup was found.\n"
                            "It was copied to:\n%2\n\nThe application started with sample data.")
                        .arg(error, quarantined);
    return false;
}

bool JsonDataStore::persist(const QString& targetPath, QString* errorOut) const {
    const QFileInfo info(targetPath);
    QDir().mkpath(info.absolutePath());

    QSaveFile out(targetPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut) *errorOut = out.errorString();
        return false;
    }

    const QJsonDocument doc(serialize(m_data));
    if (out.write(doc.toJson(QJsonDocument::Indented)) < 0) {
        if (errorOut) *errorOut = out.errorString();
        out.cancelWriting();
        return false;
    }
    if (!out.commit()) {
        if (errorOut) *errorOut = out.errorString();
        return false;
    }
    return true;
}

StoreResult JsonDataStore::commit() {
    if (m_readOnly) {
        return {false, tl("The data store is read-only for this session (see the warning shown at startup). "
                       "The change is visible now but was not saved.")};
    }
    QString err;
    if (!persist(m_filePath, &err)) {
        return {false, tl("Could not write %1: %2").arg(m_filePath, err)};
    }
    return {};
}

void JsonDataStore::upsertAirport(Airport& airport, const QString& now) {
    airport.icao = airport.icao.trimmed().toUpper();
    airport.iata = airport.iata.trimmed().toUpper();
    airport.updatedAt = now;
    if (!airport.id.isEmpty()) {
        for (auto& existing : m_data.airports) {
            if (existing.id == airport.id) {
                airport.createdAt = existing.createdAt;
                existing = airport;
                return;
            }
        }
    }
    if (airport.id.isEmpty()) airport.id = makeId("apt");
    if (airport.createdAt.isEmpty()) airport.createdAt = now;
    m_data.airports.append(airport);
}

StoreResult JsonDataStore::saveAirport(Airport& airport) {
    upsertAirport(airport, nowIsoUtc());
    sortAirports(m_data.airports);
    return commit();
}

StoreResult JsonDataStore::saveAirports(QList<Airport>& airports) {
    const QString now = nowIsoUtc();
    for (auto& a : airports) upsertAirport(a, now);
    sortAirports(m_data.airports);
    return commit();
}

DeleteResult JsonDataStore::deleteAirport(const QString& id) {
    for (const auto& m : m_data.missions) {
        if (m.departureAirportId == id || m.arrivalAirportId == id || m.alternateAirportId == id ||
            m.postFlight.landedAirportId == id) {
            return {false, tl("Cannot delete this airport because mission %1 uses it as departure, "
                                   "arrival or alternate, or landed there.").arg(m.missionCode)};
        }
    }
    m_data.airports.erase(
        std::remove_if(m_data.airports.begin(), m_data.airports.end(),
                       [&](const Airport& a) { return a.id == id; }),
        m_data.airports.end());
    return commit();
}

StoreResult JsonDataStore::saveAircraft(Aircraft& aircraft) {
    const QString now = nowIsoUtc();
    aircraft.tailNumber = aircraft.tailNumber.trimmed().toUpper();
    aircraft.homeBaseIcao = aircraft.homeBaseIcao.trimmed().toUpper();
    aircraft.updatedAt = now;

    bool updated = false;
    if (!aircraft.id.isEmpty()) {
        for (auto& existing : m_data.aircraft) {
            if (existing.id == aircraft.id) {
                aircraft.createdAt = existing.createdAt;
                existing = aircraft;
                updated = true;
                break;
            }
        }
    }
    if (!updated) {
        if (aircraft.id.isEmpty()) aircraft.id = makeId("ac"); // a deleted aircraft comes back under its id
        if (aircraft.createdAt.isEmpty()) aircraft.createdAt = now;
        for (auto& item : aircraft.maintenance) {
            if (item.id.isEmpty()) item.id = makeId("mx");
        }
        m_data.aircraft.append(aircraft);
    }
    for (auto& existing : m_data.aircraft) {
        if (existing.id != aircraft.id) continue;
        for (auto& item : existing.maintenance) {
            if (item.id.isEmpty()) item.id = makeId("mx");
        }
        aircraft.maintenance = existing.maintenance;
    }
    sortAircraft(m_data.aircraft);
    return commit();
}

DeleteResult JsonDataStore::deleteAircraft(const QString& id) {
    for (const auto& m : m_data.missions) {
        if (m.aircraftId == id) {
            return {false, tl("Cannot delete this aircraft because it is assigned to mission %1.")
                               .arg(m.missionCode)};
        }
    }
    m_data.aircraft.erase(
        std::remove_if(m_data.aircraft.begin(), m_data.aircraft.end(),
                       [&](const Aircraft& a) { return a.id == id; }),
        m_data.aircraft.end());
    return commit();
}

StoreResult JsonDataStore::saveMission(Mission& mission) {
    const QString now = nowIsoUtc();
    mission.missionCode = mission.missionCode.trimmed().toUpper();
    mission.updatedAt = now;

    for (auto& p : mission.passengers) {
        if (p.id.isEmpty()) p.id = makeId("pax");
    }

    if (!mission.id.isEmpty()) {
        for (auto& existing : m_data.missions) {
            if (existing.id == mission.id) {
                mission.createdAt = existing.createdAt;
                existing = mission;
                return commit();
            }
        }
    }

    if (mission.id.isEmpty()) mission.id = makeId("msn");
    if (mission.createdAt.isEmpty()) mission.createdAt = now;
    m_data.missions.prepend(mission);
    return commit();
}

DeleteResult JsonDataStore::deleteMission(const QString& id) {
    m_data.missions.erase(
        std::remove_if(m_data.missions.begin(), m_data.missions.end(),
                       [&](const Mission& m) { return m.id == id; }),
        m_data.missions.end());
    return commit();
}

StoreResult JsonDataStore::saveSettings(const QString& defaultCaptain, const DispatchSettings& settings) {
    m_data.defaultCaptain = defaultCaptain.trimmed();
    m_data.settings = settings;
    m_data.settings.dispatcherName = settings.dispatcherName.trimmed();
    m_data.settings.dispatcherLicense = settings.dispatcherLicense.trimmed();
    m_data.settings.stationId = settings.stationId.trimmed().toUpper();
    return commit();
}

StoreResult JsonDataStore::saveCrew(const QList<CrewMember>& crew) {
    m_data.crew = crew;
    return commit();
}

bool JsonDataStore::exportBackupJson(const QString& filePath, QString* errorOut) const {
    return persist(filePath, errorOut);
}

bool JsonDataStore::importBackupJson(const QString& filePath, QString* errorOut) {
    if (m_readOnly) {
        if (errorOut) *errorOut = tl("The data store is read-only for this session.");
        return false;
    }
    AppData imported;
    QString error;
    if (!loadFile(filePath, imported, &error)) {
        if (errorOut) *errorOut = tl("Selected file is not a valid Apron Dispatch backup: ") + error;
        return false;
    }
    if (imported.schemaVersion > AppData::kCurrentSchemaVersion) {
        if (errorOut) *errorOut = tl("This backup was made by a newer version of Apron Dispatch.");
        return false;
    }

    // Safety copy of the current data before it is replaced.
    const QFileInfo info(m_filePath);
    const QString safety = QString("%1/%2-before-restore-%3.json")
                               .arg(backupDirectory(), info.completeBaseName(),
                                    QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss"));
    QDir().mkpath(backupDirectory());
    if (!persist(safety, &error)) {
        if (errorOut) *errorOut = tl("Could not save a safety copy of the current data first: ") + error;
        return false;
    }

    AppData previous = m_data;
    m_data = std::move(imported);
    if (!persist(m_filePath, errorOut)) {
        m_data = std::move(previous);
        return false;
    }
    return true;
}

} // namespace apron
