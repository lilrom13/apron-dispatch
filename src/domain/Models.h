#pragma once

#include "MissionStatus.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <optional>

namespace apron {

// Kept for callers that still work with status strings (filters, legacy data).
inline bool isSignedMissionStatus(const QString& status) {
    const auto s = missionStatusFromString(status);
    return s.has_value() && isSignedStatus(*s);
}

inline QStringList flightTypeList() {
    return {"Charter", "Owner Flight", "Cargo / Payload", "Ferry / Positioning", "Medical / Evac"};
}

inline QStringList aircraftCategoryList() {
    return {"Very Light Jet", "Light Jet", "Midsize Jet", "Super-Midsize Jet", "Heavy Jet", "Ultra-Long-Range", "Turboprop"};
}

inline QStringList passengerRoleList() {
    return {"VIP", "Guest", "Security", "Medical", "Crew"};
}

inline QStringList airportTypeList() {
    return {"large_airport", "medium_airport", "small_airport", "heliport", "seaplane_base", "balloonport", "closed"};
}

// "medium_airport" (as OurAirports writes it) -> "Medium airport"
inline QString airportTypeLabel(const QString& type) {
    QString label = type;
    label.replace('_', ' ');
    if (!label.isEmpty()) label[0] = label[0].toUpper();
    return label;
}

inline QStringList continentCodeList() {
    return {"EU", "NA", "AS", "AF", "SA", "OC", "AN"};
}

inline QStringList loadStationKindList() {
    return {"Pax", "Baggage", "Cargo"};
}

constexpr int kStandardPaxWeightKg = 84;
constexpr int kCarryOnKg = 8;

struct CountryInfo {
    QString id;
    QString code;      // ISO 3166-1 alpha-2 (CountryResource.attributes.code)
    QString name;      // CountryResource.attributes.name
    QString continent; // Continent enum: AF, AN, AS, EU, NA, OC, SA
};

// One physical runway with both ends (OurAirports runways.csv layout).
struct Runway {
    QString leIdent;               // low end, e.g. "09"
    QString heIdent;               // high end, e.g. "27"
    int lengthFt = 0;
    int widthFt = 0;
    QString surface;
    bool lighted = false;
    bool closed = false;
    double leHeadingTrue = -1.0;   // < 0 = unknown (estimated from ident)
    double heHeadingTrue = -1.0;
    int leDisplacedThresholdFt = 0;
    int heDisplacedThresholdFt = 0;
    std::optional<int> leElevationFt;
    std::optional<int> heElevationFt;
};

// One parking stand / ramp start at an airport (imported from X-Plane apt.dat row 1300 or entered manually).
struct ParkingSpot {
    QString name;                 // e.g. "G1_1", "D Falcon 1", "Gate A4"
    double latitude = 0.0;
    double longitude = 0.0;
    double headingTrueDeg = 0.0;
    QString type = "tie_down";    // gate, tie_down, hangar, misc
    QString aircraftTypes;        // e.g. "jets|turboprops|props"
    QString sizeCode;             // ICAO wingspan code A..F (from apt.dat row 1301)
};

struct RadioFrequency {
    QString kind; // ATIS, UNICOM, DEL, GND, TWR, APP or DEP
    int khz = 0;
};

struct LandingAid {
    QString runway; // "25"
    QString ident;
    QString category; // "ILS CAT III" or "LOC"
    int khz = 0;
    int courseMag = 0;
};

struct AirportNotice { // a NOTAM, see AirportNotices.h
    QString number;  // "A1234/26"
    QString text;
    QString fromUtc; // yyyy-MM-ddTHH:mm, empty = already in effect
    QString untilUtc; // empty = until further notice
    QString closes;  // "09/27", "AIRPORT", empty = nothing
};

struct Airport {
    QString id;
    QString icao;
    QString iata;
    QString name;
    QString city;
    QString country;
    QString countryCode;
    QString continent;
    QString regionName;
    QString airportType;
    double latitude = 0.0;
    double longitude = 0.0;
    std::optional<int> elevationFt;
    std::optional<int> longestRunwayFt; // Manual value; derived from runways when they are known
    QString fboName;
    QString notes;
    QString createdAt;
    QString updatedAt;
    QList<Runway> runways;
    QList<ParkingSpot> parkingSpots;
    double fuelPricePerGal = 0.0; // 0 = the usual price of the airline
    QList<RadioFrequency> frequencies; // these two from X-Plane
    QList<LandingAid> landingAids;
    QList<AirportNotice> notices;
    QString timeZone; // "Europe/Paris", empty = from the country, see Daylight.h

    const ParkingSpot* findParkingSpot(const QString& spotName) const {
        const QString want = spotName.trimmed();
        if (want.isEmpty()) return nullptr;
        for (const auto& s : parkingSpots) {
            if (s.name.compare(want, Qt::CaseInsensitive) == 0) return &s;
        }
        return nullptr;
    }
    QString openingHours; // local time, "06:00-23:00", see OpeningHours.h; empty = not known
};

// A loading position (seat row, baggage compartment, cargo hold) with its arm.
struct LoadStation {
    QString name;
    QString kind = "Pax";  // "Pax", "Baggage" or "Cargo"
    double armIn = 0.0;    // inches aft of datum
    int maxLbs = 0;        // 0 = no structural limit entered
    int seats = 0;         // Pax stations only
};

// CG envelope sample: forward/aft limits at a given gross weight.
struct CgLimitPoint {
    int weightLbs = 0;
    double fwdArmIn = 0.0;
    double aftArmIn = 0.0;
};

struct WeightBalanceSpec {
    int bowLbs = 0;          // Basic Operating Weight (incl. crew)
    double bowArmIn = 0.0;
    int maxRampLbs = 0;
    int mtowLbs = 0;
    int mlwLbs = 0;
    int mzfwLbs = 0;
    double fuelArmIn = 0.0;
    QList<LoadStation> stations;
    QList<CgLimitPoint> envelope;

    bool hasWeights() const { return bowLbs > 0 && mtowLbs > 0; }
    bool hasCg() const { return !envelope.isEmpty() && bowArmIn > 0.0; }
};

struct OperatingLimits {
    int maxCrosswindKts = 0; // 0 = not set
    int maxTailwindKts = 0;  // 0 = not set
};

struct MaintenanceItem {
    QString id;
    QString name;
    double intervalHours = 0.0; // 0 = not hour-limited
    int intervalCycles = 0;     // 0 = not cycle-limited
    int intervalDays = 0;       // 0 = not calendar-limited
    double lastDoneHours = 0.0; // airframe hours when last done
    int lastDoneCycles = 0;
    QString lastDoneDate;       // yyyy-MM-dd
    QString notes;
};

struct Defect { // of an aircraft, see TechnicalLog.h
    QString id;
    QString reportedOn;  // yyyy-MM-dd, as the other dates
    QString missionCode; // of the flight it was found on
    QString text;
    QString deferredTo; // may be flown with until the end of this day; empty = keeps the aircraft on the ground
    int maxFlightLevel = 0; // 0 = no limit
    QString restriction;
    QString fixedOn; // empty = not yet
    QString work;
};

// How this aircraft files its flight plans; empty = the usual, see AtcFlightPlan.h
struct AtcSettings {
    QString callsign;
    QString equipment; // "SDFGRWY/S"
    QString pbn;       // "B2D2O2S1"
};

struct Aircraft {
    QString id;
    QString tailNumber;
    QString icaoType;
    QString model;
    // 0 / empty = not set for this tail: the aircraft file of its type gives it, else an estimate
    // (domain/AircraftSpec.h). The same for the weights of wb and for limits.
    QString category;
    int maxPassengers = 0;
    double maxPayloadKg = 0;
    int cruiseSpeedKts = 0;
    int maxRangeNm = 0;
    int minRunwayFt = 0;
    QString homeBaseIcao;
    QString notes;
    QString createdAt;
    QString updatedAt;
    WeightBalanceSpec wb;
    OperatingLimits limits;
    double baseAirframeHours = 0.0; // hours/cycles before tracking in this app
    int baseCycles = 0;
    QList<MaintenanceItem> maintenance;
    int burnCorrectionPct = 0; // this tail burns so much more (or less) than its aircraft file or its category says
    int charterPricePerHour = 0; // what a customer pays, for a block hour as planned
    int costPerHour = 0;         // maintenance, insurance, lease: without fuel and crew
    QString checklists; // text for parseChecklists(); empty = those of another tail of its type, else the standard ones
    QString emergencyChecklists; // same format; empty = those of another tail of its type, else none
    QList<Defect> defects;
    AtcSettings atc;
    QString xplaneFile; // the aircraft to fly it with in X-Plane, see SimFlight.h
};

struct Passenger {
    QString id;
    QString fullName;
    QString role = "VIP";
    QString documentRef;
    bool hasCarryOn = true;
    double baggageKg = kCarryOnKg;
    QString notes;
    double weightKg = kStandardPaxWeightKg;
};

struct PayloadInfo {
    bool hasPayload = false;
    QString description;
    double weightKg = 0;
    double baggageWeightKg = 0;
    QString specialHandling;
};

struct RouteWaypoint {
    QString ident;
    QString name;
    QString type;   // AIRPORT, WAYPOINT, VOR, NDB, USER
    QString airway; // Airway leading into this waypoint (empty = DCT)
    double latitude = 0.0;
    double longitude = 0.0;
    int altitudeFt = 0;
};

struct ProposedRoute {
    bool hasRoute = false;
    QString sourceFilePath;
    QString flightRules = "IFR";
    int cruisingAltFt = 0;
    QString departureIdent;
    QString departureRunway;
    QString destinationIdent;
    QString destinationRunway;
    QString alternateIdent;
    QString sid;
    QString star;
    QString approach;
    QString routeString;
    int routeDistanceNm = 0;
    QList<RouteWaypoint> waypoints;
    QString origin; // "SimBrief", "Apron Dispatch"; empty = Little Navmap
};

// Observed / forecast weather for one aerodrome (METAR & TAF, from X-Plane or aviationweather.gov).
struct StationWeather {
    QString icao;
    QString metarRaw;
    QString tafRaw;
    QString observedUtc;      // yyyy-MM-ddTHH:mmZ
    QString flightCategory;   // VFR, MVFR, IFR, LIFR
    std::optional<double> tempC;
    std::optional<double> dewpointC;
    std::optional<double> qnhHpa;
    std::optional<int> windDirDegTrue; // empty when variable or not reported; 0 with 0 kt when calm
    bool windVariable = false;
    int windSpeedKts = 0;
    std::optional<int> windGustKts;
    QString visibility;
    std::optional<int> ceilingFt;
};

// Average over the route at one altitude.
struct RouteWind {
    int altitudeFt = 0;
    int headwindKts = 0; // negative = tailwind
    std::optional<int> tempC;
};

// A stretch of the route with thunderstorms, or with turbulence at one altitude.
struct RouteHazard {
    static constexpr auto kStorm = "storm";
    static constexpr auto kTurbulence = "turbulence";
    QString kind;
    int fromNm = 0;
    int toNm = 0;
    int baseFt = 0;
    int topFt = 0;
    double value = 0.0;  // storms: percent of the area; turbulence: EDR
    bool severe = false;
};

// The altitude along a route: a straight climb, the cruise, a straight descent.
struct FlightPath {
    int cruiseFt = 0;
    double totalNm = 0.0;
    double climbNm = 0.0;
    double descentNm = 0.0;
    double altitudeAt(double nm) const {
        const double up = climbNm > 0.0 ? nm / climbNm : 1.0;
        const double down = descentNm > 0.0 ? (totalNm - nm) / descentNm : 1.0;
        return cruiseFt * std::clamp(std::min(up, down), 0.0, 1.0);
    }
};

// X-Plane's forecast along the route of a mission, as short as the planning needs it.
struct RouteForecast {
    QString validUtc;    // the moment it is for
    QString routeKey;    // the route it was made for, see routeKeyOf()
    QList<RouteWind> winds; // by altitude, ascending
    QList<RouteHazard> hazards;

    bool isValid() const { return !winds.isEmpty(); }
};

struct WeatherBriefing {
    QString fetchedAtUtc;
    QString source;           // what X-Plane's weather was for; empty when it came from aviationweather.gov
    QList<StationWeather> stations;
    RouteForecast route;      // empty without X-Plane's forecast files

    const StationWeather* find(const QString& icao) const {
        for (const auto& s : stations) {
            if (s.icao.compare(icao, Qt::CaseInsensitive) == 0) return &s;
        }
        return nullptr;
    }
};

// Actuals recorded after the flight.
struct PostFlightRecord {
    bool recorded = false;
    QString offBlockUtc;  // yyyy-MM-ddTHH:mm
    QString takeoffUtc;
    QString landingUtc;
    QString onBlockUtc;
    int fuelOutLbs = 0;   // fuel on board at off-block
    int fuelInLbs = 0;    // fuel remaining at on-block
    int landings = 1;
    QString actualPic;
    QString actualSic;
    QString remarks;
    QString landedAirportId; // empty = the planned arrival, else a diversion or a return
    int burnCorrectionPct = 0; // the aircraft's when it was flown: its plan stays the plan it was flown with
};

struct MissionChange { // one line of the history of a mission
    QString atUtc; // yyyy-MM-ddTHH:mm
    QString by;
    QString what;
};

struct Mission {
    QString id;
    QString missionCode;
    QString title;
    MissionStatus status = MissionStatus::Draft;
    QString flightType = "Charter";
    QString departureAirportId;
    QString arrivalAirportId;
    QString alternateAirportId; // Optional IFR diversion alternate
    QString aircraftId;
    QString departureDateTimeUtc; // Format: yyyy-MM-ddTHH:mm
    std::optional<int> estimatedFlightMinutes;
    QList<Passenger> passengers;
    QString passengerNotes;
    PayloadInfo payload;
    QString captainName;
    QString firstOfficerName;
    QString departureFbo;
    QString arrivalFbo;
    QString cateringNotes;
    QString groundTransportNotes;
    QString operationalNotes;
    ProposedRoute proposedRoute;
    // Dispatch sign-off (populated automatically once mission is Briefed)
    QString briefedAtUtc;
    QString dispatcherName;
    QString dispatcherLicense;
    QString picSignature;
    QString dispatchReleaseCode;
    QString createdAt;
    QString updatedAt;
    // Schema v2
    QString departureRunway;   // planned runway end ident ("27"); empty = automatic
    QString arrivalRunway;
    QString departureParking;  // planned departure parking stand / gate name (optional)
    QString arrivalParking;    // planned arrival parking stand / gate name (optional)
    QString departureSurface;  // "dry", "wet" or a condition of the aircraft file; empty = from the METAR
    QString arrivalSurface;
    QString takeoffFlaps;      // a setting of the aircraft file; empty = its standard one
    QString landingFlaps;
    bool antiIce = false;      // on for the whole flight: takeoff, climbs and fuel
    int extraFuelLbs = 0;      // on top of the fuel plan
    QString signedFingerprint; // dispatchFingerprint() at sign-off
    QString signedAircraftFile; // identity() of the aircraft file at sign-off, "none" without one; empty = not known
    WeatherBriefing weather;
    PostFlightRecord postFlight;
    int agreedPrice = 0; // for the whole flight; 0 = by the hour
    QString tripId; // of the mission that the trip began with; empty for that one and for a mission without a trip
    QList<MissionChange> history;
};

// The same for all legs of a trip
inline QString tripKey(const Mission& m) { return m.tripId.isEmpty() ? m.id : m.tripId; }

// Someone flying or working for the airline. Missions keep the name only, so they stay as flown.
struct CrewMember {
    QString name;
    QString position = "Captain"; // one of crewPositions()
    QString licence;
    QString licenceExpiry; // yyyy-MM-dd, optional, as the next one
    QString medicalExpiry;
    QString baseIcao;
    QString simbriefId;
    QString notes;
};

inline QStringList crewPositions() { return {"Captain", "First Officer", "Cabin Crew"}; }

// What a pilot may do, 0 = no limit. As usual for charter flights with two pilots.
struct CrewLimits {
    int maxDutyHours = 13;          // from an hour before the first flight to half an hour after the last
    int minRestHours = 10;          // between two duties
    int maxFlightHours28Days = 100;
};

// The weather the airline flies in, stricter than the law or the chart if it wants to. 0 = not checked.
struct WeatherMinimums {
    int ceilingFt = 0;
    double visibilitySm = 0.0;
    int maxWindKts = 0; // gusts included
};

// Prices and costs, in whole units of the currency but for the fuel. Off until the user wants it.
struct EconomySettings {
    bool enabled = false;
    QString currency = "EUR";
    double fuelPricePerGal = 5.5; // a US gallon
    int crewCostPerHour = 150;    // all pilots together, a block hour
    int airportFee = 400;         // landing and handling, for each landing
};

struct DispatchSettings {
    // The airline, on every screen and printed briefing
    QString airlineLogo; // PNG picture as Base64, empty = none
    QString airlineName = "Sample Virtual Airline";
    QString airlineCode = "VA"; // starts the mission codes
    QString airlineCallsign;
    // Dispatch office
    QString dispatcherName;
    QString dispatcherLicense;
    QString stationId = "LFPB-OPS-01";
    double landingFactor = 1.67; // runway needed at the planning stage = landing distance x this
    QString xplaneHost = "127.0.0.1";
    int xplaneUdpPort = 49000;
    QString xplaneFolder; // Optional X-Plane 12 root folder (auto-detected when empty)
    QString littleNavmapPath; // littlenavmap.exe; empty = the usual place, else asked once
    // Web view for a tablet
    int webServerPort = 8770;
    QString webServerCode; // created on the first start
    bool webServerAutoStart = false;
    bool webServerBriefing = false; // the whole briefing, with the names of crew and passengers
    CrewLimits crewLimits;
    EconomySettings economy;
    QString chartWebsite = "https://chartfox.org/{icao}"; // empty = none
    QString airlineColour; // "#0a246a", of the headings of the briefing and the name in the window; empty = none
    int minTurnaroundMin = 30; // of an aircraft between two flights, 0 = not checked
    WeatherMinimums minimums;
    bool loadsInPounds = false; // passengers, bags and cargo; else in kilograms
    bool weightsInKilograms = false; // fuel and aircraft weights; else in pounds
};

struct AppData {
    static constexpr int kCurrentSchemaVersion = 2;

    int schemaVersion = kCurrentSchemaVersion;
    QString defaultCaptain; // Default PIC (e.g. SimBrief Pilot ID)
    DispatchSettings settings;
    QList<Airport> airports;
    QList<Aircraft> aircraft;
    QList<Mission> missions;
    QList<CrewMember> crew;
};

} // namespace apron
