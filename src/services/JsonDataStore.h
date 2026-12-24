#pragma once

#include "DataStore.h"
#include "domain/Language.h"
#include <QJsonObject>
#include <QLockFile>

namespace apron {

class JsonDataStore : public IDataStore {
public:
    explicit JsonDataStore(const QString& filePath);

    QString backendName() const override { return tl("LOCAL JSON"); }
    QString storageLocation() const override { return m_filePath; }

    const AppData& data() const override { return m_data; }
    bool reload() override;

    QString loadWarning() const override { return m_loadWarning; }
    bool isReadOnly() const override { return m_readOnly; }

    StoreResult saveAirport(Airport& airport) override;
    StoreResult saveAirports(QList<Airport>& airports) override;
    DeleteResult deleteAirport(const QString& id) override;

    StoreResult saveAircraft(Aircraft& aircraft) override;
    DeleteResult deleteAircraft(const QString& id) override;

    StoreResult saveMission(Mission& mission) override;
    DeleteResult deleteMission(const QString& id) override;

    StoreResult saveSettings(const QString& defaultCaptain, const DispatchSettings& settings) override;
    StoreResult saveCrew(const QList<CrewMember>& crew) override;

    bool exportBackupJson(const QString& filePath, QString* errorOut = nullptr) const override;
    bool importBackupJson(const QString& filePath, QString* errorOut = nullptr) override;

    // Folder holding the rolling daily backups (newest 10 are kept).
    QString backupDirectory() const;

    static AppData createSeedData(); // SeedData.cpp

    // The file format: DataFileFormat.cpp
    static QJsonObject serialize(const AppData& data);
    // Parses and migrates to the current schema. Returns false if the document is not
    // a Apron Dispatch data file; *error says why.
    static bool deserialize(const QJsonObject& root, AppData& outData, QString* error = nullptr);
    static void migrate(AppData& data);

private:
    bool persist(const QString& targetPath, QString* errorOut = nullptr) const;
    StoreResult commit();
    bool loadFile(const QString& path, AppData& out, QString* error) const;
    void writeDailyBackup() const;
    QString quarantineDamagedFile() const;
    void upsertAirport(Airport& airport, const QString& now);
    static QString makeId(const QString& prefix);
    static QString nowIsoUtc();

    bool ownsTheFile(); // false while another copy of the program has it open

    QString m_filePath;
    QLockFile m_lock; // held as long as the program runs: each save writes the whole file
    AppData m_data;
    QString m_loadWarning;
    bool m_readOnly = false;
};

} // namespace apron
