#pragma once

#include "app/ChangeHistory.h"
#include "AirportTableModel.h"
#include "FleetTableModel.h"
#include "MissionTableModel.h"
#include "RouteProfilePainter.h"
#include "WeatherChartPainter.h"
#include "domain/ArrivalBrief.h"
#include "domain/NavLog.h"
#include "domain/Economy.h"
#include "domain/FlightOffers.h"
#include "domain/FuelStops.h"
#include "domain/NearbyAirports.h"
#include "domain/AviationCalc.h"
#include "domain/Debrief.h"
#include "domain/FlightRecorder.h"
#include "domain/FlightStatistics.h"
#include "domain/FlightTracking.h"
#include "domain/Models.h"
#include "domain/BurnHistory.h"
#include "domain/PostFlight.h"
#include "domain/Scheduling.h"
#include "domain/WeatherWatch.h"
#include "services/AircraftTypeFile.h"
#include "services/DataStore.h"
#include "services/NavDataFiles.h"
#include "services/OsmTileProvider.h"
#include "services/PluginLinkServer.h"
#include "services/SimBriefImport.h"
#include "services/XPlaneClient.h"
#include "services/XPlaneForecastReader.h"
#include "services/XPlaneWeatherReader.h"

#include <QDate>
#include <QHash>
#include <QSet>
#include <QObject>
#include <QUrl>
#include <QStringList>
#include <map>
#include <utility>
#include <memory>
#include <optional>

class QFileSystemWatcher;
class QThread;
class QTimer;

namespace apron {

struct XPlaneAirport;
class WeatherApiClient;
class RunwayDataClient;
class WeatherWatchRunner;
struct WeatherWatchJob;
struct WeatherWatchJobResult;

struct OpsStats {
    int activeMissions = 0;
    int withPayload = 0;
    double activeCargoKg = 0;
    int totalPax = 0;
    int alertCount = 0;       // warnings + dangers on active missions
    int dangerCount = 0;      // dangers on active missions
    int maintenanceDue = 0;   // overdue or due-soon items across the fleet
};

struct AirportImportResult {
    int added = 0;
    int updated = 0;
    int withRunways = 0;      // airports that received runway data from the cached runway list
};

struct RunwayImportResult {
    bool ok = false;
    QString error;
    int airportsUpdated = 0;
    int runways = 0;
    QStringList notFound;     // directory airports absent from the runway list
};

struct ParkingImportResult {
    bool ok = false;
    QString error;
    int airportsUpdated = 0;
    int spots = 0;
    QStringList notFound;     // directory airports without 1300 ramp starts in X-Plane apt.dat
};

// A mission drafted from a flight plan plus the airports it needs that are not in the
// directory yet. Nothing is saved until the dispatcher accepts the mission.
struct PlanDraft {
    Mission mission;
    QList<Airport> pendingAirports; // ids start with kPendingAirportPrefix
};

inline constexpr const char* kPendingAirportPrefix = "pending-";

/**
 * Application-layer controller that owns the persistence store,
 * enforces the flight lifecycle and dispatch sign-off rules,
 * caches mission metrics, and keeps the shared Qt item models synchronized.
 */
struct FlightOffer {
    Mission mission; // not saved
    MissionMetrics metrics;
    std::optional<FlightMoney> money;
};

// A place to land on the way, with both legs worked out
struct FuelStop {
    FuelStopPlace place;
    StationWeather weather; // no metarRaw = not known
    MissionMetrics first;
    MissionMetrics second;
    int totalMinutes = 0;   // with the time on the ground
    std::optional<int> fuelPrice; // of what is burnt, when the airline counts money
    QString problem;        // the first thing that a leg cannot do
};

struct TripRequest {
    QStringList airports; // ICAO codes in order, two or more
    QDateTime departureUtc;
    int turnaroundMin = kTurnaroundMin;
    QString aircraftId;
    QString captain;
    QString firstOfficer;
    QString flightType = "Charter";
    QString title;
    bool withRoutes = false; // where one is found
};

struct RepeatRequest {
    QString missionId;
    bool wholeTrip = false;
    QSet<int> weekdays; // 1 = Monday
    QDate from;
    QDate to;
    bool withPassengers = false;
};

class DispatchController : public QObject {
    Q_OBJECT
public:
    explicit DispatchController(std::unique_ptr<IDataStore> store, QObject* parent = nullptr);
    ~DispatchController() override;

    // Store metadata & read accessors
    QString backendName() const;
    QString storageLocation() const;
    QString loadWarning() const;
    bool isReadOnly() const;
    const AppData& data() const;

    MissionTableModel* missionModel() const { return m_missionModel; }
    AirportTableModel* airportModel() const { return m_airportModel; }
    FleetTableModel* fleetModel() const { return m_fleetModel; }

    std::optional<Mission> findMission(const QString& id) const;
    const Airport* findAirport(const QString& id) const;
    const Airport* findAirportByIcao(const QString& icao) const;
    const Aircraft* findAircraft(const QString& id) const;

    // Metrics: cached per mission, recomputed whenever data changes.
    MissionInputs inputsFor(const Mission& mission) const;
    AircraftUse usedBefore(const Mission& mission) const; // by the planned flights of its aircraft
    MissionMetrics computeMetrics(const Mission& mission) const;  // uncached (dialog previews)
    // Of the other missions and the crew: a second flight at the same time, papers, too much work
    QList<MissionAlert> scheduleAlerts(const Mission& mission, const QDateTime& arrival) const { return m_schedule.alertsFor(mission, arrival); }
    QList<CrewStatusRow> crewStatus(const QDateTime& nowUtc) const; // the pilots of the crew list, then others who have flown
    const MissionMetrics* metricsFor(const QString& missionId) const;
    OpsStats computeOpsStats() const;
    const Schedule& schedule() const { return m_schedule; } // times of all missions
    // Before the takeoff of the followed flight: what is not as planned in the simulator; nothing when it says nothing
    std::optional<QStringList> departureProblems() const;
    // In the air: the descent and the landing with the weight of now and X-Plane's report of the arrival
    std::optional<ArrivalBrief> arrivalBrief(const RouteProgress& progress) const;
    // Of the followed flight, once it is in the air: late or early, and the next flight of its aircraft
    std::optional<Schedule::ArrivalOutlook> arrivalOutlook(const RouteProgress& progress) const;

    // Lifecycle
    QString nextMissionCode() const;
    bool isMissionCodeTaken(const QString& code, const QString& excludeMissionId = {}) const;
    QList<MissionStatus> allowedTransitionsFor(const QString& missionId) const;

    // Mission commands. Failures return nullopt / false and describe the reason in *errorOut.
    std::optional<Mission> saveMission(Mission mission, QString* errorOut = nullptr);
    std::optional<Mission> saveMissionWithAirports(Mission mission, const QList<Airport>& pendingAirports,
                                                   QString* errorOut = nullptr);
    std::optional<Mission> buildNextLeg(const QString& missionId) const; // not saved yet, for the mission dialog
    // The ones without a problem first, then by time. Empty without an aircraft or both airports.
    QList<FuelStop> fuelStops(const Mission& mission, int groundMin) const;
    // Makes two legs of the mission and gives the second one. Not once it is signed.
    std::optional<Mission> addFuelStop(const QString& missionId, const FuelStop& stop, int groundMin, QString* errorOut = nullptr);
    // The legs of a new trip as drafts, each as soon as the aircraft is ready after the one before. Not saved yet.
    QList<Mission> planTrip(const TripRequest& request, QString* errorOut = nullptr) const;
    // `notes` says which aircraft have none, and why
    QList<FlightOffer> flightOffers(const OfferRequest& request, QString* notes = nullptr) const;
    std::optional<Mission> createTrip(const TripRequest& request, QString* errorOut = nullptr); // gives the first leg
    // The legs that leave after this one and have not been started. Give the mission as it was before a change.
    QList<Mission> laterLegs(const Mission& mission) const;
    int moveMissions(const QList<Mission>& missions, int minutes, QString* errorOut = nullptr); // how many were moved
    std::optional<Mission> duplicateMission(const QString& missionId);
    // The same flight, or trip, on other days at the same time (UTC): one list for each day, without what is planned already.
    QList<QList<Mission>> planRepeats(const RepeatRequest& request) const;
    // The flights that are still to come, for the calendar of a phone; `count` tells how many. Cancelled ones are left out.
    QByteArray calendarOfPlannedFlights(const QDateTime& nowUtc, int* count = nullptr) const;
    int createRepeats(const RepeatRequest& request, QString* errorOut = nullptr); // how many missions were added
    bool deleteMission(const QString& missionId);
    std::optional<Mission> transitionMissionStatus(const QString& missionId, MissionStatus to,
                                                   QString* errorOut = nullptr);
    // Adds the defect, or replaces the one with its id.
    // The notices (NOTAMs) of airports by their code, in the place of those before; empty = none left
    void saveNotices(const QHash<QString, QList<AirportNotice>>& byIcao);
    // Adds to those that are known; airports outside the directory are left out. How many airports changed.
    int addNotices(const QList<NoticeOf>& notices);
    std::optional<Aircraft> saveDefect(const QString& aircraftId, Defect defect, QString* errorOut = nullptr);
    std::optional<Mission> recordPostFlight(const QString& missionId, const PostFlightRecord& record,
                                            QString* errorOut = nullptr);

    // METARs from X-Plane while it is connected, for the time of its weather; otherwise METARs and TAFs from
    // aviationweather.gov. Results arrive through weatherUpdated / weatherFailed, possibly right away.
    void fetchWeather(const QString& missionId);
    // METARs and TAFs of the real world now, from aviationweather.gov, whatever X-Plane flies in.
    void fetchRealWorldWeather(const QString& missionId);

    // Little Navmap flight plan (.lnmpln) workflows
    std::optional<PlanDraft> buildDraftMissionFromLnmPlan(const QString& filePath, QString* errorOut = nullptr);
    // Fetches the pilot's latest SimBrief plan; emits simBriefReady or simBriefFailed.
    void fetchSimBriefPlan(const QString& pilot);
    PlanDraft buildDraftMissionFromSimBrief(const SimBriefPlan& plan);
    // The SimBrief ID of the default captain in the crew list, else of the first crew member who has one.
    QString defaultSimBriefPilot() const;
    // The saved littlenavmap.exe when it is still there, else the usual place; empty when not found.
    QString littleNavmapPath() const;
    // The pilot's latest SimBrief plan, to `done` (once), for a form that is not saved yet.
    void fetchLatestSimBriefPlan(const QString& pilot,
                                 std::function<void(const std::optional<SimBriefPlan>&, const QString& error)> done);
    std::optional<Mission> attachLnmPlanToMission(const QString& missionId, const QString& filePath, QString* errorOut = nullptr);
    // Directory record for an airport waypoint of a flight plan (not saved).
    static Airport airportFromLnmWaypoint(const RouteWaypoint& wp, const QString& importedFrom = "Little Navmap");

    // Routes from X-Plane's navigation data, which is read once. `mission` gives the airports, `metrics` the runways and
    // the level. Without a text the shortest one is looked for. An error says why there is none.
    std::optional<ProposedRoute> routeFor(const Mission& mission, const Airport& departure, const Airport& arrival,
                                          const MissionMetrics& metrics, const QString& typed, QString* errorOut) const;

    // Airport commands
    std::optional<Airport> saveAirport(Airport airport, QString* errorOut = nullptr);
    DeleteResult deleteAirport(const QString& airportId);
    AirportImportResult importAirportsFromApi(const QList<Airport>& incomingList);
    QList<ParkingSpot> loadXPlaneParkingSpotsForIcao(const QString& icao, QString* errorOut = nullptr) const;
    ParkingImportResult importXPlaneParkingSpots(const QString& singleAirportId = {});

    // Runway database (OurAirports runways.csv)
    QString runwayCachePath() const;
    bool hasRunwayCache() const;
    // The nearest airports of the world with a runway for this aircraft (null = any), with X-Plane's weather reports
    QList<NearbyAirport> airportsNear(NearbyRequest request, const Aircraft* aircraft) const;
    QList<NearbyAirport> airportsAroundAircraft() const; // in X-Plane, with time and fuel; empty while not connected
    void downloadRunwayDatabase();
    // onlyMissing: leaves airports that already have runways (possibly hand-edited) untouched.
    RunwayImportResult importRunwayDatabase(const QByteArray& csv, bool updateCache, bool onlyMissing = false);
    // Keeps runways filled in without user action: airports without runways are completed now (cached
    // list first, then a background download) and again whenever airports are added or restored.
    // Off until called, so tests and tools never touch the network. A source URL replaces OurAirports.
    void enableAutomaticRunways(const QUrl& source = {});
    // The same for parking stands, read from X-Plane's scenery in the background. Airports that have
    // stands (possibly hand-edited) stay as they are. Off until called, as the files are large.
    void enableAutomaticStands();

    // Fleet commands
    std::optional<Aircraft> saveAircraft(Aircraft aircraft, QString* errorOut = nullptr);
    DeleteResult deleteAircraft(const QString& aircraftId);
    QList<MaintenanceStatus> maintenanceFor(const QString& aircraftId) const;
    AirframeTotals airframeTotalsFor(const QString& aircraftId) const;
    std::optional<Aircraft> markMaintenanceDone(const QString& aircraftId, const QString& itemId,
                                                QString* errorOut = nullptr);

    // Aircraft files: performance tables by ICAO type, in the folder next to the data file and, once
    // watchAircraftFiles has named one, first of all in a folder that is easier to find.
    QString aircraftFilesFolder() const { return m_aircraftFolders.first(); }
    // Reads the files again whenever one is added, changed or removed. Off until called, so tests and tools
    // look at the folder of their own data file only. Creates documentsFolder; empty = only the one that is there.
    void watchAircraftFiles(const QString& documentsFolder = {});
    // Creates the folder if needed, for opening it. Returns its path.
    QString prepareAircraftFilesFolder();
    // Where importAircraftFile puts this file: over one of the same name, otherwise in aircraftFilesFolder.
    QString aircraftFileTarget(const QString& filePath) const;
    const AircraftTypes& aircraftFiles() const { return m_aircraftFiles; }
    // The aircraft file with the burn correction of this tail
    const PerformanceTables* performanceTablesFor(const Aircraft* aircraft) const;
    const PerformanceTables* performanceTablesFor(const Aircraft* aircraft, int burnCorrectionPct) const;
    // What the completed flights of the aircraft say about its fuel burn
    // All completed flights with a record, oldest first
    QList<FlownFlight> flownFlights() const;
    // The text of its checklists and, when it is not the aircraft's own, whose it is
    std::pair<QString, QString> checklistsFor(const Aircraft* aircraft) const;
    // The same for its emergency procedures. There are no standard ones, so both can be empty.
    std::pair<QString, QString> emergencyChecklistsFor(const Aircraft* aircraft) const;
    BurnHistory burnHistoryOf(const QString& aircraftId) const { return m_burn.value(aircraftId); }
    void reloadAircraftFiles();
    // Checks the file and copies it to aircraftFileTarget.
    std::optional<PerformanceTables> importAircraftFile(const QString& filePath, QString* errorOut = nullptr);
    // From the editor, also with a mistake: it is then not used, and aircraftFiles().problems says why.
    bool saveAircraftFile(const QString& path, const QByteArray& json, QString* errorOut = nullptr);

    // Post-flight records
    QList<LogbookEntry> logbook() const;

    // X-Plane Live Flight Tracking & Simulator Weather
    XPlaneClient* xplaneClient() const { return m_xplane; }
    std::optional<Aircraft> plannedAircraft(const Mission& mission) const; // with the figures of its aircraft file
    OsmTileProvider* osmTileProvider() const { return m_osmTiles; }
    void connectXPlane();
    void disconnectXPlane();
    void setTrackedMissionId(const QString& missionId);
    QString trackedMissionId() const { return m_trackedMissionId; }
    void setAutoTransitionFromSim(bool enabled) { m_autoTransitionFromSim = enabled; }
    bool autoTransitionFromSim() const { return m_autoTransitionFromSim; }
    const QList<TrackPoint>& flightTrack() const { return m_recorder.track(); }
    const LiveFlightMilestones& flightMilestones() const { return m_recorder.milestones(); }
    void clearFlightTrackAndMilestones();
    // The track of a finished flight; saved when its post-flight record is made.
    bool hasSavedTrack(const QString& missionId) const;
    QList<TrackPoint> savedTrack(const QString& missionId) const;
    Debrief debriefOf(const QString& missionId) const;
    RouteProgress currentRouteProgress() const;
    // The nav log of the mission that is followed, with what was flown of it. `flown` is empty before takeoff.
    struct LiveNavLog {
        QList<NavLogRow> plan;
        QList<FlownPoint> flown;
    };
    LiveNavLog liveNavLog(const Mission& mission) const;
    std::optional<double> hardLandingFpm(const QString& missionId) const; // of the flight being followed; none when it was softer
    MissionEndCheck currentMissionEndCheck() const;
    XPlaneRouteWeatherReport resolveXPlaneRouteWeather(const QString& missionId) const;
    bool isXPlaneConnected() const;
    QDateTime xplaneWeatherTimeUtc() const; // follows the simulator's clock if its weather does

    // Real-world rain and cloud forecast for the time of the simulator's weather. The note says why there
    // is none, or that the simulator is not using it.
    // Without a time: for now.
    WeatherForecastPtr xplaneForecast(QString* note = nullptr, const QDateTime& at = {}) const;
    QList<QDateTime> xplaneForecastTimes() const; // the files within a day of now
    // The time to look at for a mission: the middle of the flight if X-Plane has a forecast for then. While X-Plane is
    // connected its own time counts, since that is the weather the flight will be in.
    QDateTime forecastTimeFor(const Mission& mission) const;
    // The same for a flight being planned: the note also says when the forecast is for another time than the flight.
    WeatherForecastPtr xplaneForecastFor(const Mission& mission, int flightMinutes, QString* note) const;
    // One map layer of the same forecast, see XPlaneForecastReader::loadField.
    WeatherFieldPtr xplaneWeatherField(WeatherLayer layer, int level, const QDateTime& at = {}) const;
    // Forecast turbulence (EDR) at the aircraft; none below FL100, above FL450 or without real weather.
    std::optional<double> forecastTurbulenceAtAircraft() const;
    // The same forecast along the route of a mission, from the side.
    RouteCrossSection routeCrossSection(const Mission& mission) const;
    RouteProfileView routeProfileView(const Mission& mission, const MissionMetrics& metrics) const;
    // Plan-view weather charts (significant weather, and wind & temperature aloft) framed around the route.
    WeatherChartView weatherChartView(const Mission& mission, const MissionMetrics& metrics, double aspectRatio = 1.65) const;
    SignificantWeather significantWeather(const Mission& mission, const ChartArea& area, int cruiseFt) const;

    // Live in-flight Weather Watch & X-Plane cockpit plugin link
    PluginLinkServer* pluginLinkServer() const { return m_pluginLink; }
    bool startPluginLink(quint16 port = PluginLinkServer::kDefaultPort, QString* errorOut = nullptr);
    void startWeatherWatch();
    void stopWeatherWatch();
    void triggerWeatherWatchNow();
    const WeatherWatchState& weatherWatchState() const { return m_watchState; }
    const WeatherWatchSettings& weatherWatchSettings() const { return m_watchSettings; }
    void setWeatherWatchSettings(const WeatherWatchSettings& settings);
    bool acknowledgeWeatherWatchAlert(const QString& id, int revision);
    bool isTrackedMissionStartedFromPlugin() const {
        return !m_trackedMissionId.isEmpty() && m_startedMissionId == m_trackedMissionId;
    }

    // Settings & Backup
    bool saveSettings(const QString& defaultCaptain, const DispatchSettings& settings, QString* errorOut = nullptr);
    void setDefaultCaptain(const QString& captainPic);
    // Airline name, code and callsign (in the settings), default captain and crew.
    bool saveAirline(const QString& defaultCaptain, const DispatchSettings& settings, const QList<CrewMember>& crew,
                     QString* errorOut = nullptr);
    bool exportBackup(const QString& filePath, QString* errorOut = nullptr);
    // Takes back the last change to a mission, aircraft or airport, or makes it again. The texts name that change and
    // are empty when there is none.
    QString undoText() const { return m_history.undoText(); }
    QString redoText() const { return m_history.redoText(); }
    bool undo() { return reverse(true); }
    bool redo() { return reverse(false); }

    bool importBackup(const QString& filePath, QString* errorOut = nullptr);

    // Fills sign-off fields when a mission enters Briefed (or later) and clears them when it
    // leaves the signed states. Returns an error when no dispatcher or PIC is known.
    QString applySignOffRules(Mission& mission, MissionStatus from) const;

    static QDate today();

signals:
    void dataChanged();
    void missionSaved(const QString& missionId);
    void statusMessage(const QString& message);
    // Persisting failed: the change is visible in this session but not on disk.
    void storageError(const QString& message);
    void aircraftFilesChanged(); // found by watchAircraftFiles, after dataChanged
    void simBriefReady(const SimBriefPlan& plan);
    void simBriefFailed(const QString& error);
    void weatherUpdated(const QString& missionId, const QString& note);
    void weatherFailed(const QString& missionId, const QString& error);
    void runwayDownloadProgress(qint64 received, qint64 total);
    void runwayDownloadFinished(const RunwayImportResult& result);
    void xplaneTrackingUpdated();
    void missionAutoCompleted(const QString& missionId, const QString& summary);
    void weatherWatchUpdated();

private:
    bool reverse(bool undo);
    QString restore(const RecordChange<Mission>& change, bool undo);  // these return what is in the way
    QString restore(const RecordChange<Aircraft>& change, bool undo);
    QString restore(const RecordChange<Airport>& change, bool undo);
    QString trackFilePath(const QString& missionId) const; // empty for an id that is no file name
    void saveTrackOf(const QString& missionId);
    // The flight being followed is kept in a file, for when the program closes or crashes in the middle of it.
    QString liveRecordingPath() const;
    void saveLiveFlight();
    void restoreLiveFlight();
    PlanDraft draftFromPlan(const LnmPlanParseResult& plan, const QString& importedFrom);
    void syncModels();
    void watchAircraftFolders();
    void onAircraftFolderChanged();
    void rebuildMetricsCache();
    QList<MissionAlert> burnAlert(const Mission& mission) const;
    QList<MissionAlert> tankeringAlert(const Mission& mission, const MissionMetrics& metrics) const;
    bool checkStore(const StoreResult& res);
    void fillRunwaysFromCache(QList<Airport*> airports) const;
    void fillMissingRunways();
    void downloadMissingRunways();
    void fillMissingStands();
    void applyLoadedStands(const QString& folder, const QSet<QString>& icaos,
                           const QHash<QString, XPlaneAirport>& found, const QString& error);
    QString ensureAirportFromWaypoint(const std::optional<RouteWaypoint>& wp);
    // The mission as it would be saved, or why not. Its airports may be among the pending ones.
    const QList<Airfield>& airfields() const; // of the runway list, read again when it is a new one
    QHash<QString, StationWeather> xplaneReportsFor(const QSet<QString>& icaos) const; // empty when its weather is not the real one
    std::optional<Mission> checkedMission(Mission mission, const QList<Airport>& pendingAirports, QString* message,
                                          QString* errorOut) const;
    std::optional<Mission> persistMission(Mission mission, const QString& message);
    void onXPlaneStateUpdated(const XPlaneAircraftState& state);
    void saveLiveFlightWhenDue(bool trackGrew);
    void completeMissionAtTheStand(const XPlaneAircraftState& state, const QDateTime& nowUtc, bool askedFor = false);
    void connectPluginLink();
    QString chooseDefaultTrackedMissionId() const;
    WeatherWatchJob buildWeatherWatchJob() const;
    void onWeatherWatchFinished(const WeatherWatchJobResult& result);
    void syncPluginLinkState();
    void syncPluginMissionList();
    void clearWatchForMissionEnd();

    std::unique_ptr<IDataStore> m_store;
    AircraftTypes m_aircraftFiles;
    QStringList m_aircraftFolders;                   // the first one counts first
    QFileSystemWatcher* m_aircraftWatcher = nullptr; // null until watchAircraftFiles
    QTimer* m_aircraftReload = nullptr;              // waits until a copy into the folder is finished
    ChangeHistory m_history;
    mutable NavData m_navData;
    mutable QString m_navDataFrom; // the X-Plane folder it was read from
    QStringList m_deletedMissions; // their track files go when the program closes: until then the deletion can be undone
    MissionTableModel* m_missionModel = nullptr;
    mutable QHash<QString, FlightLog> m_flightLogs; // read from the track files, by mission id
    AirportTableModel* m_airportModel = nullptr;
    FleetTableModel* m_fleetModel = nullptr;
    WeatherApiClient* m_weather = nullptr;
    SimBriefClient* m_simBrief = nullptr;
    Schedule m_schedule;
    mutable RouteCrossSection m_section;
    mutable QList<Airfield> m_airfields; // from the runway list as of m_airfieldsFrom
    mutable QDateTime m_airfieldsFrom;
    mutable QList<NearbyAirport> m_around;
    mutable QString m_aroundKey;
    mutable QString m_arrivalWeatherKey;
    mutable std::optional<StationWeather> m_arrivalWeather;
    mutable QString m_sectionKey;
    RunwayDataClient* m_runwayClient = nullptr;
    bool m_autoRunways = false;
    bool m_runwayDownloadIsAutomatic = false;
    bool m_autoStands = false;
    QThread* m_standsThread = nullptr;     // reads X-Plane's scenery, one at a time
    QSet<QString> m_withoutStands;         // airports X-Plane has no stands for: not looked up again
    XPlaneClient* m_xplane = nullptr;
    OsmTileProvider* m_osmTiles = nullptr;
    PluginLinkServer* m_pluginLink = nullptr;
    WeatherWatchRunner* m_watchRunner = nullptr;
    quint64 m_watchGeneration = 0;
    WeatherWatchState m_watchState;
    WeatherWatchSettings m_watchSettings;
    QString m_startedMissionId;
    bool m_watchTriggeredForSession = false;
    mutable XPlaneWeatherReader m_xplaneWxReader;
    mutable XPlaneForecastReader m_xplaneForecastReader;
    // Fetching looks for X-Plane first: its clock and weather setting decide which weather is right.
    bool xplaneWeatherTimeKnown() const;
    void finishWeatherWait();
    void fetchWeatherNow(const QString& missionId);
    QStringList weatherIcaos(const Mission& mission) const; // departure, arrival, alternate
    QSet<QString> m_realWorldAsked; // missions whose real-world weather was asked for, not X-Plane's
    QStringList m_weatherWaiting; // missions to fetch for once X-Plane has answered, or has not in time
    QTimer* m_weatherWait = nullptr;
    bool m_weatherWaitOpenedLink = false;
    void fetchWeatherFromXPlane(const Mission& mission, const QStringList& icaos, const XPlaneRouteWeatherReport& report);
    void applyWeather(const QString& missionId, const WeatherBriefing& briefing, const QString& note);
    QString m_trackedMissionId;
    bool m_autoTransitionFromSim = true;
    FlightRecorder m_recorder;
    LiveFlightMilestones m_savedMilestones; // as last written by saveLiveFlight
    QDateTime m_liveSavedUtc;
    QDateTime m_flightLinesUtc; // when the cockpit window got its lines
    QHash<QString, MissionMetrics> m_metrics;
    QHash<QString, QList<MaintenanceStatus>> m_maintenance; // by aircraft id
    QHash<QString, BurnHistory> m_burn;                     // by aircraft id
    mutable std::map<std::pair<QString, int>, PerformanceTables> m_correctedTables; // by file and correction
};

} // namespace apron
