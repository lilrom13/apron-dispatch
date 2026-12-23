#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// The fixes, radio beacons and airways of X-Plane's navigation data (earth_fix.dat, earth_nav.dat, earth_awy.dat), and
// where the published departures and arrivals of an airport begin and end (its CIFP file).

namespace apron {

struct NavPoint {
    QString ident;
    QString region; // "LF"
    QString type;   // WAYPOINT, NDB or VOR
    double lat = 0.0;
    double lon = 0.0;
};

// A place as a point on a ball: distances between many of them are quick
struct BallPoint {
    double x = 0.0, y = 0.0, z = 0.0;
    static BallPoint of(double lat, double lon);
    double nmTo(const BallPoint& o) const;
};

struct AirwayLeg {
    int to = -1;
    int airway = -1;
    int lowestFl = 0;
    int highestFl = 0; // 0 = no limit
};

class NavData {
public:
    NavData() = default;
    // The whole files. Fixes that belong to one airport only are left out.
    NavData(const QByteArray& fixes, const QByteArray& beacons, const QByteArray& airways);

    bool isEmpty() const { return m_points.isEmpty(); }
    qsizetype size() const { return m_points.size(); }
    const NavPoint& point(int index) const { return m_points[index]; }
    QList<int> named(const QString& ident) const { return m_named.value(ident); }
    int find(const QString& ident, const QString& region) const; // -1 = unknown

    const QList<AirwayLeg>& legsFrom(int point) const { return m_legs[point]; }
    QString airwayName(int airway) const { return m_airways.value(airway); }
    int airwayNamed(const QString& name) const { return m_airwayIds.value(name, -1); }

    const BallPoint& place(int index) const { return m_places[index]; }

    // Points on an airway around a place, in no order
    QList<int> onAirwaysNear(double lat, double lon, double radiusNm) const;

private:
    int addPoint(const QByteArray& ident, const QByteArray& region, const char* type, double lat, double lon);

    QList<NavPoint> m_points;
    QList<BallPoint> m_places; // the same
    QList<QList<AirwayLeg>> m_legs; // by point
    QHash<QString, QList<int>> m_named;
    QStringList m_airways;
    QHash<QString, int> m_airwayIds;
    QHash<int, QList<int>> m_cells; // points on an airway, by degree
};

// Where a published departure ends, or a published arrival begins
struct ProcedureEnd {
    QString procedure; // "NOVA1A"
    QString ident;
    QString region;
};
// Those for this runway ("04L", empty = any), from a CIFP file
QList<ProcedureEnd> departuresOf(const QByteArray& cifp, const QString& runway);
QList<ProcedureEnd> arrivalsOf(const QByteArray& cifp, const QString& runway);

} // namespace apron
