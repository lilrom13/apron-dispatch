#pragma once

#include <QDateTime>
#include <QList>

namespace apron {

// A world-wide field on a regular latitude / longitude grid, rows north to south, columns eastwards.
struct ForecastGrid {
    int columns = 0;
    int rows = 0;
    double northLat = 90.0;
    double westLon = 0.0;
    double stepDeg = 1.0;
    QList<float> values;

    // The two grid lines around a coordinate and the weight of the second one. Looking these up once
    // per screen row and column keeps drawing fast.
    struct Axis {
        int a = 0;
        int b = 0;
        float f = 0.0f;
    };

    bool isValid() const {
        return columns > 1 && rows > 1 && stepDeg > 0.0 && values.size() == static_cast<qsizetype>(columns) * rows;
    }
    Axis column(double lonDeg) const;
    Axis row(double latDeg) const;
    float at(const Axis& row, const Axis& column) const; // bilinear
    float nearest(const Axis& row, const Axis& column) const {
        return values[static_cast<qsizetype>(row.f < 0.5f ? row.a : row.b) * columns + (column.f < 0.5f ? column.a : column.b)];
    }
    float sample(double latDeg, double lonDeg) const { return at(row(latDeg), column(lonDeg)); }
};

// Rain and cloud forecast for one moment. Coarse: rain every 60 NM, clouds every 15 NM.
struct WeatherForecast {
    QDateTime validUtc;
    ForecastGrid rainMmPerHour;
    ForecastGrid cloudLowPct;
    ForecastGrid cloudMidPct;
    ForecastGrid cloudHighPct;
    ForecastGrid cloudMaxPct; // highest of the three layers
};

} // namespace apron
