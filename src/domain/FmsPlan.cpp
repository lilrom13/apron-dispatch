#include "FmsPlan.h"

#include <QRegularExpression>
#include <cmath>

namespace apron {

namespace {
int rowTypeOf(const QString& type) {
    if (type == "AIRPORT") return 1;
    if (type == "NDB") return 2;
    if (type.startsWith("VOR")) return 3;
    return type == "USER" ? 28 : 11;
}

QString position(double latitude, double longitude) {
    return QString("%1 %2").arg(latitude, 0, 'f', 6).arg(longitude, 0, 'f', 6);
}

// An own point has no name in the navigation data; X-Plane writes its position instead
QString pointName(const RouteWaypoint& w, int rowType) {
    if (rowType != 28 && !w.ident.trimmed().isEmpty()) return w.ident.trimmed().toUpper().remove(' ');
    const auto part = [](double v, int width) {
        return QString("%1%2").arg(v < 0.0 ? "-" : "+").arg(std::abs(v), width, 'f', 3, QChar('0'));
    };
    return part(w.latitude, 6) + "_" + part(w.longitude, 7);
}
} // namespace

QString fmsPlanText(const ProposedRoute& route, const FmsPlanOptions& options) {
    const QList<RouteWaypoint>& points = route.waypoints;
    if (points.size() < 2) return {};
    QStringList out{"I", "1100 Version", "CYCLE " + (options.cycle.isEmpty() ? QString("1804") : options.cycle)};
    out << "ADEP " + points.first().ident.toUpper();
    if (!route.departureRunway.isEmpty()) out << "DEPRWY RW" + route.departureRunway;
    if (options.withSid && !route.sid.isEmpty()) out << "SID " + route.sid;
    out << "ADES " + points.last().ident.toUpper();
    if (!route.destinationRunway.isEmpty()) out << "DESRWY RW" + route.destinationRunway;
    if (options.withStar && !route.star.isEmpty()) out << "STAR " + route.star;
    out << QString("NUMENR %1").arg(points.size());
    for (qsizetype i = 0; i < points.size(); ++i) {
        const RouteWaypoint& w = points[i];
        const bool first = i == 0, last = i == points.size() - 1;
        const int type = first || last ? 1 : rowTypeOf(w.type.toUpper());
        // Point to point, also along an airway: every fix is there, and an airway that X-Plane does not know would stop it
        out << QString("%1 %2 %3 0.000000 %4").arg(type).arg(pointName(w, type), first ? "ADEP" : last ? "ADES" : "DRCT", position(w.latitude, w.longitude));
    }
    return out.join('\n') + '\n';
}

QString fmsPlanName(const QString& missionCode) {
    static const QRegularExpression other("[^A-Z0-9]");
    const QString name = missionCode.toUpper().remove(other);
    return name.isEmpty() ? QString("APRON") : name.right(10);
}

bool hasProcedure(const QByteArray& cifp, const QByteArray& kind, const QString& name) {
    if (name.isEmpty()) return false;
    const QByteArray wanted = name.toLatin1();
    for (const QByteArray& line : cifp.split('\n')) {
        if (line.startsWith(kind + ":") && line.split(',').value(2).trimmed() == wanted) return true;
    }
    return false;
}

QString navDataCycle(const QByteArray& header) {
    static const QRegularExpression cycle("data cycle (\\d{4})", QRegularExpression::CaseInsensitiveOption);
    return cycle.match(QString::fromLatin1(header)).captured(1);
}

} // namespace apron
