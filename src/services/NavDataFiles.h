#pragma once

#include "domain/RouteFinder.h"

namespace apron {

// One file of X-Plane's navigation data; the one that the user has bought goes before X-Plane's own.
QByteArray readNavDataFile(const QString& xplaneFolder, const QString& file, qint64 maxBytes);
QByteArray readCifp(const QString& xplaneFolder, const QString& icao);

NavData loadNavData(const QString& xplaneFolder); // empty when a file is missing

} // namespace apron
