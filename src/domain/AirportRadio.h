#pragma once

#include "AviationCalc.h"

namespace apron {

QString frequencyText(int khz); // "118.705"

// "ATIS 126.500 | GND 121.905, 121.830 | TWR 118.930"; empty when nothing is known
QString radioLine(const Airport& airport);

const LandingAid* landingAidOf(const Airport& airport, const QString& runway); // null when the runway has none
// All of it for the airports of a mission, with the landing aid of the planned runway. Airports without any are left out.
struct AirportRadio {
    QString role; // DEP, ARR or ALT
    QString icao;
    QString line;
    QString runway;     // "25", with the next one
    QString landingAid; // empty when the runway has none
};
QList<AirportRadio> radioOf(const MissionInputs& inputs, const MissionMetrics& metrics);

QString landingAidText(const LandingAid& aid); // "ILS CAT III 110.500, LBO, 245°"

} // namespace apron
