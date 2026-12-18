#pragma once

#include "RouteWeather.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace apron {

// What a pilot looks for on a significant weather chart, found in X-Plane's forecast files for one map area:
// storm clouds, turbulence around the cruise level, and cloud in which ice is likely.

struct ChartArea {
    double north = 0.0;
    double south = 0.0;
    double west = 0.0; // degrees; may lie beyond +-180, so that an area across the date line stays in one piece
    double east = 0.0;
};

struct SignificantArea {
    enum class Kind { Storm, Turbulence, Icing };
    Kind kind = Kind::Storm;
    int baseFt = 0;
    int topFt = 0;
    double value = 0.0;   // storms: percent of the area; turbulence: EDR
    bool severe = false;
    bool onRoute = false; // the route passes through it on the map, at any altitude
    double latitude = 0.0; // a place inside for the label
    double longitude = 0.0;
    int cells = 0;
};

struct SignificantWeather {
    enum Flag : quint8 { Storm = 1, Turbulence = 2, SevereTurbulence = 4, Icing = 8 };

    double north = 0.0; // of the first row
    double west = 0.0;  // of the first column
    double stepDeg = 0.25;
    int rows = 0;
    int columns = 0;
    QList<quint8> cells;         // flags, row by row from north to south
    QList<SignificantArea> areas; // those on the route first, then the largest
    QStringList missing;         // what X-Plane has no files for

    bool isValid() const { return rows > 1 && columns > 1 && cells.size() == static_cast<qsizetype>(rows) * columns; }
    // Without any files an empty chart does not mean good weather.
    bool hasForecast() const { return isValid() && missing.size() < 3; }
    quint8 at(int row, int column) const { return cells[static_cast<qsizetype>(row) * columns + column]; }
};

// Turbulence counts within 2,000 ft of the cruise level, storms and icing at every altitude.
SignificantWeather findSignificantWeather(const ChartArea& area, int cruiseFt, const QList<RouteNode>& route,
                                          const WeatherFieldSource& source);

// Two short lines for the chart: "CB 40 %" / "TOP FL380"
QStringList significantAreaLabel(const SignificantArea& area);

} // namespace apron
