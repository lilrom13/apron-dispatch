#include "Geo.h"

#include <algorithm>
#include <cmath>

namespace apron::geo {

double toRad(double deg) { return deg * kPi / 180.0; }
double toDeg(double rad) { return rad * 180.0 / kPi; }

double greatCircleNm(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
    const double lat1 = toRad(lat1Deg);
    const double lat2 = toRad(lat2Deg);
    const double dLat = toRad(lat2Deg - lat1Deg);
    const double dLon = toRad(lon2Deg - lon1Deg);
    const double sLat = std::sin(dLat / 2.0);
    const double sLon = std::sin(dLon / 2.0);
    const double a = sLat * sLat + std::cos(lat1) * std::cos(lat2) * sLon * sLon;
    const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1.0 - a)));
    return kEarthRadiusNm * c;
}

double initialBearingDeg(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
    const double lat1 = toRad(lat1Deg);
    const double lat2 = toRad(lat2Deg);
    const double dLon = toRad(lon2Deg - lon1Deg);
    const double y = std::sin(dLon) * std::cos(lat2);
    const double x = std::cos(lat1) * std::sin(lat2) - std::sin(lat1) * std::cos(lat2) * std::cos(dLon);
    return normalizeDeg(toDeg(std::atan2(y, x)));
}

void greatCirclePoint(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg, double fraction,
                      double& outLatDeg, double& outLonDeg) {
    const double d = greatCircleNm(lat1Deg, lon1Deg, lat2Deg, lon2Deg) / kEarthRadiusNm;
    if (d < 1e-9 || kPi - d < 1e-9) { // same point, or antipodal (no unique great circle)
        outLatDeg = fraction < 0.5 ? lat1Deg : lat2Deg;
        outLonDeg = fraction < 0.5 ? lon1Deg : lon2Deg;
        return;
    }
    const double a = std::sin((1.0 - fraction) * d) / std::sin(d);
    const double b = std::sin(fraction * d) / std::sin(d);
    const double lat1 = toRad(lat1Deg), lon1 = toRad(lon1Deg);
    const double lat2 = toRad(lat2Deg), lon2 = toRad(lon2Deg);
    const double x = a * std::cos(lat1) * std::cos(lon1) + b * std::cos(lat2) * std::cos(lon2);
    const double y = a * std::cos(lat1) * std::sin(lon1) + b * std::cos(lat2) * std::sin(lon2);
    const double z = a * std::sin(lat1) + b * std::sin(lat2);
    outLatDeg = toDeg(std::atan2(z, std::hypot(x, y)));
    outLonDeg = toDeg(std::atan2(y, x));
}

double normalizeDeg(double deg) {
    double d = std::fmod(deg, 360.0);
    if (d < 0.0) d += 360.0;
    return d;
}

double angleDiffDeg(double a, double b) {
    double d = std::fmod(a - b + 540.0, 360.0);
    if (d < 0.0) d += 360.0;
    return d - 180.0;
}

bool hasValidCoordinates(double latDeg, double lonDeg) {
    return std::isfinite(latDeg) && std::isfinite(lonDeg) &&
           std::abs(latDeg) <= 90.0 && std::abs(lonDeg) <= 180.0 &&
           (std::abs(latDeg) > 1e-6 || std::abs(lonDeg) > 1e-6);
}

double pressureAltitudeFt(double elevationFt, double qnhHpa) {
    if (qnhHpa <= 0.0) return elevationFt;
    // Height of the QNH pressure level below the 1013.25 hPa datum (ISA barometric formula).
    return elevationFt + 145366.45 * (1.0 - std::pow(qnhHpa / 1013.25, 0.190284));
}

double isaTempC(double pressureAltFt) {
    return std::max(-56.5, 15.0 - 1.98 * (pressureAltFt / 1000.0)); // constant above the tropopause
}

} // namespace apron::geo
