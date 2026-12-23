#include "NavData.h"
#include "Geo.h"

#include <QMap>
#include <algorithm>
#include <cmath>
#include <functional>

namespace apron {

namespace {
// The fields of each line, without making a copy of it. Lines that are too short are left out.
void eachLine(const QByteArray& file, int leastFields, const std::function<void(const QList<QByteArrayView>&)>& use) {
    QList<QByteArrayView> fields;
    const char* at = file.constData();
    const char* const end = at + file.size();
    while (at < end) {
        fields.clear();
        while (at < end && *at != '\n') {
            while (at < end && (*at == ' ' || *at == '\t' || *at == '\r')) ++at;
            const char* start = at;
            while (at < end && *at != ' ' && *at != '\t' && *at != '\r' && *at != '\n') ++at;
            if (at > start) fields.append(QByteArrayView(start, at - start));
        }
        ++at;
        if (fields.size() >= leastFields) use(fields);
    }
}

bool readPlace(QByteArrayView latText, QByteArrayView lonText, double& lat, double& lon) {
    bool latOk = false, lonOk = false;
    lat = latText.toDouble(&latOk);
    lon = lonText.toDouble(&lonOk);
    return latOk && lonOk && std::abs(lat) <= 90.0 && std::abs(lon) <= 180.0;
}

int cellOf(int latDegree, int lonDegree) { return (latDegree + 90) * 360 + ((lonDegree + 180) % 360 + 360) % 360; }
int cellOf(double lat, double lon) { return cellOf(static_cast<int>(std::floor(lat)), static_cast<int>(std::floor(lon))); }

QByteArray keyOf(QByteArrayView ident, QByteArrayView region, char kind) {
    return ident.toByteArray() + ' ' + region.toByteArray() + ' ' + kind;
}
} // namespace

BallPoint BallPoint::of(double lat, double lon) {
    const double la = geo::toRad(lat), lo = geo::toRad(lon);
    return {std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la)};
}

double BallPoint::nmTo(const BallPoint& o) const {
    const double dx = x - o.x, dy = y - o.y, dz = z - o.z;
    return 2.0 * geo::kEarthRadiusNm * std::asin(std::min(1.0, std::sqrt(dx * dx + dy * dy + dz * dz) / 2.0));
}

NavData::NavData(const QByteArray& fixes, const QByteArray& beacons, const QByteArray& airways) {
    QHash<QByteArray, int> known; // ident, region and kind as the airways name them
    const auto add = [&](QByteArrayView ident, QByteArrayView region, char kind, const char* type, double lat, double lon) {
        const QByteArray key = keyOf(ident, region, kind);
        if (!known.contains(key)) known.insert(key, addPoint(ident.toByteArray(), region.toByteArray(), type, lat, lon));
    };
    double lat = 0.0, lon = 0.0;
    // latitude, longitude, ident, airport or ENRT, region, ...
    eachLine(fixes, 5, [&](const QList<QByteArrayView>& f) {
        if (f[3] == "ENRT" && readPlace(f[0], f[1], lat, lon)) add(f[2], f[4], 'F', "WAYPOINT", lat, lon);
    });
    // row code, latitude, longitude, elevation, frequency, range, bearing, ident, airport or ENRT, region, name
    eachLine(beacons, 10, [&](const QList<QByteArrayView>& f) {
        const bool ndb = f[0] == "2", vor = f[0] == "3" || f[0] == "13"; // 13: a DME or TACAN of its own
        if ((ndb || vor) && f[8] == "ENRT" && readPlace(f[1], f[2], lat, lon)) add(f[7], f[9], ndb ? 'N' : 'V', ndb ? "NDB" : "VOR", lat, lon);
    });

    m_legs.resize(m_points.size());
    // ident, region, kind, ident, region, kind, direction, low or high, lowest level, highest level, names
    eachLine(airways, 11, [&](const QList<QByteArrayView>& f) {
        const auto end = [&](qsizetype at) {
            const char kind = f[at + 2] == "11" ? 'F' : f[at + 2] == "2" ? 'N' : 'V';
            return known.value(keyOf(f[at], f[at + 1], kind), -1);
        };
        const int a = end(0), b = end(3);
        if (a < 0 || b < 0 || a == b) return;
        const int lowest = f[8].toInt(), highest = f[9].toInt();
        for (const QByteArray& part : f[10].toByteArray().split('-')) {
            const QString name = QString::fromLatin1(part);
            if (name.isEmpty()) continue;
            auto id = m_airwayIds.constFind(name);
            if (id == m_airwayIds.constEnd()) {
                id = m_airwayIds.insert(name, static_cast<int>(m_airways.size()));
                m_airways << name;
            }
            if (f[6] != "B") m_legs[a].append({b, *id, lowest, highest});
            if (f[6] != "F") m_legs[b].append({a, *id, lowest, highest});
        }
        for (const int p : {a, b}) {
            QList<int>& cell = m_cells[cellOf(m_points[p].lat, m_points[p].lon)];
            if (!cell.contains(p)) cell << p;
        }
    });
}

int NavData::addPoint(const QByteArray& ident, const QByteArray& region, const char* type, double lat, double lon) {
    const int index = static_cast<int>(m_points.size());
    const QString name = QString::fromLatin1(ident);
    m_points.append({name, QString::fromLatin1(region), QString::fromLatin1(type), lat, lon});
    m_places.append(BallPoint::of(lat, lon));
    m_named[name] << index;
    return index;
}

int NavData::find(const QString& ident, const QString& region) const {
    for (const int p : m_named.value(ident)) if (m_points[p].region == region) return p;
    return -1;
}

QList<int> NavData::onAirwaysNear(double lat, double lon, double radiusNm) const {
    QList<int> out;
    const BallPoint center = BallPoint::of(lat, lon);
    const double latSpan = radiusNm / 60.0;
    const double widest = std::min(89.0, std::abs(lat) + latSpan);
    const double lonSpan = std::min(180.0, latSpan / std::cos(geo::toRad(widest)));
    const int south = std::max(-90, static_cast<int>(std::floor(lat - latSpan))), north = std::min(89, static_cast<int>(std::floor(lat + latSpan)));
    const int west = static_cast<int>(std::floor(lon - lonSpan));
    const int columns = std::min(360, static_cast<int>(std::floor(lon + lonSpan)) - west + 1);
    for (int y = south; y <= north; ++y) {
        for (int x = 0; x < columns; ++x) {
            const auto cell = m_cells.constFind(cellOf(y, west + x));
            if (cell == m_cells.constEnd()) continue;
            for (const int p : *cell) if (center.nmTo(m_places[p]) <= radiusNm) out << p;
        }
    }
    return out;
}

namespace {
struct Leg {
    int sequence = 0;
    QString ident, region;
};
struct ProcedurePart {
    QChar type;
    QString transition;
    QList<Leg> legs; // those with a fix, in their order
};

// "SID:010,5,NOVA1A,RW04L,PB021,LF,P,C,...": by name, then the parts of the procedure
QMap<QString, QList<ProcedurePart>> readProcedures(const QByteArray& cifp, const QByteArray& kind) {
    QMap<QString, QList<ProcedurePart>> out;
    for (const QByteArray& line : cifp.split('\n')) {
        if (!line.startsWith(kind + ":")) continue;
        const QList<QByteArray> f = line.split(',');
        if (f.size() < 8 || f[1].trimmed().isEmpty() || f[1].trimmed() == "0") continue; // 0: only after an engine failure
        const QString name = QString::fromLatin1(f[2].trimmed()), transition = QString::fromLatin1(f[3].trimmed());
        const QChar type = QLatin1Char(f[1].trimmed().at(0));
        QList<ProcedurePart>& parts = out[name];
        auto part = std::find_if(parts.begin(), parts.end(), [&](const ProcedurePart& p) { return p.type == type && p.transition == transition; });
        if (part == parts.end()) part = parts.insert(parts.end(), {type, transition, {}});
        const QString ident = QString::fromLatin1(f[4].trimmed());
        const bool runway = f[6].trimmed() == "P" && f[7].trimmed() == "G"; // not a fix
        if (!ident.isEmpty() && !runway) part->legs.append({f[0].mid(kind.size() + 1).trimmed().toInt(), ident, QString::fromLatin1(f[5].trimmed())});
    }
    for (auto& parts : out) {
        for (ProcedurePart& p : parts) std::stable_sort(p.legs.begin(), p.legs.end(), [](const Leg& a, const Leg& b) { return a.sequence < b.sequence; });
    }
    return out;
}

// "RW04B" is for both 04L and 04R
bool isForRunway(const QString& transition, const QString& runway) {
    if (!transition.startsWith("RW") || runway.isEmpty()) return true;
    const QString own = transition.mid(2);
    return own == runway || (own.size() == 3 && own.endsWith('B') && own.left(2) == runway.left(2));
}

// The part for a runway, the part for all, and the parts that lead on to an airway
enum class Stage { Runway, Common, EnRoute };
Stage stageOf(QChar type, bool departure) {
    const QString first("14FT"), common("258M");
    if (common.contains(type)) return Stage::Common;
    const bool isFirst = first.contains(type) || (!departure && type == '7');
    return isFirst == departure ? Stage::Runway : Stage::EnRoute;
}

QList<ProcedureEnd> endsOf(const QByteArray& cifp, const QByteArray& kind, const QString& runway, bool departure) {
    QList<ProcedureEnd> out;
    const auto procedures = readProcedures(cifp, kind);
    for (auto it = procedures.cbegin(); it != procedures.cend(); ++it) {
        bool forRunways = false, usable = false;
        for (const ProcedurePart& p : it.value()) {
            if (stageOf(p.type, departure) == Stage::EnRoute || !p.transition.startsWith("RW")) continue;
            forRunways = true;
            usable = usable || isForRunway(p.transition, runway);
        }
        if (forRunways && !usable) continue;
        const auto addFrom = [&](Stage stage) {
            bool any = false;
            for (const ProcedurePart& p : it.value()) {
                if (stageOf(p.type, departure) != stage || p.legs.isEmpty()) continue;
                if (stage != Stage::EnRoute && !isForRunway(p.transition, runway)) continue;
                const Leg& leg = departure ? p.legs.last() : p.legs.first();
                const bool there = std::any_of(out.cbegin(), out.cend(), [&](const ProcedureEnd& e) { return e.procedure == it.key() && e.ident == leg.ident; });
                if (!there) out.append({it.key(), leg.ident, leg.region});
                any = true;
            }
            return any;
        };
        addFrom(Stage::EnRoute);
        if (!addFrom(Stage::Common)) addFrom(Stage::Runway);
    }
    return out;
}
} // namespace

QList<ProcedureEnd> departuresOf(const QByteArray& cifp, const QString& runway) { return endsOf(cifp, "SID", runway, true); }
QList<ProcedureEnd> arrivalsOf(const QByteArray& cifp, const QString& runway) { return endsOf(cifp, "STAR", runway, false); }

} // namespace apron
