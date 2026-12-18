#include "WorldMapData.h"

#include <QByteArray>
#include <QFile>
#include <QtEndian>
#include <cstring>

// Outside the namespace, as Q_INIT_RESOURCE requires. world-map.bin is part of a static library.
static void initWorldMapResources() { Q_INIT_RESOURCE(worldmap); }

namespace apron {
namespace {

bool readSection(const QByteArray& raw, qsizetype& pos, QList<MapShape>& out) {
    if (pos + 4 > raw.size()) return false;
    const quint32 count = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(raw.constData() + pos));
    pos += 4;
    if (count > 100000) return false;
    out.reserve(static_cast<qsizetype>(count));

    for (quint32 i = 0; i < count; ++i) {
        if (pos + 10 > raw.size()) return false;
        const auto* hdr = reinterpret_cast<const uchar*>(raw.constData() + pos);
        MapShape s;
        s.minLon = qFromLittleEndian<qint16>(hdr + 0) / 100.0f;
        s.maxLon = qFromLittleEndian<qint16>(hdr + 2) / 100.0f;
        s.minLat = qFromLittleEndian<qint16>(hdr + 4) / 100.0f;
        s.maxLat = qFromLittleEndian<qint16>(hdr + 6) / 100.0f;
        const quint16 nPts = qFromLittleEndian<quint16>(hdr + 8);
        pos += 10;

        const qsizetype bytesNeeded = static_cast<qsizetype>(nPts) * 4;
        if (pos + bytesNeeded > raw.size()) return false;
        s.points.reserve(nPts);
        const auto* ptPtr = reinterpret_cast<const uchar*>(raw.constData() + pos);
        for (quint16 p = 0; p < nPts; ++p) {
            const double lon = qFromLittleEndian<qint16>(ptPtr + p * 4) / 100.0;
            const double lat = qFromLittleEndian<qint16>(ptPtr + p * 4 + 2) / 100.0;
            s.points.append(QPointF(lon, lat));
        }
        pos += bytesNeeded;
        out.append(std::move(s));
    }
    return true;
}

WorldMapData loadWorldMap() {
    initWorldMapResources();
    WorldMapData data;
    QFile f(":/map/world-map.bin");
    if (!f.open(QIODevice::ReadOnly)) return data;
    const QByteArray raw = qUncompress(f.readAll());
    if (raw.size() < 4 || std::memcmp(raw.constData(), "AWM1", 4) != 0) return data;

    qsizetype pos = 4;
    if (!readSection(raw, pos, data.land) ||
        !readSection(raw, pos, data.lakes) ||
        !readSection(raw, pos, data.borders)) {
        return {};
    }
    return data;
}

} // namespace

const WorldMapData& worldMapData() {
    static const WorldMapData data = loadWorldMap();
    return data;
}

} // namespace apron
