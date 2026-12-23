#pragma once

#include <QString>
#include <optional>

namespace apron {

// In statute miles, from what a METAR or a weather service writes: "9999", "0800", "P6SM", "1 1/2 SM", "6+", "CAVOK".
std::optional<double> visibilitySm(const QString& text);

} // namespace apron
