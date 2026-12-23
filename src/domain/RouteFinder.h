#pragma once

#include "Models.h"
#include "NavData.h"

// Makes a route from X-Plane's navigation data: along the airways, or from a text that the user types.

namespace apron {

inline constexpr const char* kOwnRoute = "Apron Dispatch"; // ProposedRoute::origin

struct RouteRequest {
    Airport departure;
    Airport arrival;
    QString departureRunway; // "04L", empty = not chosen
    QString arrivalRunway;
    int cruiseFt = 0; // 0 = airways of any level
    QList<ProcedureEnd> departures; // for the runways above
    QList<ProcedureEnd> arrivals;
};

// The shortest way that stays on airways where it can. None without navigation data.
std::optional<ProposedRoute> findRoute(const NavData& nav, const RouteRequest& request);

struct TypedRoute {
    ProposedRoute route;  // hasRoute = false when something is wrong
    QString error;        // in words for the user
};
// "NOVA1A NOVAN UM133 ABUDA DCT 47N005E SALE2P", with or without the airports, levels and speeds
TypedRoute readRoute(const NavData& nav, const RouteRequest& request, const QString& text);

// The points and airways in one line, with the names of the departure and the arrival
QString routeText(const ProposedRoute& route);

} // namespace apron
