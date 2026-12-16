#include "LnmPerfParser.h"

#include <QFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>

namespace apron {

std::optional<Aircraft> parseLnmPerfXml(const QByteArray& xmlBytes, QString* errorOut) {
    QXmlStreamReader xml(xmlBytes);

    Aircraft ac;
    ac.category = "Light Jet";
    ac.perf.hasFuelProfile = true;

    bool foundAircraftPerf = false;
    bool fuelAsVolume = false;
    QString section;

    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = xml.name().toString();
            if (tag == "AircraftPerf") {
                foundAircraftPerf = true;
            } else if (tag == "Options" || tag == "Perf" || tag == "Climb" ||
                       tag == "Cruise" || tag == "Descent" || tag == "Alternate") {
                section = tag;
            } else if (section == "Options") {
                const QString text = xml.readElementText().trimmed();
                if (tag == "Name") ac.model = text;
                else if (tag == "AircraftType") ac.icaoType = text.toUpper();
                else if (tag == "Description") ac.notes = text;
                else if (tag == "FuelAsVolume") fuelAsVolume = (text == "1" || text.toLower() == "true");
                else if (tag == "JetFuel") ac.perf.jetFuel = (text == "1" || text.toLower() == "true");
            } else if (section == "Perf") {
                const QString text = xml.readElementText().trimmed();
                const double val = text.toDouble();
                if (tag == "ContingencyFuelPercent") ac.perf.contingencyPercent = val;
                else if (tag == "ExtraFuelLbsGal") ac.perf.extraFuelLbs = val;
                else if (tag == "MinRunwayLengthFt") ac.minRunwayFt = static_cast<int>(std::lround(val));
                else if (tag == "ReserveFuelLbsGal") ac.perf.reserveFuelLbs = val;
                else if (tag == "RunwayType") ac.perf.runwayType = text.toUpper();
                else if (tag == "TaxiFuelLbsGal") ac.perf.taxiFuelLbs = val;
                else if (tag == "UsableFuelLbsGal") ac.perf.usableFuelLbs = val;
            } else if (section == "Climb") {
                const double val = xml.readElementText().trimmed().toDouble();
                if (tag == "FuelFlowLbsGalPerHour") ac.perf.climbFuelFlowLph = val;
                else if (tag == "SpeedKtsTAS") ac.perf.climbSpeedKts = val;
                else if (tag == "VertSpeedFtPerMin") ac.perf.climbVertSpeedFpm = val;
            } else if (section == "Cruise") {
                const double val = xml.readElementText().trimmed().toDouble();
                if (tag == "FuelFlowLbsGalPerHour") ac.perf.cruiseFuelFlowLph = val;
                else if (tag == "SpeedKtsTAS") ac.cruiseSpeedKts = static_cast<int>(std::lround(val));
            } else if (section == "Descent") {
                const double val = xml.readElementText().trimmed().toDouble();
                if (tag == "FuelFlowLbsGalPerHour") ac.perf.descentFuelFlowLph = val;
                else if (tag == "SpeedKtsTAS") ac.perf.descentSpeedKts = val;
                else if (tag == "VertSpeedFtPerMin") ac.perf.descentVertSpeedFpm = val;
            } else if (section == "Alternate") {
                const double val = xml.readElementText().trimmed().toDouble();
                if (tag == "FuelFlowLbsGalPerHour") ac.perf.alternateFuelFlowLph = val;
                else if (tag == "SpeedKtsTAS") ac.perf.alternateSpeedKts = val;
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString tag = xml.name().toString();
            if (tag == "Climb" || tag == "Cruise" || tag == "Descent" || tag == "Alternate") {
                section = "Perf";
            } else if (tag == "Options" || tag == "Perf") {
                section.clear();
            }
        }
    }

    if (xml.hasError()) {
        if (errorOut) *errorOut = "XML parse error: " + xml.errorString();
        return std::nullopt;
    }
    if (!foundAircraftPerf || ac.model.isEmpty()) {
        if (errorOut) *errorOut = "Not a valid Little Navmap .lnmperf file (missing AircraftPerf/Name).";
        return std::nullopt;
    }

    // If profile specifies fuel in US gallons instead of lbs, convert to lbs (Jet-A ~6.7 lb/gal, Avgas ~6.0 lb/gal)
    if (fuelAsVolume) {
        const double lbsPerGal = ac.perf.jetFuel ? 6.7 : 6.0;
        ac.perf.usableFuelLbs *= lbsPerGal;
        ac.perf.taxiFuelLbs *= lbsPerGal;
        ac.perf.reserveFuelLbs *= lbsPerGal;
        ac.perf.extraFuelLbs *= lbsPerGal;
        ac.perf.climbFuelFlowLph *= lbsPerGal;
        ac.perf.cruiseFuelFlowLph *= lbsPerGal;
        ac.perf.descentFuelFlowLph *= lbsPerGal;
        ac.perf.alternateFuelFlowLph *= lbsPerGal;
    }

    // Estimate nominal range from usable fuel, reserve, taxi, contingency & cruise burn
    if (ac.perf.usableFuelLbs > 0.0 && ac.perf.cruiseFuelFlowLph > 0.0 && ac.cruiseSpeedKts > 0) {
        const double tripBudget = std::max(
            0.0,
            (ac.perf.usableFuelLbs - ac.perf.taxiFuelLbs - ac.perf.reserveFuelLbs - ac.perf.extraFuelLbs) /
                (1.0 + ac.perf.contingencyPercent / 100.0));
        const double hours = tripBudget / ac.perf.cruiseFuelFlowLph;
        ac.maxRangeNm = std::max(100, static_cast<int>(std::lround(hours * ac.cruiseSpeedKts)));
    }

    // The file does not say how large the aircraft is: a jet that burns little is a small one. The tail number is
    // left empty: a performance file describes a type, not a registration.
    constexpr double kVeryLightJetFlow = 700.0; // pounds per hour
    const bool smallJet = ac.perf.jetFuel && ac.cruiseSpeedKts >= 300 && ac.perf.cruiseFuelFlowLph > 0.0 && ac.perf.cruiseFuelFlowLph <= kVeryLightJetFlow;
    if (smallJet || ac.model.contains("VLJ", Qt::CaseInsensitive)) {
        ac.category = "Very Light Jet";
        ac.maxPassengers = 4;
        ac.maxPayloadKg = 590;
    } else {
        ac.category = ac.perf.jetFuel ? "Light Jet" : "Turboprop";
        ac.maxPassengers = 6;
        ac.maxPayloadKg = 750;
    }

    return ac;
}

std::optional<Aircraft> loadLnmPerfFile(const QString& filePath, QString* errorOut) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = "Could not open file: " + f.errorString();
        return std::nullopt;
    }
    return parseLnmPerfXml(f.readAll(), errorOut);
}

} // namespace apron
