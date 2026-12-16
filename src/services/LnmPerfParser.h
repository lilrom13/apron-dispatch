#pragma once

#include "domain/Models.h"
#include <QString>
#include <optional>

namespace apron {

/**
 * Parses Little Navmap (.lnmperf) XML aircraft performance profiles into an Aircraft struct.
 */
std::optional<Aircraft> parseLnmPerfXml(const QByteArray& xmlBytes, QString* errorOut = nullptr);
std::optional<Aircraft> loadLnmPerfFile(const QString& filePath, QString* errorOut = nullptr);

} // namespace apron
