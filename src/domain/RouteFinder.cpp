#include "RouteFinder.h"
#include "Geo.h"
#include "Language.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace apron {

namespace {
constexpr double kUsualDirectNm = 100.0;   // how far apart two airways may be
constexpr double kLongestDirectNm = 2500.0; // where there is no airway, as over an ocean
constexpr double kDirectFactor = 1.1, kDirectExtraNm = 5.0; // a direct leg counts as longer: airways come first
constexpr double kAirwayChangeNm = 2.0;     // so the route stays easy to read
constexpr double kHurry = 1.05;             // looks ahead a little more than is exact, which is several times quicker
constexpr double kProcedureReachNm = 180.0; // a procedure that begins or ends further away is a mistake in the data

struct Step {
    int point = -1;
    int airway = -1; // that leads to it, -1 = direct
};

struct Gate { // where the route leaves the departure or reaches the arrival
    int point = -1;
    double nm = 0.0;
    double cost = 0.0;
    QString procedure;
};

QList<Gate> gatesOf(const NavData& nav, const Airport& airport, const QList<ProcedureEnd>& procedures) {
    const BallPoint here = BallPoint::of(airport.latitude, airport.longitude);
    QList<Gate> out;
    for (const ProcedureEnd& p : procedures) {
        const int point = nav.find(p.ident, p.region);
        const double nm = point < 0 ? kProcedureReachNm + 1.0 : here.nmTo(nav.place(point));
        if (nm <= kProcedureReachNm) out.append({point, nm, nm, p.procedure});
    }
    for (const double reach : {kUsualDirectNm, 400.0, kLongestDirectNm}) {
        if (!out.isEmpty()) break;
        for (const int point : nav.onAirwaysNear(airport.latitude, airport.longitude, reach)) {
            const double nm = here.nmTo(nav.place(point));
            out.append({point, nm, nm * kDirectFactor + kDirectExtraNm, {}});
        }
    }
    return out;
}

struct Found {
    QList<Step> steps; // from the first gate to the last
    QString sid, star;
    double nm = 0.0;
};

// A* over the airways, with direct legs between them
std::optional<Found> search(const NavData& nav, const RouteRequest& r) {
    const QList<Gate> starts = gatesOf(nav, r.departure, r.departures);
    const QList<Gate> ends = gatesOf(nav, r.arrival, r.arrivals);
    if (starts.isEmpty() || ends.isEmpty()) return std::nullopt;

    struct Reached {
        double cost = std::numeric_limits<double>::max();
        int from = -1;
        int airway = -1;
        bool done = false;
    };
    QHash<int, Reached> reached;
    QHash<int, double> endCost; // the arrival from this point
    for (const Gate& g : ends) {
        const auto it = endCost.constFind(g.point);
        if (it == endCost.constEnd() || g.cost < *it) endCost.insert(g.point, g.cost);
    }
    using Open = std::pair<double, int>; // expected total, point; -1 = the arrival
    std::priority_queue<Open, std::vector<Open>, std::greater<>> open;
    const BallPoint goal = BallPoint::of(r.arrival.latitude, r.arrival.longitude);
    const auto left = [&](int p) { return nav.place(p).nmTo(goal); };
    const auto offer = [&](int p, double cost, int from, int airway) {
        Reached& at = reached[p];
        if (at.done || cost >= at.cost) return;
        at.cost = cost;
        at.from = from;
        at.airway = airway;
        open.emplace(cost + left(p) * kHurry, p);
    };
    for (const Gate& g : starts) offer(g.point, g.cost, -1, -1);

    const int fl = r.cruiseFt / 100;
    double best = std::numeric_limits<double>::max();
    int last = -1;
    while (!open.empty()) {
        const auto [expected, p] = open.top();
        open.pop();
        if (expected >= best) break;
        Reached& at = reached[p];
        if (at.done) continue;
        at.done = true;
        const double cost = at.cost;
        const int cameOn = at.airway;
        if (const auto end = endCost.constFind(p); end != endCost.constEnd() && cost + *end < best) {
            best = cost + *end;
            last = p;
        }
        for (const AirwayLeg& leg : nav.legsFrom(p)) {
            if (fl > 0 && (fl < leg.lowestFl || (leg.highestFl > 0 && fl > leg.highestFl))) continue;
            offer(leg.to, cost + nav.place(p).nmTo(nav.place(leg.to)) + (leg.airway == cameOn ? 0.0 : kAirwayChangeNm), p, leg.airway);
        }
        // Direct to what is ahead; far away only when nothing is near, and to the arrival from there at any distance
        const double leftHere = left(p);
        const auto direct = [&](double reachNm, double leastProgress) {
            bool any = false;
            for (const int to : nav.onAirwaysNear(nav.point(p).lat, nav.point(p).lon, reachNm)) {
                const double nm = nav.place(p).nmTo(nav.place(to));
                if (to == p || leftHere - left(to) < nm * leastProgress) continue;
                offer(to, cost + nm * kDirectFactor + kDirectExtraNm, p, -1);
                any = true;
            }
            return any;
        };
        const bool gap = !direct(kUsualDirectNm, 0.3);
        if (gap) direct(kLongestDirectNm, 0.8);
        for (const Gate& g : ends) {
            const double nm = nav.place(p).nmTo(nav.place(g.point));
            if (g.point != p && (gap || nm <= kUsualDirectNm)) offer(g.point, cost + nm * kDirectFactor + kDirectExtraNm, p, -1);
        }
    }
    if (last < 0) return std::nullopt;

    Found out;
    for (int p = last; p >= 0; p = reached.value(p).from) out.steps.prepend({p, reached.value(p).airway});
    const auto nearest = [](const QList<Gate>& gates, int point) {
        const Gate* g = nullptr;
        for (const Gate& one : gates) if (one.point == point && (!g || one.cost < g->cost)) g = &one;
        return *g;
    };
    const Gate from = nearest(starts, out.steps.first().point), to = nearest(ends, last);
    out.sid = from.procedure;
    out.star = to.procedure;
    out.nm = from.nm + to.nm;
    for (qsizetype i = 1; i < out.steps.size(); ++i) out.nm += nav.place(out.steps[i - 1].point).nmTo(nav.place(out.steps[i].point));
    return out;
}

RouteWaypoint airportPoint(const Airport& a) {
    RouteWaypoint w;
    w.ident = a.icao;
    w.name = a.name;
    w.type = "AIRPORT";
    w.latitude = a.latitude;
    w.longitude = a.longitude;
    return w;
}

ProposedRoute routeAlong(const NavData& nav, const RouteRequest& r, const QList<Step>& steps, const QString& sid, const QString& star) {
    ProposedRoute route;
    route.hasRoute = true;
    route.origin = kOwnRoute;
    route.cruisingAltFt = r.cruiseFt;
    route.departureIdent = r.departure.icao;
    route.destinationIdent = r.arrival.icao;
    route.departureRunway = r.departureRunway;
    route.destinationRunway = r.arrivalRunway;
    route.sid = sid;
    route.star = star;
    route.waypoints << airportPoint(r.departure);
    for (const Step& s : steps) {
        const NavPoint& p = nav.point(s.point);
        RouteWaypoint w;
        w.ident = p.ident;
        w.type = p.type;
        w.airway = nav.airwayName(s.airway);
        w.latitude = p.lat;
        w.longitude = p.lon;
        route.waypoints << w;
    }
    route.waypoints << airportPoint(r.arrival);
    return route;
}

void complete(ProposedRoute& route) {
    double nm = 0.0;
    for (qsizetype i = 1; i < route.waypoints.size(); ++i) {
        const RouteWaypoint &a = route.waypoints[i - 1], &b = route.waypoints[i];
        nm += geo::greatCircleNm(a.latitude, a.longitude, b.latitude, b.longitude);
    }
    route.routeDistanceNm = static_cast<int>(std::lround(nm));
    route.routeString = routeText(route);
}
} // namespace

QString routeText(const ProposedRoute& route) {
    QStringList out;
    if (!route.sid.isEmpty()) out << route.sid;
    const QList<RouteWaypoint>& w = route.waypoints;
    for (qsizetype i = 1; i + 1 < w.size(); ++i) {
        const bool first = i == 1, stays = i + 2 < w.size() && !w[i].airway.isEmpty() && w[i + 1].airway == w[i].airway;
        if (!first && (w[i].airway.isEmpty() || w[i - 1].airway != w[i].airway)) out << (w[i].airway.isEmpty() ? QString("DCT") : w[i].airway);
        if (first || !stays) out << w[i].ident;
    }
    if (!route.star.isEmpty()) out << route.star;
    return out.isEmpty() ? QString("DCT") : out.join(' ');
}

std::optional<ProposedRoute> findRoute(const NavData& nav, const RouteRequest& request) {
    if (nav.isEmpty()) return std::nullopt;
    const double straight = geo::greatCircleNm(request.departure.latitude, request.departure.longitude, request.arrival.latitude, request.arrival.longitude);
    std::optional<Found> found = search(nav, request);
    // The published ways are no help when they go far around, as on a very short flight
    if (!found || found->nm > std::max(straight * 1.5, straight + 60.0)) {
        RouteRequest plain = request;
        plain.departures.clear();
        plain.arrivals.clear();
        const auto other = search(nav, plain);
        if (other && (!found || other->nm < found->nm)) found = other;
    }
    if (found && found->nm > std::max(straight * 1.5, straight + 60.0)) found = Found{}; // straight from one to the other
    if (!found) return std::nullopt;
    ProposedRoute route = routeAlong(nav, request, found->steps, found->sid, found->star);
    complete(route);
    return route;
}

namespace {
// "47N005E" or "4730N00515E"
std::optional<RouteWaypoint> positionPoint(const QString& text) {
    static const QRegularExpression form("^(\\d{2})(\\d{2})?([NS])(\\d{3})(\\d{2})?([EW])$");
    const auto m = form.match(text);
    if (!m.hasMatch()) return std::nullopt;
    RouteWaypoint w;
    w.ident = text;
    w.type = "USER";
    w.latitude = (m.captured(1).toInt() + m.captured(2).toInt() / 60.0) * (m.captured(3) == "S" ? -1 : 1);
    w.longitude = (m.captured(4).toInt() + m.captured(5).toInt() / 60.0) * (m.captured(6) == "W" ? -1 : 1);
    if (std::abs(w.latitude) > 90.0 || std::abs(w.longitude) > 180.0) return std::nullopt;
    return w;
}

// The points of an airway after one point, up to and with another; empty when it does not lead there
QList<int> alongAirway(const NavData& nav, int from, int airway, const QString& toIdent) {
    QHash<int, int> cameFrom{{from, -1}};
    QList<int> next{from};
    for (qsizetype i = 0; i < next.size(); ++i) {
        const int p = next[i];
        if (p != from && nav.point(p).ident == toIdent) {
            QList<int> way;
            for (int at = p; at != from; at = cameFrom.value(at)) way.prepend(at);
            return way;
        }
        for (const AirwayLeg& leg : nav.legsFrom(p)) {
            if (leg.airway != airway || cameFrom.contains(leg.to)) continue;
            cameFrom.insert(leg.to, p);
            next << leg.to;
        }
    }
    return {};
}
} // namespace

TypedRoute readRoute(const NavData& nav, const RouteRequest& request, const QString& text) {
    static const QRegularExpression spaces("[\\s,]+"), speedAndLevel("^[NKM]\\d{3,4}([FASM]\\d{3,4})?$");
    QStringList words = text.trimmed().toUpper().split(spaces, Qt::SkipEmptyParts);
    for (QString& w : words) {
        w = w.section('/', 0, 0); // "ABUDA/N0420F350", "LFPB/26"
        if (w == "DCT" || w == "SID" || w == "STAR" || speedAndLevel.match(w).hasMatch()) w.clear();
    }
    words.removeAll(QString());
    if (!words.isEmpty() && words.first() == request.departure.icao.toUpper()) words.removeFirst();
    if (!words.isEmpty() && words.last() == request.arrival.icao.toUpper()) words.removeLast();

    TypedRoute out;
    ProposedRoute route = routeAlong(nav, request, {}, {}, {});
    const RouteWaypoint end = route.waypoints.takeLast();
    const auto take = [&](const QList<ProcedureEnd>& procedures, qsizetype at) {
        if (words.isEmpty() || !std::any_of(procedures.cbegin(), procedures.cend(), [&](const ProcedureEnd& p) { return p.procedure == words[at]; })) return QString();
        return words.takeAt(at);
    };
    route.sid = take(request.departures, 0);
    if (!words.isEmpty()) route.star = take(request.arrivals, words.size() - 1);

    int here = -1; // the point reached, in the navigation data
    const auto addPoint = [&](int p, int airway) {
        const NavPoint& n = nav.point(p);
        RouteWaypoint w;
        w.ident = n.ident;
        w.type = n.type;
        w.airway = nav.airwayName(airway);
        w.latitude = n.lat;
        w.longitude = n.lon;
        route.waypoints << w;
        here = p;
    };
    for (qsizetype i = 0; i < words.size(); ++i) {
        const QString& word = words[i];
        const RouteWaypoint before = route.waypoints.last();
        if (const auto position = positionPoint(word)) {
            route.waypoints << *position;
            here = -1;
            continue;
        }
        const int airway = nav.airwayNamed(word);
        if (airway >= 0 && here >= 0 && i + 1 < words.size()) {
            const QList<int> way = alongAirway(nav, here, airway, words[i + 1]);
            if (!way.isEmpty()) {
                for (const int p : way) addPoint(p, airway);
                ++i;
                continue;
            }
            if (nav.named(word).isEmpty()) {
                out.error = tl("%1 does not lead from %2 to %3.").arg(word, before.ident, words[i + 1]);
                return out;
            }
        }
        // Names are used more than once in the world: the one nearest to the point before
        int nearest = -1;
        double nearestNm = 0.0;
        for (const int p : nav.named(word)) {
            const double nm = geo::greatCircleNm(before.latitude, before.longitude, nav.point(p).lat, nav.point(p).lon);
            if (nearest < 0 || nm < nearestNm) {
                nearest = p;
                nearestNm = nm;
            }
        }
        if (nearest < 0) {
            out.error = airway >= 0 ? tl("%1 is an airway: it needs a point before and after it.").arg(word)
                                    : tl("%1 is not in X-Plane's navigation data.").arg(word);
            return out;
        }
        addPoint(nearest, -1);
    }
    route.waypoints << end;
    complete(route);
    out.route = route;
    return out;
}

} // namespace apron
