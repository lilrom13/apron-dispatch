#include "MainWindow.h"
#include "AirportsTab.h"
#include "BriefingTab.h"
#include "FleetTab.h"
#include "FlightTrackerTab.h"
#include "LogbookTab.h"
#include "MaintenanceTab.h"
#include "MissionActions.h"
#include "MissionsTab.h"
#include "OperationsTab.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "app/Theme.h"
#include "domain/AppInfo.h"
#include "printing/Colours.h"
#include "services/XPlaneClient.h"
#include "domain/Language.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColor>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

namespace apron {

MainWindow::MainWindow(DispatchController* controller, QWidget* parent)
    : QMainWindow(parent), m_controller(controller) {
    const QRect avail = QGuiApplication::primaryScreen()
        ? QGuiApplication::primaryScreen()->availableGeometry()
        : QRect(0, 0, 1600, 960);
    setAcceptDrops(true);
    resize(std::min(1380, static_cast<int>(avail.width() * 0.94)),
           std::min(860, static_cast<int>(avail.height() * 0.92)));
    setMinimumSize(1024, 640);

    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildBanner(central));
    root->addWidget(buildTabs(central), 1);
    setCentralWidget(central);

    m_webServer = new WeatherWebServer(m_controller, this);
    buildMenus();
    buildToolBar();
    buildStatusBar();
    connectController();
    connectTabs();

    m_clockTimer = new QTimer(this);
    connect(m_clockTimer, &QTimer::timeout, this, &MainWindow::updateClock);
    m_clockTimer->start(1000);
    updateClock();
    updateChromeCounts();

    const qreal savedPt = QSettings().value("ui/fontPointSize", 0.0).toReal();
    if (savedPt >= 7.0 && savedPt <= 16.0) applyUiFontSize(savedPt, false);

    const QString warning = m_controller->loadWarning();
    if (!warning.isEmpty()) {
        QTimer::singleShot(0, this, [this, warning]() {
            QMessageBox::warning(this, tl("Data File Warning"), warning);
        });
    } else if (!m_controller->aircraftFiles().problems.isEmpty()) {
        QTimer::singleShot(0, this, &MainWindow::showAircraftFileProblems);
    } else if (m_controller->data().settings.dispatcherName.isEmpty()) {
        setStatusMsg(tl("NO DISPATCHER SET - FILE > SETTINGS BEFORE BRIEFING MISSIONS."));
    }
}

// Classic navy ops header bar with a black and green LED clock
QWidget* MainWindow::buildBanner(QWidget* parent) {
    auto* banner = new QFrame(parent);
    m_banner = banner;
    auto* lay = new QHBoxLayout(banner);
    lay->setContentsMargins(8, 2, 8, 2);
    lay->setSpacing(8);

    auto* logo = new QLabel(banner);
    logo->setStyleSheet(themed("background:transparent; border:none;"));
    logo->setPixmap(QApplication::windowIcon().pixmap(QSize(64, 64)).scaled(
        QSize(30, 30) * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    logo->setScaledContents(true);
    logo->setFixedSize(30, 30);
    logo->setVisible(!logo->pixmap().isNull());

    m_badge = new QLabel(banner);
    m_badge->setStyleSheet(themed(
        "background:#ffffff; color:#0a246a; font-family:'Courier New',monospace; "
        "font-weight:bold; font-size:12px; padding:2px 6px; border:1px solid #000000;"));
    m_airline = new QLabel(banner);
    m_airline->setTextFormat(Qt::PlainText);
    auto* sub = new QLabel(tl("FLIGHT DISPATCH & MISSION BRIEFING"), banner);
    m_bannerText = sub;
    colourBanner({});

    m_clockBanner = new QLabel("0000-00-00  00:00:00Z", banner);
    m_clockBanner->setStyleSheet(themed(
        "background:#000000; color:#33ff66; font-family:'Courier New',monospace; "
        "font-weight:bold; font-size:14px; padding:3px 10px; border:1px inset #606060;"));

    lay->addWidget(logo);
    lay->addWidget(m_badge);
    lay->addWidget(m_airline);
    lay->addWidget(sub);
    lay->addStretch();
    lay->addWidget(m_clockBanner);
    return banner;
}

// Navy without a colour of the airline
void MainWindow::colourBanner(const QString& name) {
    const QColor colour(name);
    const QString text = colour.isValid() ? readableOn(colour).name() : "#ffffff";
    m_banner->setStyleSheet(themed(QString("QFrame { background: %1; border-bottom: 1px solid #404040; }")
                                .arg(colour.isValid() ? colour.name()
                                                      : "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0a246a, stop:0.65 #1c448e, stop:1 #3a6ea5)")));
    m_airline->setStyleSheet(themed(QString("color:%1; font-weight:bold; font-size:14px; background:transparent; border:none;").arg(text)));
    m_bannerText->setStyleSheet(themed(QString("color:%1; font-size:11px; background:transparent; border:none;").arg(colour.isValid() ? text : "#e0ecff")));
    m_bannerColour = name;
}

QWidget* MainWindow::buildTabs(QWidget* parent) {
    auto* wrap = new QWidget(parent);
    auto* lay = new QVBoxLayout(wrap);
    lay->setContentsMargins(6, 6, 6, 4);
    lay->setSpacing(0);

    m_tabs = new QTabWidget(wrap);
    m_opsTab = new OperationsTab(m_controller, m_tabs);
    m_missionsTab = new MissionsTab(m_controller, m_tabs);
    m_briefingTab = new BriefingTab(m_controller, m_tabs);
    m_trackerTab = new FlightTrackerTab(m_controller, m_tabs);
    m_airportsTab = new AirportsTab(m_controller, m_tabs);
    m_fleetTab = new FleetTab(m_controller, m_tabs);
    m_logbookTab = new LogbookTab(m_controller, m_tabs);
    m_maintenanceTab = new MaintenanceTab(m_controller, m_tabs);

    m_tabs->addTab(m_opsTab, tl("Operations Board"));
    m_tabs->addTab(m_missionsTab, "Missions");
    m_tabs->addTab(m_briefingTab, tl("Mission Briefing"));
    m_tabs->addTab(m_trackerTab, tl("Live Flight && WX Map")); // && shows one &
    m_tabs->addTab(m_airportsTab, tl("Airports Directory"));
    m_tabs->addTab(m_fleetTab, tl("Fleet Registry"));
    m_tabs->addTab(m_logbookTab, tl("Pilot Logbook"));
    m_tabs->addTab(m_maintenanceTab, tl("Maintenance"));
    lay->addWidget(m_tabs);
    return wrap;
}

void MainWindow::buildStatusBar() {
    const auto makePanel = [this](const QString& text, const char* colours = "color:#000000;") {
        auto* lbl = new QLabel(text, this);
        lbl->setFrameStyle(QFrame::Panel | QFrame::Sunken);
        lbl->setStyleSheet(themed(QString("font-family:'Courier New',monospace; font-size:11px; padding:2px 7px; %1").arg(colours)));
        return lbl;
    };
    const bool readOnly = m_controller->isReadOnly();
    m_statusMsg = makePanel(tl("READY"));
    m_statusStore = makePanel(tl("STORE: ") + m_controller->backendName() + (readOnly ? tl(" [READ-ONLY]") : ""),
                              readOnly ? "color:#ffffff; background:#a80000;" : "color:#000000;");
    m_statusStore->setToolTip(m_controller->storageLocation());
    m_statusCounts = makePanel("");
    m_statusUtc = makePanel("");

    statusBar()->setSizeGripEnabled(true);
    statusBar()->addWidget(m_statusMsg, 1);
    statusBar()->addPermanentWidget(m_statusStore);
    statusBar()->addPermanentWidget(m_statusCounts);
    statusBar()->addPermanentWidget(m_statusUtc);
}

void MainWindow::connectController() {
    connect(m_controller, &DispatchController::dataChanged, this, &MainWindow::updateChromeCounts);
    connect(m_controller, &DispatchController::statusMessage, this, &MainWindow::setStatusMsg);
    connect(m_controller, &DispatchController::aircraftFilesChanged, this, &MainWindow::showAircraftFileProblems);
    connect(m_controller, &DispatchController::storageError, this, [this](const QString& msg) {
        setStatusMsg(tl("STORAGE ERROR: ") + msg);
        QMessageBox::critical(this, tl("Data Not Saved"), msg);
    });
    // Queued: the mission dialog runs its own event loop.
    connect(m_controller, &DispatchController::simBriefReady, this, [this](const SimBriefPlan& plan) {
        const PlanDraft draft = m_controller->buildDraftMissionFromSimBrief(plan);
        runMissionDialog(draft.mission, draft.pendingAirports, true);
    }, Qt::QueuedConnection);
    connect(m_controller, &DispatchController::simBriefFailed, this, [this](const QString& error) {
        QMessageBox::warning(this, "SimBrief", error);
    }, Qt::QueuedConnection);
    connect(m_controller, &DispatchController::weatherFailed, this, [this](const QString&, const QString& err) {
        setStatusMsg(tl("WEATHER FETCH FAILED: ") + err);
        QMessageBox::warning(this, tl("Weather Fetch Failed"), err);
    });
    if (PluginLinkServer* link = m_controller->pluginLinkServer()) {
        connect(link, &PluginLinkServer::protocolMismatch, this, [this](int) {
            setStatusMsg(tl("X-PLANE PLUGIN OUT OF DATE: PLEASE UPDATE THE PLUGIN IN FILE > SETTINGS."));
            QMessageBox::warning(this, tl("Update X-Plane Plugin"),
                                 tl("The installed X-Plane cockpit plugin uses a different protocol version.\n\n"
                                 "Please update the X-Plane plugin from File > Settings."));
        });
    }
    connect(m_controller, &DispatchController::runwayDownloadProgress, this, [this](qint64 rec, qint64 total) {
        if (!m_runwayProgress) return;
        if (total > 0) {
            m_runwayProgress->setMaximum(static_cast<int>(total / 1024));
            m_runwayProgress->setValue(static_cast<int>(rec / 1024));
        }
        m_runwayProgress->setLabelText(tl("Downloading OurAirports runways.csv... %1 KB").arg(rec / 1024));
    });
    connect(m_controller, &DispatchController::runwayDownloadFinished, this, [this](const RunwayImportResult& res) {
        if (m_runwayProgress) {
            m_runwayProgress->close();
            m_runwayProgress->deleteLater();
            m_runwayProgress = nullptr;
        }
        showRunwayImportResult(res);
    });
}

void MainWindow::connectTabs() {
    connect(m_opsTab, &OperationsTab::missionRescheduled, this, &MainWindow::offerToMoveLaterLegs);
    connect(m_opsTab, &OperationsTab::statusChangeRequested, this, &MainWindow::onStatusChange);
    connect(m_opsTab, &OperationsTab::postFlightRequested, this, &MainWindow::onPostFlight);
    connect(m_opsTab, &OperationsTab::debriefRequested, this, &MainWindow::onOpenDebrief);
    for (const MissionActions* actions : {m_opsTab->actions(), m_missionsTab->actions()}) {
        connect(actions, &MissionActions::openBriefingRequested, this, &MainWindow::onOpenBriefing);
        connect(actions, &MissionActions::editMissionRequested, this, &MainWindow::onEditMission);
        connect(actions, &MissionActions::nextLegRequested, this, &MainWindow::onNextLeg);
        connect(actions, &MissionActions::duplicateMissionRequested, this, &MainWindow::onDuplicateMission);
        connect(actions, &MissionActions::repeatMissionRequested, this, &MainWindow::onRepeatMission);
        connect(actions, &MissionActions::departureTimesRequested, this, &MainWindow::onCompareDepartures);
        connect(actions, &MissionActions::fuelStopRequested, this, &MainWindow::onFuelStop);
        connect(actions, &MissionActions::atcPlanRequested, this, &MainWindow::onAtcPlan);
        connect(actions, &MissionActions::setUpInSimRequested, this, &MainWindow::onSetUpInSim);
        connect(actions, &MissionActions::openRouteWeatherRequested, this, &MainWindow::onOpenRouteWeather);
        connect(actions, &MissionActions::openPerformanceTablesRequested, this, &MainWindow::onOpenPerformanceTables);
        connect(actions, &MissionActions::deleteMissionRequested, this, &MainWindow::onDeleteMission);
    }

    connect(m_briefingTab, &BriefingTab::editMissionRequested, this, &MainWindow::onEditMission);
    connect(m_briefingTab, &BriefingTab::statusChangeRequested, this, &MainWindow::onStatusChange);
    connect(m_briefingTab, &BriefingTab::postFlightRequested, this, &MainWindow::onPostFlight);
    connect(m_briefingTab, &BriefingTab::debriefRequested, this, &MainWindow::onOpenDebrief);
    connect(m_briefingTab, &BriefingTab::atcPlanRequested, this, &MainWindow::onAtcPlan);
    connect(m_briefingTab, &BriefingTab::setUpInSimRequested, this, &MainWindow::onSetUpInSim);
    connect(m_briefingTab, &BriefingTab::noticesRequested, this, &MainWindow::onAirportNotices);
    connect(m_briefingTab, &BriefingTab::openRouteWeatherRequested, this, &MainWindow::onOpenRouteWeather);
    connect(m_briefingTab, &BriefingTab::openPerformanceTablesRequested, this, &MainWindow::onOpenPerformanceTables);
    connect(m_briefingTab, &BriefingTab::statusNotification, this, &MainWindow::setStatusMsg);

    connect(m_trackerTab, &FlightTrackerTab::postFlightWithActualsRequested, this, &MainWindow::onPostFlightWithActuals);
    connect(m_trackerTab, &FlightTrackerTab::debriefRequested, this, &MainWindow::onOpenDebrief);
    connect(m_trackerTab, &FlightTrackerTab::openSettingsRequested, this, &MainWindow::onSettings);
    connect(m_trackerTab, &FlightTrackerTab::webViewRequested, this, &MainWindow::onWebView);
    connect(m_webServer, &WeatherWebServer::runningChanged, m_trackerTab, &FlightTrackerTab::setWebViewRunning);

    connect(m_airportsTab, &AirportsTab::addAirportRequested, this, &MainWindow::onAddAirport);
    connect(m_airportsTab, &AirportsTab::lookupOnlineRequested, this, &MainWindow::onLookupOnlineAirports);
    connect(m_airportsTab, &AirportsTab::downloadRunwaysRequested, this, &MainWindow::onDownloadRunways);
    connect(m_airportsTab, &AirportsTab::importRunwaysFileRequested, this, &MainWindow::onImportRunwaysFile);
    connect(m_airportsTab, &AirportsTab::importXPlaneParkingRequested, this, &MainWindow::onImportXPlaneParking);
    connect(m_airportsTab, &AirportsTab::editAirportRequested, this, &MainWindow::onEditAirport);
    connect(m_airportsTab, &AirportsTab::noticesRequested, this, [this](const QString& id) { onAirportNotices({id}); });
    connect(m_airportsTab, &AirportsTab::deleteAirportRequested, this, &MainWindow::onDeleteAirport);

    connect(m_fleetTab, &FleetTab::addAircraftRequested, this, &MainWindow::onAddAircraft);
    connect(m_fleetTab, &FleetTab::editAircraftRequested, this, &MainWindow::onEditAircraft);
    connect(m_fleetTab, &FleetTab::deleteAircraftRequested, this, &MainWindow::onDeleteAircraft);
    connect(m_logbookTab, &LogbookTab::openBriefingRequested, this, &MainWindow::onOpenBriefing);
    connect(m_logbookTab, &LogbookTab::debriefRequested, this, &MainWindow::onOpenDebrief);
    connect(m_logbookTab, &LogbookTab::statusNotification, this, &MainWindow::setStatusMsg);
    connect(m_maintenanceTab, &MaintenanceTab::editAircraftRequested, this, &MainWindow::onEditAircraft);
}

void MainWindow::applyUiFontSize(qreal pt, bool persist) {
    QFont f("Tahoma");
    f.setPointSizeF(pt);
    f.setStyleStrategy(QFont::PreferAntialias);
    qApp->setFont(f);
    if (persist) {
        QSettings().setValue("ui/fontPointSize", pt);
        setStatusMsg(tl("UI TEXT SIZE SET TO %1 PT.").arg(pt, 0, 'f', 1));
    }
}

void MainWindow::openDataFolder() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_controller->storageLocation()).absolutePath()));
}

void MainWindow::buildMenus() {
    auto* file = menuBar()->addMenu(tl("&File"));
    file->addAction(tl("&Back Up Data..."), this, &MainWindow::onExportBackup);
    file->addAction(tl("&Restore Backup..."), this, &MainWindow::onImportBackup);
    file->addAction(tl("Export &Calendar..."), this, &MainWindow::onExportCalendar);
    file->addAction(tl("Open &Data Folder"), this, &MainWindow::openDataFolder);
    file->addSeparator();
    file->addAction(tl("&Settings..."), this, &MainWindow::onSettings);
    file->addSeparator();
    file->addAction(tl("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    auto* edit = menuBar()->addMenu(tl("&Edit"));
    auto* undo = edit->addAction(tl("&Undo"), QKeySequence::Undo, m_controller, &DispatchController::undo);
    auto* redo = edit->addAction(tl("&Redo"), QKeySequence("Ctrl+Y"), m_controller, &DispatchController::redo);
    const auto updateEdit = [this, undo, redo]() {
        const auto show = [](QAction* action, const QString& name, const QString& change) {
            action->setText(change.isEmpty() ? name : name + " \"" + QString(change).replace('&', "&&") + "\"");
            action->setEnabled(!change.isEmpty());
        };
        show(undo, tl("&Undo"), m_controller->undoText());
        show(redo, tl("&Redo"), m_controller->redoText());
    };
    connect(m_controller, &DispatchController::dataChanged, this, updateEdit);
    updateEdit();
    edit->addSeparator();
    edit->addAction(tl("&Go To..."), QKeySequence("Ctrl+K"), this, &MainWindow::onGoTo);

    auto* mission = menuBar()->addMenu(tl("&Mission"));
    m_newMission = mission->addAction(tl("&New Mission..."), QKeySequence("Ctrl+N"), this, &MainWindow::onNewMission);
    mission->addAction(tl("&Find a Flight..."), QKeySequence("Ctrl+F"), this, &MainWindow::onFindFlight);
    mission->addAction(tl("New &Trip..."), QKeySequence("Ctrl+T"), this, &MainWindow::onNewTrip);
    m_openPlan = mission->addAction(tl("Open Little Navmap &Flight Plan..."), QKeySequence("Ctrl+O"), this,
                                    &MainWindow::onNewMissionFromLnmPlan);
    m_openPlan->setToolTip(tl("Start a mission from a .lnmpln file"));
    mission->addAction(tl("Import from &SimBrief..."), this, &MainWindow::onNewMissionFromSimBrief);
    mission->addSeparator();
    mission->addAction(tl("&Print Briefing..."), QKeySequence::Print, this, [this]() {
        m_tabs->setCurrentWidget(m_briefingTab);
        m_briefingTab->triggerPrint();
    });
    mission->addAction(tl("&Export Briefing as PDF..."), this, [this]() {
        m_tabs->setCurrentWidget(m_briefingTab);
        m_briefingTab->triggerExportPdf();
    });

    auto* airports = menuBar()->addMenu(tl("&Airports"));
    airports->addAction(tl("&Look Up Online..."), QKeySequence("Ctrl+L"), this, &MainWindow::onLookupOnlineAirports);
    airports->addAction(tl("&Add by Hand..."), this, &MainWindow::onAddAirport);
    airports->addSeparator();
    airports->addAction(tl("Download &Runways for Every Airport..."), this, &MainWindow::onDownloadRunways);
    airports->addAction(tl("Load Runways from &File..."), this, &MainWindow::onImportRunwaysFile);

    auto* airline = menuBar()->addMenu(tl("Air&line"));
    airline->addAction(tl("Airline &Profile and Crew..."), this, &MainWindow::onAirlineProfile);
    airline->addAction(tl("Crew &Overview..."), this, &MainWindow::onCrewOverview);
    airline->addSeparator();
    airline->addAction(tl("&Add Aircraft..."), this, &MainWindow::onAddAircraft);
    airline->addSeparator();
    airline->addAction(tl("Add Aircraft &File (Performance Tables)..."), this, &MainWindow::onImportAircraftFile);
    airline->addAction(tl("&New Aircraft File..."), this, [this]() { editAircraftFile({}); });
    airline->addAction(tl("&Edit Aircraft File..."), this, &MainWindow::onEditAircraftFile);
    airline->addAction(tl("&Open Aircraft Files Folder"), this, &MainWindow::onOpenAircraftFilesFolder);

    auto* live = menuBar()->addMenu(tl("Li&ve Flight"));
    auto* connectSim = live->addAction(tl("&Connect X-Plane"), m_trackerTab, &FlightTrackerTab::onToggleConnect);
    connect(live, &QMenu::aboutToShow, this, [this, connectSim]() {
        connectSim->setText(m_controller->xplaneClient()->isActive() ? tl("Dis&connect X-Plane") : tl("&Connect X-Plane"));
    });
    live->addActions(m_trackerTab->menuActions());

    auto* view = menuBar()->addMenu(tl("Vie&w"));
    const std::pair<QString, QWidget*> tabs[] = {
        {tl("Operations Board"), m_opsTab}, {"Missions", m_missionsTab}, {tl("Mission Briefing"), m_briefingTab},
        {tl("Live Flight and Weather Map"), m_trackerTab}, {tl("Airports Directory"), m_airportsTab},
        {tl("Fleet Registry"), m_fleetTab}, {tl("Pilot Logbook"), m_logbookTab}, {tl("Maintenance"), m_maintenanceTab}};
    int number = 1;
    for (const auto& [name, tab] : tabs) {
        view->addAction(QString("&%1 %2").arg(number).arg(name), QKeySequence(QString("Ctrl+%1").arg(number)), this,
                        [this, tab = tab]() { m_tabs->setCurrentWidget(tab); });
        ++number;
    }
    view->addSeparator();
    auto* textSize = view->addMenu(tl("Text &Size"));
    auto* look = view->addMenu(tl("&Look"));
    auto* looks = new QActionGroup(look);
    for (const auto& [name, key] : {std::pair(tl("Classic"), "classic"), {tl("Dark"), "dark"}}) {
        auto* action = look->addAction(name, this, [this, key = QString(key)]() {
            QSettings().setValue("ui/theme", key);
            setStatusMsg(tl("THE NEW LOOK COMES WITH THE NEXT START OF THE PROGRAM."));
        });
        action->setCheckable(true);
        action->setChecked(QSettings().value("ui/theme", "classic").toString() == key);
        looks->addAction(action);
    }
    auto* languages = view->addMenu(tl("L&anguage") + (language() == Language::English ? "" : " / Language"));
    auto* languageGroup = new QActionGroup(languages);
    for (const Language l : {Language::English, Language::French}) {
        auto* action = languages->addAction(languageName(l), this, [this, l]() {
            QSettings().setValue("ui/language", languageCode(l));
            setStatusMsg(tl("THE NEW LANGUAGE COMES WITH THE NEXT START OF THE PROGRAM."));
        });
        action->setCheckable(true);
        action->setChecked(l == language());
        languageGroup->addAction(action);
    }
    for (const auto& [name, pt] : {std::pair(tl("Compact"), 8.5), {tl("Standard"), 9.5}, {tl("Large"), 10.5}, {tl("Extra Large"), 11.5}}) {
        textSize->addAction(QString("%1 (%2 pt)").arg(name).arg(pt), this, [this, pt = pt]() { applyUiFontSize(pt, true); });
    }

    auto* help = menuBar()->addMenu(tl("&Help"));
    help->addAction(tl("Open &Log Folder"), this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_controller->storageLocation()).absolutePath() + "/logs"));
    })->setToolTip(tl("The log of the program, for problem reports. It stays on this PC."));
    help->addAction(tl("&User Guide"), this, []() { QDesktopServices::openUrl(QUrl("https://github.com/lilrom13/apron-dispatch/blob/main/docs/wiki/Home.md")); });
    help->addAction(tl("Check for a New &Version..."), this, [this]() { onCheckForUpdates(false); });
    help->addSeparator();
    help->addAction(tl("&About %1...").arg(kAppName), this, &MainWindow::onAbout);
}

// Only what starts a flight. Everything else is in the menus or next to the list it works on.
void MainWindow::buildToolBar() {
    auto* tb = addToolBar(tl("Main Toolbar"));
    tb->setMovable(false);
    tb->setFloatable(false);

    auto* newMission = new QPushButton(tl("New Mission"), tb);
    newMission->setStyleSheet(themed("font-weight:bold;"));
    connect(newMission, &QPushButton::clicked, m_newMission, &QAction::trigger);
    auto* openPlan = new QPushButton(tl("Open Flight Plan"), tb);
    openPlan->setToolTip(m_openPlan->toolTip());
    connect(openPlan, &QPushButton::clicked, m_openPlan, &QAction::trigger);
    tb->addWidget(newMission);
    tb->addWidget(openPlan);

    auto* spacer = new QWidget(tb);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    m_stationLabel = new QLabel(tb);
    m_stationLabel->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; font-weight:bold; color:#222222;"));
    tb->addWidget(m_stationLabel);
}

void MainWindow::updateChromeCounts() {
    const AppData& data = m_controller->data();
    m_tabs->setTabText(m_tabs->indexOf(m_missionsTab), QString("Missions [%1]").arg(data.missions.size()));
    m_tabs->setTabText(m_tabs->indexOf(m_airportsTab), tl("Airports Directory [%1]").arg(data.airports.size()));
    m_tabs->setTabText(m_tabs->indexOf(m_fleetTab), tl("Fleet Registry [%1]").arg(data.aircraft.size()));
    const int mxDue = m_controller->computeOpsStats().maintenanceDue;
    m_tabs->setTabText(m_tabs->indexOf(m_maintenanceTab),
                       mxDue > 0 ? tl("Maintenance [%1 DUE]").arg(mxDue) : tl("Maintenance"));
    const DispatchSettings& st = data.settings;
    setWindowTitle(QString("%1 - %2").arg(st.airlineName, kAppName));
    m_badge->setText(st.airlineCode + "-OPS");
    m_airline->setText(st.airlineName.toUpper());
    if (st.airlineColour != m_bannerColour) colourBanner(st.airlineColour); // a style sheet is slow to set
    m_stationLabel->setText(tl("STATION: %1 | DISPATCHER: %2  ")
                                .arg(st.stationId.isEmpty() ? "----" : st.stationId,
                                     st.dispatcherName.isEmpty() ? tl("NOT SET") : st.dispatcherName.toUpper()));

    m_statusCounts->setText(
        tl("MSN: %1 | APT: %2 | FLT: %3")
            .arg(data.missions.size())
            .arg(data.airports.size())
            .arg(data.aircraft.size()));
}

void MainWindow::updateClock() {
    const QDateTime utc = QDateTime::currentDateTimeUtc();
    m_clockBanner->setText(utc.toString("yyyy-MM-dd  HH:mm:ss") + "Z");
    m_statusUtc->setText("UTC " + utc.toString("HH:mm:ss") + "Z");
}

void MainWindow::setStatusMsg(const QString& msg) {
    m_statusMsg->setText(msg);
}

} // namespace apron
