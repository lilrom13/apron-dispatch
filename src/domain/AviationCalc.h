#pragma once

#include "Taf.h"
#include "Units.h"
#include "FuelPlanner.h"
#include "Models.h"
#include "PerformanceTables.h"
#include "PostFlight.h"
#include "RunwayPerformance.h"
#include "RunwayPlanning.h"
#include "WeightBalance.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <memory>
#include <optional>

namespace apron {

enum class AlertLevel {
    Info,
    Warning,
    Danger
};

struct MissionAlert {
    AlertLevel level = AlertLevel::Info;
    QString title;
    QString detail;
};

// Planned runway at one end of the flight, with the wind on it.
struct RunwayPlan {
    QString airportIcao;
    bool hasRunwayData = false;          // the airport has a runway list
    std::optional<RunwayEnd> end;        // selected runway direction
    RunwaySource source = RunwaySource::None;
    int availableFt = 0;                 // takeoff: runway length; landing: landing distance;
                                         // without runway data: the airport's longest runway
    bool windKnown = false;              // METAR wind with a direction
    bool windVariable = false;
    int windSpeedKts = 0;
    std::optional<WindComponents> wind;      // steady wind
    std::optional<WindComponents> gustWind;  // with the gust speed, when reported
    QString label() const;               // "27 (ROUTE)" or "LONGEST 9843 FT"
};

// Takeoff conditions for performance: METAR temperature/QNH when fetched, otherwise ISA.
struct TakeoffConditions {
    int elevationFt = 0;
    int pressureAltFt = 0;
    int oatC = 15;
    bool tempFromMetar = false;
    bool qnhFromMetar = false;
    std::optional<double> qnhHpa;
    QString sourceLabel() const;         // "METAR" or "ISA"
};

// Default planning limits used when the aircraft has none configured.
constexpr int kDefaultMaxCrosswindKts = 25;
constexpr int kDefaultMaxTailwindKts = 10;

// The runway surface a mission is worked out for.
struct RunwaySurfaceChoice {
    QString surface = kDryRunway;
    bool fromMetar = false;  // rain or snow in the METAR, not chosen by the dispatcher
    bool snowOrIce = false;  // the METAR has snow or ice and no surface was chosen
    QString label() const;   // "WET (METAR)"
};
RunwaySurfaceChoice runwaySurface(const QString& chosen, const StationWeather* weather);
// "WET (METAR) | TAILWIND 4 KT | 0.6 % UPHILL", empty for a dry level runway without wind
QString runwayStateLabel(const RunwayState& state, const RunwaySurfaceChoice& surface);

struct MissionMetrics {
    int distanceNm = 0;          // route distance when an LNM route is attached, else great-circle
    int distanceKm = 0;
    bool distanceFromRoute = false;
    int greatCircleNm = 0;
    int initialBearing = 0;
    int estimatedMinutes = 0;
    QDateTime etaUtc;
    int cruiseAltitudeFt = 0;              // of the flight plan, else the usual one for the distance
    std::optional<RouteWind> cruiseWind;   // from the route forecast; counted in the time and the fuel
    FlightPath path;                       // from the tables, or with usual climb and descent rates
    QList<RouteHazard> routeHazards;       // along that path
    int alternateDistanceNm = 0;
    int alternateDistanceKm = 0;
    int alternateMinutes = 0;
    int paxCount = 0;
    double cargoWeightKg = 0;
    double baggageWeightKg = 0;
    double estimatedPaxWeightKg = 0;
    double totalLoadKg = 0;
    FuelPlan fuel;
    WeightBalanceResult wb;
    RunwayPlan depRunway;
    RunwayPlan arrRunway;
    TakeoffConditions takeoffConditions;
    bool hasPerformanceTables = false;     // the aircraft has an aircraft file; without one the next two are empty
    std::optional<FlightProfile> flightProfile;
    std::optional<TakeoffResult> takeoff;
    QList<WeightLimit> takeoffLimits;      // the lowest first
    std::optional<LandingResult> landing;
    TakeoffConditions landingConditions;
    std::optional<double> climbOutPercent;      // with one engine after takeoff
    std::optional<double> missedApproachPercent; // with one engine
    int oneEngineCeilingFt = 0;                 // 0 = not in the aircraft file
    RunwaySurfaceChoice depSurface;
    RunwaySurfaceChoice arrSurface;
    std::optional<TafOutlook> depForecast; // from the TAF, at the departure
    std::optional<TafOutlook> arrForecast; // and at the arrival
    std::optional<TafOutlook> altForecast;
    QList<MissionAlert> alerts;

    int countAlerts(AlertLevel level) const;
    // "AT ETA 14:35Z  IFR, 310/12KT, ..." for each time the flight needs this airport; without a TAF for it empty
    QStringList forecastLines(const QString& icao) const;
};

// What the planned flights of an aircraft take before a mission starts.
struct AircraftUse {
    int flights = 0;
    int minutes = 0;
};

// One mission of a trip
struct TripLeg {
    QString missionId;
    QString missionCode;
    QString departureIcao;
    QString arrivalIcao;
    QDateTime from;
    QDateTime to;
};

// "LEG 2 OF 3", empty when the mission is not one of them
QString tripPlace(const QList<TripLeg>& trip, const QString& missionId);
// "3 legs, 4h 35m of flight, 2026-12-15 08:00Z to 2026-12-16 11:10Z"
QString tripSummary(const QList<TripLeg>& trip);

// Everything a mission's metrics depend on besides the mission itself.
struct MissionInputs {
    const Airport* dep = nullptr;
    const Airport* arr = nullptr;
    const Aircraft* ac = nullptr;
    const Airport* alt = nullptr;
    const PerformanceTables* tables = nullptr; // of the aircraft's type (optional)
    QList<MaintenanceStatus> maintenance; // assigned aircraft's items (optional)
    AircraftUse usedBefore;               // counts against what remains of them
    double landingFactor = DispatchSettings{}.landingFactor;
    // For the printed briefing
    QString airlineName = DispatchSettings{}.airlineName;
    QString airlineLogo; // as in DispatchSettings
    QString airlineColour;
    QString picLicence;
    QString sicLicence;
    QString landedIcao; // after a diversion
    int burnCorrectionPct = 0; // in `tables` already; the estimate for a category needs it
    QList<TripLeg> trip;       // all legs by departure time, empty for a single flight
    WeatherMinimums minimums;  // of the airline
    FuelInTanks inTanks;
    QDateTime arrivalGuessUtc; // for the notices: the metrics are not known yet
    // Airports with the runways closed that a notice closes; dep, arr and alt point to them
    QList<std::shared_ptr<const Airport>> withNotices;
};

QString crewNameWithLicence(const QString& name, const QString& licence, const QString& ifUnnamed);

int calculateDistanceNm(const Airport& dep, const Airport& arr);
// The mission has a route, and it goes from this departure to this arrival. An airport can be changed after a route was
// attached; the old route must not give the distance and the fuel then. By the code of the airport, or its position.
bool routeFitsAirports(const ProposedRoute& route, const Airport* dep, const Airport* arr);
int calculateInitialBearing(const Airport& dep, const Airport& arr);
int nmToKm(int nm);
int estimateFlightMinutes(int distanceNm, int cruiseSpeedKts = 450);

QString formatDuration(int minutes);
QString formatCoordinate(double value, bool isLatitude);
QDateTime parseUtcDateTime(const QString& isoStr);
QString formatUtcDateTime(const QString& isoStr);
QString formatUtcTimeOnly(const QDateTime& dt);
QString formatWind(const StationWeather& wx);       // "270/15G25KT", "VRB03KT", "CALM"

// Weather fetch timestamps. Weather older than kWeatherStaleMinutes should be fetched again
// before release.
constexpr int kWeatherStaleMinutes = 90;
QString formatAgeMinutes(qint64 minutes);           // "JUST NOW", "12 MIN", "2 H 05 MIN", "3 DAYS"
QString formatAgeAgo(qint64 minutes);               // "JUST NOW", "12 MIN AGO", ...
std::optional<qint64> weatherAgeMinutes(const WeatherBriefing& wx, const QDateTime& nowUtc);
bool isWeatherStale(const WeatherBriefing& wx, const QDateTime& nowUtc);
// "FETCHED 2026-12-15 08:05Z (12 MIN AGO)", "NOT FETCHED"
QString weatherFetchStamp(const WeatherBriefing& wx, const QDateTime& nowUtc);
// Short form for narrow places: "09:48Z, 12 MIN AGO" (date added when not today), "NOT FETCHED"
QString weatherFetchShort(const WeatherBriefing& wx, const QDateTime& nowUtc);
// "07:50Z" from a station's METAR observation time, empty when unknown
QString metarObservedLabel(const StationWeather& st);
QString formatWindComponents(const RunwayPlan& rwy); // "HW 12 / XW 8R (G 14R)"

RunwayPlan planRunway(
    const Airport* airport,
    const QString& plannedIdent,
    const QString& flightPlanIdent,
    const StationWeather* weather,
    int preferMinLengthFt,
    bool forLanding
);

TakeoffConditions takeoffConditions(const Airport* dep, const RunwayPlan& rwy, const StationWeather* weather);

MissionMetrics computeMissionMetrics(const Mission& mission, const MissionInputs& inputs);

MissionMetrics computeMissionMetrics(
    const Mission& mission,
    const Airport* dep,
    const Airport* arr,
    const Aircraft* ac,
    const Airport* alt = nullptr
);

// Values for the dispatch sign-off block, shared by the text and printed briefings.
struct SignOffBlock {
    bool isSigned = false;
    QString dispatcher;
    QString license;
    QString pic;
    QString stampUtc;
    QString releaseCode;
};
SignOffBlock signOffBlock(const Mission& mission, const QString& issuedUtc);

// Fields covered by a dispatch release. Changing any of them after sign-off invalidates it.
// Weather, post-flight data and the sign-off itself are excluded.
QString dispatchFingerprint(const Mission& mission);

QString buildPlainTextBriefing(
    const Mission& mission,
    const MissionInputs& inputs,
    const MissionMetrics& metrics
);

QString buildPlainTextBriefing(
    const Mission& mission,
    const Airport* dep,
    const Airport* arr,
    const Aircraft* ac,
    const Airport* alt = nullptr
);

} // namespace apron
