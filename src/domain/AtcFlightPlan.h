#pragma once

#include "AviationCalc.h"

#include <QUrl>

namespace apron {

// The flight plan for air traffic control in the ICAO form, as VATSIM and IVAO read it:
// (FPL-FHVLD-IG
// -C510/L-SDFGRWY/S
// -LFPB0800
// -N0340F350 NOVAN UM133 ABUDA
// -LFMN0120 EIDW
// -PBN/B2D2O2S1 DOF/261215 REG/FHVLD)
struct AtcFlightPlan {
    QString callsign;
    QString text;
    int persons = 0;
    int enduranceMin = 0;  // 0 = not known. Not in the text: the networks ask for these two next to it
    QStringList problems;  // what is missing, in sentences; the text is there all the same
};

// What the pilot files it with, empty = the usual: the registration, and the equipment of a modern jet or turboprop
AtcSettings usualAtcSettings(const Aircraft* aircraft);
AtcFlightPlan atcFlightPlan(const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics,
                            const AtcSettings& settings = {}, const QString& remarks = {});

// The page of VATSIM where flight plans are filed, with this one filled in
QUrl vatsimPrefileUrl(const AtcFlightPlan& plan);

} // namespace apron
