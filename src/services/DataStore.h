#pragma once

#include "domain/Models.h"
#include <QList>
#include <QString>

namespace apron {

struct StoreResult {
    bool ok = true;
    QString error;
};
using DeleteResult = StoreResult;

/**
 * Abstract repository interface so local JSON persistence can be swapped
 * for Qt SQL (SQLite / PostgreSQL via QSqlDatabase) later without changing UI code.
 *
 * Every save updates the passed entity in place (id, timestamps) and reports whether
 * it reached disk. A store that could not read its file safely is read-only:
 * saves fail instead of overwriting data that may still be recoverable.
 */
class IDataStore {
public:
    virtual ~IDataStore() = default;

    virtual QString backendName() const = 0;
    virtual QString storageLocation() const = 0;

    virtual const AppData& data() const = 0;
    virtual bool reload() = 0;

    // Set when the last load had to fall back (damaged file, newer schema, unreadable).
    virtual QString loadWarning() const = 0;
    virtual bool isReadOnly() const = 0;

    virtual StoreResult saveAirport(Airport& airport) = 0;
    virtual StoreResult saveAirports(QList<Airport>& airports) = 0; // one write for bulk imports
    virtual DeleteResult deleteAirport(const QString& id) = 0;

    virtual StoreResult saveAircraft(Aircraft& aircraft) = 0;
    virtual DeleteResult deleteAircraft(const QString& id) = 0;

    virtual StoreResult saveMission(Mission& mission) = 0;
    virtual DeleteResult deleteMission(const QString& id) = 0;

    virtual StoreResult saveSettings(const QString& defaultCaptain, const DispatchSettings& settings) = 0;
    virtual StoreResult saveCrew(const QList<CrewMember>& crew) = 0; // replaces the whole list

    virtual bool exportBackupJson(const QString& filePath, QString* errorOut = nullptr) const = 0;
    virtual bool importBackupJson(const QString& filePath, QString* errorOut = nullptr) = 0;
};

} // namespace apron
