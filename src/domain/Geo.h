#pragma once

namespace apron::geo {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthRadiusNm = 3440.065;

double toRad(double deg);
double toDeg(double rad);

// Haversine great-circle distance in nautical miles.
double greatCircleNm(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg);

// Initial true course from point 1 to point 2, 0..360.
double initialBearingDeg(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg);

// Point at a fraction (0..1) of the great circle from point 1 to point 2.
void greatCirclePoint(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg, double fraction,
                      double& outLatDeg, double& outLonDeg);

// Normalises any angle to 0..360.
double normalizeDeg(double deg);

// Signed smallest difference a - b in -180..180.
double angleDiffDeg(double a, double b);

// True when coordinates are finite, in range, and not unset (0, 0).
bool hasValidCoordinates(double latDeg, double lonDeg);

// Pressure altitude from field elevation and QNH (ICAO standard atmosphere).
double pressureAltitudeFt(double elevationFt, double qnhHpa);

// ISA temperature at a pressure altitude.
double isaTempC(double pressureAltFt);

} // namespace apron::geo
