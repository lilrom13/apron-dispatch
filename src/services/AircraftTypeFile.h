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

struct AircraftTypes {
    QList<PerformanceTables> types;
    QStringList problems; // files that are not used, and why
};

// Every *.json file of a folder, in order of file name. When two files cover the same ICAO type, the first is used.
AircraftTypes loadAircraftTypes(const QString& folder);

} // namespace apron
