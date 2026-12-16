#pragma once

#include "domain/Models.h"
#include <QString>
#include <optional>

namespace apron {

struct LnmPlanParseResult {
    ProposedRoute route;
    // Airport stubs extracted from the plan's departure/destination/alternate waypoints
    // (useful to auto-register missing airports in the local directory)
    std::optional<RouteWaypoint> departureAirport;
    std::optional<RouteWaypoint> destinationAirport;
    std::optional<RouteWaypoint> alternateAirport;
};

/**
 * Parses Little Navmap native .lnmpln XML flight plan files (v1.0 - v1.2+).
 */
std::optional<LnmPlanParseResult> parseLnmPlanXml(
    const QByteArray& xmlBytes,
    const QString& sourceFilePath = {},
    QString* errorOut = nullptr
);

std::optional<LnmPlanParseResult> loadLnmPlanFile(
    const QString& filePath,
    QString* errorOut = nullptr
);

} // namespace apron
