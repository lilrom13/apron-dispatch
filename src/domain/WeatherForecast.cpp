#include "WeatherForecast.h"
#include "Geo.h"

#include <algorithm>
#include <cmath>

namespace apron {

ForecastGrid::Axis ForecastGrid::column(double lonDeg) const {
    const double pos = geo::normalizeDeg(lonDeg - westLon) / stepDeg;
    Axis axis;
    axis.a = static_cast<int>(pos) % columns;
    axis.b = (axis.a + 1) % columns; // the grid closes around the globe
    axis.f = static_cast<float>(pos - std::floor(pos));
    return axis;
}

ForecastGrid::Axis ForecastGrid::row(double latDeg) const {
    const double pos = std::clamp((northLat - latDeg) / stepDeg, 0.0, rows - 1.0);
    Axis axis;
    axis.a = static_cast<int>(pos);
    axis.b = std::min(axis.a + 1, rows - 1);
    axis.f = static_cast<float>(pos - axis.a);
    return axis;
}

float ForecastGrid::at(const Axis& r, const Axis& c) const {
    const float* top = values.constData() + static_cast<qsizetype>(r.a) * columns;
    const float* bottom = values.constData() + static_cast<qsizetype>(r.b) * columns;
    const float t = top[c.a] + (top[c.b] - top[c.a]) * c.f;
    const float u = bottom[c.a] + (bottom[c.b] - bottom[c.a]) * c.f;
    return t + (u - t) * r.f;
}

} // namespace apron
