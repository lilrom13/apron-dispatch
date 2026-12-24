#include "WeatherLayers.h"
#include "Geo.h"
#include "Language.h"

#include <QLocale>
#include <cmath>

namespace apron {

namespace {

struct AltitudeLevel {
    int pressurePa;
    const char* label;
};
// The pressure levels of X-Plane's wind and temperature files at their standard altitude.
constexpr AltitudeLevel kAltitudes[] = {
    {0, "Surface"},    {95000, "2,000 ft"}, {90000, "3,000 ft"}, {80000, "6,000 ft"}, {70000, "FL100"},
    {60000, "FL140"},  {50000, "FL180"},    {40000, "FL240"},    {30000, "FL300"},    {25000, "FL340"},
    {20000, "FL390"},  {15000, "FL450"},    {10000, "FL530"},
};
constexpr int kDefaultAltitude = 9; // FL340

constexpr int kTurbulenceHighestFt = 45000;
constexpr int kTurbulenceDefaultFt = 34000;

constexpr double kTropopausePa = 22632.0;
constexpr double kTropopauseFt = 36089.0;
constexpr double kStratosphereScaleFt = 20806.0;
constexpr double kTroposphereFt = 145442.2;
constexpr double kTroposphereExponent = 0.190263;

QList<WeatherLayerInfo> buildLayers() {
    QStringList altitudes;
    for (const AltitudeLevel& a : kAltitudes) altitudes << tl(a.label, "level");

    QList<WeatherLayerInfo> out;
    out << WeatherLayerInfo{WeatherLayer::RainAndClouds, "overview", tl("Rain and clouds"), "mm/h", {}, 0, {}, true};
    out << WeatherLayerInfo{WeatherLayer::Rain, "rain", tl("Rain"), "mm/h", {}, 0, {}, true};
    out << WeatherLayerInfo{WeatherLayer::CloudCover, "cover", tl("Cloud cover"), "%", {tl("All"), tl("Low"), tl("Middle"), tl("High")}, 0,
                            {{10.0f, 0xA0DDD6FE, tl("Few")}, {31.25f, 0xB4A78BFA, tl("Scattered")},
                             {56.25f, 0xB47C3AED, tl("Broken")}, {93.75f, 0xBE4C1D95, tl("Overcast")}}, true};
    out << WeatherLayerInfo{WeatherLayer::CloudTops, "tops", tl("Cloud tops"), "ft", {tl("Highest"), tl("Low"), tl("Middle"), tl("High")}, 0,
                            {{-2000.0f, 0xB4FDE725, "0"}, {5000.0f, 0xB490D743, "5,000"}, {10000.0f, 0xB435B779, "10,000"},
                             {18000.0f, 0xB421918C, "18,000"}, {25000.0f, 0xB431688E, "25,000"},
                             {33000.0f, 0xB4443983, "33,000"}, {41000.0f, 0xB4440154, "41,000"}}, false};
    out << WeatherLayerInfo{WeatherLayer::CloudBase, "base", tl("Cloud base"), "ft", {tl("Lowest"), tl("Low"), tl("Middle"), tl("High")}, 0,
                            {{-2000.0f, 0xB4B91C1C, "0"}, {1000.0f, 0xB4EA580C, "1,000"}, {2000.0f, 0xB4F59E0B, "2,000"},
                             {3000.0f, 0xB4FDE047, "3,000"}, {5000.0f, 0xB4A3E635, "5,000"},
                             {10000.0f, 0xB434D399, "10,000"}, {18000.0f, 0xB438BDF8, "18,000"}}, false};
    out << WeatherLayerInfo{WeatherLayer::Storms, "storms", tl("Storm clouds (CB)"), tl("tops in ft"), {}, 0,
                            {{-2000.0f, 0xAAFACC15, "0"}, {25000.0f, 0xB4FB923C, "25,000"}, {35000.0f, 0xBEEF4444, "35,000"},
                             {45000.0f, 0xBEA21CAF, "45,000"}}, false};
    QStringList turbulenceLevels;
    for (int ft = kTurbulenceLowestFt; ft <= kTurbulenceHighestFt; ft += 1000) turbulenceLevels << QString("FL%1").arg(ft / 100);
    out << WeatherLayerInfo{WeatherLayer::Turbulence, "turbulence", "Turbulence", "EDR", turbulenceLevels,
                            (kTurbulenceDefaultFt - kTurbulenceLowestFt) / 1000,
                            {{0.15f, 0x9686EFAC, tl("Light 0.15")}, {0.20f, 0xB4FACC15, tl("Moderate 0.20")},
                             {0.30f, 0xB4F97316, "0.30"}, {0.45f, 0xBEB91C1C, tl("Severe 0.45")}}, true};
    // The colours of the flight categories
    out << WeatherLayerInfo{WeatherLayer::Visibility, "visibility", tl("Visibility"), "SM", {}, 0,
                            {{0.0f, 0xB4A21CAF, tl("under 1")}, {1.0f, 0xB4B91C1C, tl("1 to 3")}, {3.0f, 0xB41D4ED8, tl("3 to 5")},
                             {5.0f, 0, ""}}, true};
    out << WeatherLayerInfo{WeatherLayer::Wind, "wind", tl("Wind"), "kt", altitudes, kDefaultAltitude,
                            {{10.0f, 0x96BAE6FD, "10"}, {20.0f, 0xA07DD3FC, "20"}, {30.0f, 0xA034D399, "30"},
                             {50.0f, 0xA0A3E635, "50"}, {70.0f, 0xAAFACC15, "70"}, {90.0f, 0xAAFB923C, "90"},
                             {110.0f, 0xB4EF4444, "110"}, {140.0f, 0xB4A21CAF, "140"}}, true};
    out << WeatherLayerInfo{WeatherLayer::Temperature, "temperature", tl("Temperature"), "C", altitudes, kDefaultAltitude,
                            {{-200.0f, 0xAA4C1D95, "< -60"}, {-60.0f, 0xAA4338CA, "-60"}, {-45.0f, 0xAA1D4ED8, "-45"},
                             {-30.0f, 0xAA3B82F6, "-30"}, {-15.0f, 0xAA93C5FD, "-15"}, {0.0f, 0xAAFDE68A, "0"},
                             {10.0f, 0xAAFBBF24, "10"}, {20.0f, 0xAAF97316, "20"}, {30.0f, 0xAAB91C1C, "30"}}, true};
    return out;
}

} // namespace

const LayerBand* WeatherLayerInfo::band(float value) const {
    const LayerBand* found = nullptr;
    for (const LayerBand& b : bands) {
        if (!(value >= b.from)) break; // also for NaN
        found = &b;
    }
    return found && found->argb ? found : nullptr;
}

QString WeatherLayerInfo::fullName(int level) const {
    return level >= 0 && level < levels.size() ? QString("%1 (%2)").arg(name, levels[level]) : name;
}

const QList<WeatherLayerInfo>& weatherLayers() {
    static const QList<WeatherLayerInfo> layers = buildLayers();
    return layers;
}

const WeatherLayerInfo& weatherLayerInfo(WeatherLayer layer) {
    for (const WeatherLayerInfo& info : weatherLayers()) {
        if (info.layer == layer) return info;
    }
    return weatherLayers().first();
}

int altitudeLevelPa(int level) {
    return level > 0 && level < static_cast<int>(std::size(kAltitudes)) ? kAltitudes[level].pressurePa : 0;
}

int nearestTurbulenceLevel(double altitudeFt) {
    const int ft = static_cast<int>(std::lround(altitudeFt / 1000.0)) * 1000;
    return ft < kTurbulenceLowestFt || ft > kTurbulenceHighestFt ? -1 : (ft - kTurbulenceLowestFt) / 1000;
}

QString describeTurbulence(double edr) {
    const QString name = edr >= 0.45 ? tl("severe, ") : edr >= 0.20 ? tl("moderate, ") : edr >= 0.15 ? tl("light, ") : "";
    return name + QString("EDR %1").arg(edr, 0, 'f', 2);
}

int nearestAltitudeLevel(int altitudeFt) {
    int best = 1;
    for (int level = 2; level < static_cast<int>(std::size(kAltitudes)); ++level) {
        const auto away = [altitudeFt](int l) { return std::abs(isaPressureAltitudeFt(kAltitudes[l].pressurePa) - altitudeFt); };
        if (away(level) < away(best)) best = level;
    }
    return best;
}

double turbulenceLevelPa(int level) { return isaPressurePa(kTurbulenceLowestFt + level * 1000.0); }

double isaPressureAltitudeFt(double pressurePa) {
    if (pressurePa <= 0.0) return 0.0;
    if (pressurePa >= kTropopausePa) return kTroposphereFt * (1.0 - std::pow(pressurePa / 101325.0, kTroposphereExponent));
    return kTropopauseFt + kStratosphereScaleFt * std::log(kTropopausePa / pressurePa);
}

double isaPressurePa(double altitudeFt) {
    if (altitudeFt <= kTropopauseFt) return 101325.0 * std::pow(1.0 - altitudeFt / kTroposphereFt, 1.0 / kTroposphereExponent);
    return kTropopausePa * std::exp(-(altitudeFt - kTropopauseFt) / kStratosphereScaleFt);
}

QString describeFieldValue(const WeatherField& field, double latDeg, double lonDeg) {
    const auto row = field.values.row(latDeg);
    const auto column = field.values.column(lonDeg);
    const float v = weatherLayerInfo(field.layer).smooth ? field.values.at(row, column) : field.values.nearest(row, column);
    const auto feet = [](float ft) {
        // Not QLocale::c(), which leaves out the thousands separator
        return textLocale().toString(static_cast<int>(std::lround(std::max(0.0f, ft) / 100.0f)) * 100) + " ft";
    };
    switch (field.layer) {
        case WeatherLayer::CloudTops:
        case WeatherLayer::CloudBase:
            return std::isnan(v) ? tl("no cloud") : feet(v);
        case WeatherLayer::Storms: {
            if (std::isnan(v)) return tl("none", "weather");
            QString text = tl("top ") + feet(v);
            const float base = field.stormBaseFt.nearest(row, column);
            const float cover = field.stormCoverPct.nearest(row, column);
            if (!std::isnan(base)) text += tl(", base ") + feet(base);
            if (!std::isnan(cover)) text += tl(", %1% of the area").arg(static_cast<int>(std::lround(cover)));
            return text;
        }
        case WeatherLayer::Turbulence:
            return describeTurbulence(v);
        case WeatherLayer::CloudCover:
            return QString("%1%").arg(static_cast<int>(std::lround(v)));
        case WeatherLayer::Visibility:
            return v >= 10.0f ? QStringLiteral("10+ SM") : QString("%1 SM").arg(v, 0, 'f', 1);
        case WeatherLayer::Temperature:
            return QString("%1 C").arg(static_cast<int>(std::lround(v)));
        case WeatherLayer::Wind: {
            const double east = field.windEast.at(row, column);
            const double north = field.windNorth.at(row, column);
            const int speed = static_cast<int>(std::lround(std::hypot(east, north)));
            if (speed < 1) return tl("calm");
            const int from = static_cast<int>(std::lround(geo::normalizeDeg(std::atan2(-east, -north) / geo::toRad(1.0)))) % 360;
            return QString("%1 deg / %2 kt").arg(from == 0 ? 360 : from, 3, 10, QChar('0')).arg(speed);
        }
        default:
            return QString("%1 mm/h").arg(v, 0, 'f', 1);
    }
}

} // namespace apron
