#pragma once

#include <QList>
#include <QPointF>

namespace apron {

// One closed land/lake polygon or open country-border polyline from the embedded Natural Earth 1:50m dataset.
struct MapShape {
    float minLon = 0.0f;
    float maxLon = 0.0f;
    float minLat = 0.0f;
    float maxLat = 0.0f;
    QList<QPointF> points; // x = longitude deg, y = latitude deg
};

struct WorldMapData {
    QList<MapShape> land;
    QList<MapShape> lakes;
    QList<MapShape> borders;

    bool isLoaded() const { return !land.isEmpty(); }
};

// Loads once lazily from :/map/world-map.bin (embedded Natural Earth 1:50m Public Domain vectors).
const WorldMapData& worldMapData();

} // namespace apron
