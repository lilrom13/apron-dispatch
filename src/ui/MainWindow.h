#pragma once

#include "domain/Models.h"
#include <QMainWindow>
#include <QPointer>
#include <optional>

class QAction;
class QFrame;
class QLabel;
class QMessageBox;
class QProgressDialog;
class QTabWidget;
class QTimer;

namespace apron {

class DispatchController;
struct RunwayImportResult;
class OperationsTab;
class MissionsTab;
class BriefingTab;
class FlightTrackerTab;
class AirportsTab;
class FleetTab;
class LogbookTab;
class MaintenanceTab;
class WeatherWebServer;
class UpdateChecker;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(DispatchController* controller, QWidget* parent = nullptr);

    // Starts the web view for a tablet when the user chose to have it on at every start.
    void startWebViewIfWanted();

    // When the user asked for it in Help > Check for a New Version.
    void checkForUpdatesIfWanted();

    // A Little Navmap flight plan starts a mission, an aircraft file is added. False for any other file.
    bool openFile(const QString& path);

    // After a crash: says that there is a report, and helps to pass it on.
    void showCrashReport(const QString& reportFile);

    // A second start of the program: comes to the front and opens its file, if there is one
    void openFromSecondStart(const QString& file);

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void showAircraftFileProblems(); // closes the message when there are none any more
    void updateChromeCounts();
    void updateClock();
    void onCheckForUpdates(bool atStartup);

    void onNewMission();
    void onNewMissionFromLnmPlan();
    void newMissionFromLnmPlan(const QString& path);
    void addAircraftFile(const QString& path);
    void editAircraftFile(const QString& path); // empty = a new one
    void onNewMissionFromSimBrief();
    void onNewTrip();
    void onFindFlight();
    void onGoTo();
    void onExportCalendar();
    void offerToMoveLaterLegs(const Mission& before, const Mission& after);
    void onEditMission(const QString& missionId);
    void onNextLeg(const QString& missionId);
    void onDuplicateMission(const QString& missionId);
    void onRepeatMission(const QString& missionId);
    void onCompareDepartures(const QString& missionId);
    void onFuelStop(const QString& missionId);
    void onAtcPlan(const QString& missionId);
    void onSetUpInSim(const QString& missionId);
    void onDeleteMission(const QString& missionId);
    bool confirmDespiteConcerns(const Mission& mission, MissionStatus to); // false: do not go on
    void onStatusChange(const QString& missionId, apron::MissionStatus to);
    void onPostFlight(const QString& missionId);
    void onPostFlightWithActuals(const QString& missionId, const apron::PostFlightRecord& prefilled);
    void onOpenBriefing(const QString& missionId);
    void onOpenDebrief(const QString& missionId);
    void onOpenRouteWeather(const QString& missionId);
    void onOpenPerformanceTables(const QString& missionId);

    void onAddAirport();
    void onLookupOnlineAirports();
    void onEditAirport(const QString& airportId);
    void onAirportNotices(const QStringList& airportIds);
    void onDeleteAirport(const QString& airportId);
    void onDownloadRunways();
    void onImportRunwaysFile();
    void onImportXPlaneParking();

    void onAddAircraft();
    void onImportAircraftFile();
    void onOpenAircraftFilesFolder();
    void onEditAircraftFile();
    void onEditAircraft(const QString& aircraftId);
    void onDeleteAircraft(const QString& aircraftId);

    void onExportBackup();
    void onImportBackup();
    void onSettings();
    void onWebView();
    void onAirlineProfile();
    void onCrewOverview();
    void onAbout();

    QWidget* buildBanner(QWidget* parent);
    QWidget* buildTabs(QWidget* parent);
    void buildStatusBar();
    void buildMenus();
    void buildToolBar();
    void connectController();
    void connectTabs();
    void openDataFolder();

    bool editAirport(const std::optional<Airport>& initial);    // true when saved
    bool editAircraft(const std::optional<Aircraft>& initial);  // true when saved
    bool confirm(const QString& title, const QString& question);
    void setStatusMsg(const QString& msg);
    void runMissionDialog(const std::optional<Mission>& initial, const QList<Airport>& pendingAirports,
                          bool showBriefing);
    void showRunwayImportResult(const RunwayImportResult& res);
    void applyUiFontSize(qreal pt, bool persist);

    DispatchController* m_controller = nullptr;

    QLabel* m_badge = nullptr;
    QLabel* m_airline = nullptr;
    QFrame* m_banner = nullptr;
    QLabel* m_bannerText = nullptr;
    QString m_bannerColour;
    void colourBanner(const QString& colour);
    QLabel* m_clockBanner = nullptr;
    QTabWidget* m_tabs = nullptr;
    QAction* m_newMission = nullptr;
    QAction* m_openPlan = nullptr;
    OperationsTab* m_opsTab = nullptr;
    MissionsTab* m_missionsTab = nullptr;
    BriefingTab* m_briefingTab = nullptr;
    FlightTrackerTab* m_trackerTab = nullptr;
    UpdateChecker* m_updates = nullptr;
    WeatherWebServer* m_webServer = nullptr;
    AirportsTab* m_airportsTab = nullptr;
    FleetTab* m_fleetTab = nullptr;
    LogbookTab* m_logbookTab = nullptr;
    MaintenanceTab* m_maintenanceTab = nullptr;
    QLabel* m_stationLabel = nullptr;
    QProgressDialog* m_runwayProgress = nullptr;

    QLabel* m_statusMsg = nullptr;
    QLabel* m_statusStore = nullptr;
    QLabel* m_statusCounts = nullptr;
    QLabel* m_statusUtc = nullptr;
    QTimer* m_clockTimer = nullptr;
    QPointer<QMessageBox> m_fileProblems;
};

} // namespace apron
