#include "SignificantWeather.h"
#include "Geo.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace apron {

namespace {

constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
constexpr int kTurbulenceReachFt = 2000;
constexpr int kTurbulenceLowestFt = 10000;
constexpr float kIcingCoverPct = 50.0f; // broken or more
constexpr float kIcingColdestC = -20.0f;
constexpr int kMaxCellsAcross = 400;
constexpr int kMinAreaCells = 2; // a single cell is noise

// What one cell holds. Heights in feet, NaN where there is nothing.
struct CellValues {
    QList<float> stormBase, stormTop, stormCover;
    QList<float> turbulenceBase, turbulenceTop, turbulenceEdr;
    QList<float> icingBase, icingTop;
};

// World-wide files read at the places of the chart only, so that the large ones need not stay in memory.
class Sampler {
public:
    explicit Sampler(const SignificantWeather& s) : m_s(s) {}

    QList<float> read(const ForecastGrid& grid, bool between) const {
        QList<float> out(static_cast<qsizetype>(m_s.rows) * m_s.columns, kNone);
        if (!grid.isValid()) return out;
        QList<ForecastGrid::Axis> columns(m_s.columns);
        for (int c = 0; c < m_s.columns; ++c) columns[c] = grid.column(m_s.west + c * m_s.stepDeg);
        for (int r = 0; r < m_s.rows; ++r) {
            const ForecastGrid::Axis row = grid.row(m_s.north - r * m_s.stepDeg);
            for (int c = 0; c < m_s.columns; ++c) {
                out[static_cast<qsizetype>(r) * m_s.columns + c] = between ? grid.at(row, columns[c]) : grid.nearest(row, columns[c]);
            }
        }
        return out;
    }

private:
    const SignificantWeather& m_s;
};

bool readStorms(SignificantWeather& s, CellValues& v, const Sampler& sampler, const WeatherFieldSource& source) {
    const WeatherFieldPtr field = source(WeatherLayer::Storms, 0);
    if (!field) return false;
    v.stormTop = sampler.read(field->values, false);
    v.stormBase = sampler.read(field->stormBaseFt, false);
    v.stormCover = sampler.read(field->stormCoverPct, false);
    for (qsizetype i = 0; i < s.cells.size(); ++i) {
        if (!std::isnan(v.stormTop[i]) && v.stormCover[i] >= kStormCoverPct) s.cells[i] |= SignificantWeather::Storm;
    }
    return true;
}

bool readTurbulence(SignificantWeather& s, CellValues& v, int cruiseFt, const Sampler& sampler, const WeatherFieldSource& source) {
    const int levels = static_cast<int>(weatherLayerInfo(WeatherLayer::Turbulence).levels.size());
    const int cruise = static_cast<int>(std::lround(cruiseFt / 1000.0)) * 1000;
    v.turbulenceBase = v.turbulenceTop = QList<float>(s.cells.size(), kNone);
    v.turbulenceEdr = QList<float>(s.cells.size(), 0.0f);
    bool found = false;
    for (int ft = cruise - kTurbulenceReachFt; ft <= cruise + kTurbulenceReachFt; ft += 1000) {
        const int level = (ft - kTurbulenceLowestFt) / 1000;
        const WeatherFieldPtr field = ft >= kTurbulenceLowestFt && level < levels ? source(WeatherLayer::Turbulence, level) : nullptr;
        if (!field) continue;
        found = true;
        const QList<float> edr = sampler.read(field->values, true);
        for (qsizetype i = 0; i < s.cells.size(); ++i) {
            if (!(edr[i] >= kModerateEdr)) continue;
            s.cells[i] |= SignificantWeather::Turbulence;
            if (edr[i] >= kSevereEdr) s.cells[i] |= SignificantWeather::SevereTurbulence;
            if (std::isnan(v.turbulenceBase[i])) v.turbulenceBase[i] = static_cast<float>(ft);
            v.turbulenceTop[i] = static_cast<float>(ft);
            v.turbulenceEdr[i] = std::max(v.turbulenceEdr[i], edr[i]);
        }
    }
    return found;
}

bool readIcing(SignificantWeather& s, CellValues& v, const Sampler& sampler, const WeatherFieldSource& source) {
    QList<float> altitudes;
    QList<QList<float>> temperatures;
    const int levels = static_cast<int>(weatherLayerInfo(WeatherLayer::Temperature).levels.size());
    for (int level = 1; level < levels; ++level) { // without the surface, which is at another height everywhere
        const WeatherFieldPtr field = source(WeatherLayer::Temperature, level);
        if (!field) continue;
        altitudes << static_cast<float>(isaPressureAltitudeFt(altitudeLevelPa(level)));
        temperatures << sampler.read(field->values, true);
        if (std::none_of(temperatures.last().cbegin(), temperatures.last().cend(), [](float t) { return t >= kIcingColdestC; })) {
            break; // colder still above
        }
    }
    v.icingBase = v.icingTop = QList<float>(s.cells.size(), kNone);
    if (altitudes.size() < 2) return false;

    bool found = false;
    for (int layer = 1; layer <= 3; ++layer) { // low, middle and high cloud
        const WeatherFieldPtr coverField = source(WeatherLayer::CloudCover, layer);
        if (!coverField) continue;
        const QList<float> cover = sampler.read(coverField->values, true);
        const WeatherFieldPtr baseField = source(WeatherLayer::CloudBase, layer);
        if (!baseField) continue;
        const QList<float> base = sampler.read(baseField->values, false);
        const WeatherFieldPtr topField = source(WeatherLayer::CloudTops, layer);
        if (!topField) continue;
        const QList<float> top = sampler.read(topField->values, false);
        found = true;
        for (qsizetype i = 0; i < s.cells.size(); ++i) {
            if (!(cover[i] >= kIcingCoverPct) || std::isnan(base[i]) || std::isnan(top[i])) continue;
            for (qsizetype a = 0; a + 1 < altitudes.size(); ++a) {
                // The part of this slice with 0 to -20 C, as the temperature changes evenly in it
                const float t0 = temperatures[a][i], t1 = temperatures[a + 1][i];
                if (std::isnan(t0) || std::isnan(t1)) continue;
                const float h0 = altitudes[a], h1 = altitudes[a + 1];
                const auto heightOf = [&](float t) { return t0 == t1 ? h0 : h0 + (h1 - h0) * std::clamp((t - t0) / (t1 - t0), 0.0f, 1.0f); };
                if (std::max(t0, t1) < kIcingColdestC || std::min(t0, t1) > 0.0f) continue;
                const bool within = std::max(t0, t1) <= 0.0f && std::min(t0, t1) >= kIcingColdestC;
                const float a0 = heightOf(0.0f), a1 = heightOf(kIcingColdestC);
                const float from = std::max(std::max(0.0f, base[i]), within ? h0 : std::min(a0, a1));
                const float to = std::min(top[i], within ? h1 : std::max(a0, a1));
                if (to <= from) continue;
                v.icingBase[i] = std::isnan(v.icingBase[i]) ? from : std::min(v.icingBase[i], from);
                v.icingTop[i] = std::isnan(v.icingTop[i]) ? to : std::max(v.icingTop[i], to);
                s.cells[i] |= SignificantWeather::Icing;
            }
        }
    }
    return found;
}

// Neighbouring cells with the same weather are one area.
void collectAreas(SignificantWeather& s, SignificantArea::Kind kind, quint8 flag, const QList<bool>& routeCells,
                  const QList<float>& base, const QList<float>& top, const QList<float>& value) {
    QList<bool> seen(s.cells.size(), false);
    QList<qsizetype> members;
    for (qsizetype start = 0; start < s.cells.size(); ++start) {
        if (seen[start] || !(s.cells[start] & flag)) continue;
        members = {start};
        seen[start] = true;
        for (qsizetype n = 0; n < members.size(); ++n) {
            const qsizetype i = members[n];
            const int r = static_cast<int>(i / s.columns), c = static_cast<int>(i % s.columns);
            const auto visit = [&](int row, int column) {
                if (row < 0 || column < 0 || row >= s.rows || column >= s.columns) return;
                const qsizetype j = static_cast<qsizetype>(row) * s.columns + column;
                if (seen[j] || !(s.cells[j] & flag)) return;
                seen[j] = true;
                members << j;
            };
            visit(r - 1, c);
            visit(r + 1, c);
            visit(r, c - 1);
            visit(r, c + 1);
        }

        SignificantArea area;
        area.kind = kind;
        area.cells = static_cast<int>(members.size());
        float lowest = std::numeric_limits<float>::max(), highest = 0.0f, strongest = 0.0f;
        double rowSum = 0.0, columnSum = 0.0;
        for (const qsizetype i : std::as_const(members)) {
            if (!std::isnan(base[i])) lowest = std::min(lowest, base[i]);
            if (!std::isnan(top[i])) highest = std::max(highest, top[i]);
            if (!value.isEmpty() && !std::isnan(value[i])) strongest = std::max(strongest, value[i]);
            rowSum += static_cast<double>(i / s.columns);
            columnSum += static_cast<double>(i % s.columns);
            area.onRoute = area.onRoute || routeCells[i];
        }
        if (area.cells < kMinAreaCells && !area.onRoute) continue;
        const double row = rowSum / area.cells, column = columnSum / area.cells;
        // The middle of a curved area can be outside of it
        const qsizetype label = *std::min_element(members.cbegin(), members.cend(), [&](qsizetype a, qsizetype b) {
            return std::hypot(a / s.columns - row, a % s.columns - column) < std::hypot(b / s.columns - row, b % s.columns - column);
        });
        area.latitude = s.north - static_cast<double>(label / s.columns) * s.stepDeg;
        area.longitude = s.west + static_cast<double>(label % s.columns) * s.stepDeg;
        area.baseFt = lowest < std::numeric_limits<float>::max() ? static_cast<int>(std::lround(lowest / 100.0f)) * 100 : 0;
        area.topFt = static_cast<int>(std::lround(highest / 100.0f)) * 100;
        area.value = strongest;
        area.severe = kind == SignificantArea::Kind::Turbulence && strongest >= kSevereEdr;
        s.areas << area;
    }
}

} // namespace

SignificantWeather findSignificantWeather(const ChartArea& area, int cruiseFt, const QList<RouteNode>& route,
                                          const WeatherFieldSource& source) {
    SignificantWeather s;
    const double width = area.east - area.west, height = area.north - area.south;
    if (width <= 0.0 || height <= 0.0) return s;
    s.north = area.north;
    s.west = area.west;
    s.stepDeg = std::max(0.25, std::max(width, height) / kMaxCellsAcross);
    s.rows = static_cast<int>(std::ceil(height / s.stepDeg)) + 1;
    s.columns = static_cast<int>(std::ceil(width / s.stepDeg)) + 1;
    s.cells = QList<quint8>(static_cast<qsizetype>(s.rows) * s.columns, 0);

    CellValues v;
    const Sampler sampler(s);
    const bool storms = readStorms(s, v, sampler, source);
    const bool turbulence = readTurbulence(s, v, cruiseFt, sampler, source);
    const bool icing = readIcing(s, v, sampler, source);
    if (!storms) s.missing << "storms";
    if (!turbulence) s.missing << "turbulence";
    if (!icing) s.missing << "icing";

    QList<bool> routeCells(s.cells.size(), false);
    for (const RouteSample& p : sampleRoute(route, 5.0, 2000)) {
        const double middle = (area.west + area.east) / 2.0;
        const int r = static_cast<int>(std::lround((s.north - p.latitude) / s.stepDeg));
        const int c = static_cast<int>(std::lround((middle + geo::angleDiffDeg(p.longitude, middle) - s.west) / s.stepDeg));
        if (r >= 0 && c >= 0 && r < s.rows && c < s.columns) routeCells[static_cast<qsizetype>(r) * s.columns + c] = true;
    }
    if (storms) collectAreas(s, SignificantArea::Kind::Storm, SignificantWeather::Storm, routeCells, v.stormBase, v.stormTop, v.stormCover);
    if (turbulence) {
        collectAreas(s, SignificantArea::Kind::Turbulence, SignificantWeather::Turbulence, routeCells,
                     v.turbulenceBase, v.turbulenceTop, v.turbulenceEdr);
    }
    if (icing) collectAreas(s, SignificantArea::Kind::Icing, SignificantWeather::Icing, routeCells, v.icingBase, v.icingTop, {});
    std::stable_sort(s.areas.begin(), s.areas.end(), [](const SignificantArea& a, const SignificantArea& b) {
        return a.onRoute != b.onRoute ? a.onRoute : a.cells > b.cells;
    });
    return s;
}

QStringList significantAreaLabel(const SignificantArea& a) {
    const QString heights = a.topFt > a.baseFt ? formatLevel(a.baseFt) + " - " + formatLevel(a.topFt) : formatLevel(a.baseFt);
    switch (a.kind) {
        case SignificantArea::Kind::Storm:
            return {QString("CB %1 %").arg(std::lround(a.value)), "TOP " + formatLevel(a.topFt)};
        case SignificantArea::Kind::Turbulence:
            return {a.severe ? "SEV TURB" : "MOD TURB", heights};
        case SignificantArea::Kind::Icing:
            return {"ICE", heights};
    }
    return {};
}

} // namespace apron
