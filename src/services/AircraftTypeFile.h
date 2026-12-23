#pragma once

#include "domain/PerformanceTables.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

// Reads an aircraft file (JSON, described in docs/wiki/Aircraft-Files.md). The whole file is checked, and the error
// names the table and row, so a mistake in one number never ends up in a briefing.
std::optional<PerformanceTables> readAircraftType(const QByteArray& json, QString* errorOut = nullptr);

// The tables that a file can have, with their columns
enum class AircraftFileCell { Text, Flag, Number };
struct AircraftFileColumn {
    QString name;
    AircraftFileCell kind = AircraftFileCell::Number;
    bool needed = true;
    bool mayBeEmpty = false; // the chart has no figure there
};
struct AircraftFileTable {
    QString section;
    QList<AircraftFileColumn> columns;
};
const QList<AircraftFileTable>& aircraftFileTables();

struct AircraftTypes {
    QList<PerformanceTables> types;
    QStringList problems; // files that are not used, and why
};

// Every *.json file of the folders, in the order of the folders and then of the file names. When two files cover the
// same ICAO type, the first is used. A copy of the same file in a later folder is skipped without a word.
AircraftTypes loadAircraftTypes(const QStringList& folders);

} // namespace apron
