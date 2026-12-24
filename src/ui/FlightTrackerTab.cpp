#include "FlightTrackerTab.h"
#include "FlightWeatherMapWidget.h"
#include "NearbyAirportsDialog.h"
#include "UiHelpers.h"
#include "WeatherLayerPicker.h"
#include "app/DispatchController.h"
#include "domain/WeatherWords.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/Geo.h"
#include "domain/NavLog.h"
#include "domain/RouteWeather.h"
#include "services/XPlaneClient.h"
#include "domain/Language.h"

#include <QAction>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
// A line of a form whose value is filled in later.
QLabel* addReadout(QFormLayout* form, const QString& name) {
    auto* key = new QLabel(name);
    key->setStyleSheet(themed("font-weight:bold; color:#222222;"));
    auto* value = new QLabel("---");
    value->setFont(monoFont(9.0));
    value->setTextFormat(Qt::PlainText);
    value->setWordWrap(true);
    form->addRow(key, value);
    return value;
}

bool isDebriefed(const Mission& m) { return m.status == MissionStatus::Completed && m.postFlight.recorded; }
} // namespace

FlightTrackerTab::FlightTrackerTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    auto* mapFrame = new QFrame(splitter);
    mapFrame->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    auto* mapLay = new QVBoxLayout(mapFrame);
    mapLay->setContentsMargins(0, 0, 0, 0);
    m_map = new FlightWeatherMapWidget(m_controller->osmTileProvider(), mapFrame);
    mapLay->addWidget(m_map);

    auto* panels = new QWidget(splitter);
    auto* panelLay = new QVBoxLayout(panels);
    panelLay->setContentsMargins(2, 0, 0, 0);
    panelLay->setSpacing(6);
    panelLay->addWidget(buildTelemetryPanel(panels));
    panelLay->addWidget(buildAircraftWeatherPanel(panels));
    auto* pages = new QTabWidget(panels);
    pages->addTab(buildRouteWeatherPanel(pages), tl("3. Weather Along Route"));
    pages->addTab(buildNavLogPanel(pages), tl("4. Nav Log"));
    panelLay->addWidget(pages, 1);

    splitter->addWidget(mapFrame);
    splitter->addWidget(panels);
    splitter->setStretchFactor(0, 17);
    splitter->setStretchFactor(1, 10);
    splitter->setSizes({820, 480});

    root->addLayout(buildTopBar());
    root->addLayout(buildMapBar());
    root->addWidget(buildWeatherWatchBar(this));
    root->addWidget(splitter, 1);
    m_layerPicker->showOnMap();

    m_wxRefreshTimer = new QTimer(this);
    m_wxRefreshTimer->setInterval(60000);
    connect(m_wxRefreshTimer, &QTimer::timeout, this, [this]() {
        if (isVisible()) refreshRouteWeather();
        else onDataChanged(); // reads it when the tab is next shown
    });
    m_wxRefreshTimer->start();

    m_refresh = new RefreshWhenShown(this, [this]() {
        if (m_missionsChanged) {
            m_missionsChanged = false;
            fillMissionPicker();
            refreshRouteWeather();
        }
        showTracking();
    });
    connect(m_controller, &DispatchController::dataChanged, this, &FlightTrackerTab::onDataChanged);
    connect(m_controller, &DispatchController::xplaneTrackingUpdated, m_refresh, &RefreshWhenShown::request);
    connect(m_controller, &DispatchController::weatherWatchUpdated, this, &FlightTrackerTab::updateWeatherWatchBar);
    onDataChanged();
    updateWeatherWatchBar();
}

QLayout* FlightTrackerTab::buildTopBar() {
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);

    topBar->addWidget(new QLabel(tl("Tracked Mission:"), this));
    m_missionPicker = new QComboBox(this);
    m_missionPicker->setMinimumWidth(230);
    topBar->addWidget(m_missionPicker);

    m_linkBadge = new QLabel(tl("X-PLANE: DISCONNECTED"), this);
    m_linkBadge->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_linkBadge->setFont(monoFont(9.5, true));
    m_linkBadge->setStyleSheet(themed("background:#e4e4e4; color:#333333; padding:3px 8px;"));
    topBar->addWidget(m_linkBadge);

    m_btnConnect = new QPushButton(tl("Connect X-Plane"), this);
    m_btnConnect->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    topBar->addWidget(m_btnConnect);

    topBar->addStretch();

    m_actReloadWx = new QAction(tl("Reload X-Plane Weather"), this);
    m_actReloadWx->setToolTip(tl("Reload X-Plane real-weather METARs along the route and around the aircraft"));
    m_actNearest = new QAction(tl("Nearest Airports..."), this);
    m_actNearest->setToolTip(tl("Where the aircraft could land from here, with the time and the fuel that is left"));
    m_actAutoStatus = new QAction(tl("Set Released Missions In Flight at Takeoff"), this);
    m_actAutoStatus->setCheckable(true);
    m_actAutoStatus->setChecked(m_controller->autoTransitionFromSim());
    m_actPostFlight = new QAction(tl("Record Post-Flight..."), this);
    m_actWebView = new QAction(this);
    m_actWebView->setToolTip(tl("Open this map and its weather on an iPad, tablet or phone on the same network"));
    setWebViewRunning(false);
    m_actSettings = new QAction(tl("X-Plane Settings..."), this);
    topBar->addWidget(makeButton(m_actNearest, this));
    topBar->addWidget(makeButton(m_actPostFlight, this));
    topBar->addWidget(makeButton(m_actWebView, this));

    connect(m_missionPicker, &QComboBox::currentIndexChanged, this, [this]() {
        const QString id = m_missionPicker->currentData().toString();
        m_controller->setTrackedMissionId(id);
        refreshRouteWeather();
        m_map->fitToRoute();
    });
    connect(m_btnConnect, &QPushButton::clicked, this, &FlightTrackerTab::onToggleConnect);
    connect(m_actNearest, &QAction::triggered, this, [this]() {
        if (!m_nearest) {
            m_nearest = new NearbyAirportsDialog(m_controller, this);
            m_nearest->setAttribute(Qt::WA_DeleteOnClose);
        }
        m_nearest->show();
        m_nearest->raise();
    });
    connect(m_actReloadWx, &QAction::triggered, this, &FlightTrackerTab::refreshRouteWeather);
    connect(m_actAutoStatus, &QAction::toggled, m_controller, &DispatchController::setAutoTransitionFromSim);
    connect(m_actSettings, &QAction::triggered, this, &FlightTrackerTab::openSettingsRequested);
    connect(m_actWebView, &QAction::triggered, this, &FlightTrackerTab::webViewRequested);
    connect(m_actPostFlight, &QAction::triggered, this, [this]() {
        const QString id = m_controller->trackedMissionId();
        const auto m = m_controller->findMission(id);
        if (!m) return;
        if (isDebriefed(*m)) {
            emit debriefRequested(id);
            return;
        }
        PostFlightRecord rec = m_controller->flightMilestones().toPostFlightRecord(
            *m, m_controller->data().defaultCaptain);
        rec.landedAirportId = m_controller->currentMissionEndCheck().landedAirportId;
        emit postFlightWithActualsRequested(id, rec);
    });
    return topBar;
}

QLayout* FlightTrackerTab::buildMapBar() {
    auto* mapBar = new QHBoxLayout();
    mapBar->setSpacing(6);

    m_layerPicker = new WeatherLayerPicker(m_controller, m_map, this);

    m_btnFollow = new QPushButton(tl("Follow Aircraft"), this);
    m_btnFollow->setCheckable(true);
    m_btnFollow->setChecked(true);
    auto* btnFit = new QPushButton(tl("Fit Route"), this);
    auto* btnZoomIn = new QPushButton("+", this);
    btnZoomIn->setToolTip(tl("Zoom in"));
    auto* btnZoomOut = new QPushButton("-", this);
    btnZoomOut->setToolTip(tl("Zoom out"));
    for (auto* b : {btnZoomIn, btnZoomOut}) b->setFixedWidth(30);
    auto* showMenu = new QMenu(this);

    m_forecastTime = new QComboBox(this);
    m_forecastTime->setToolTip(tl("The forecast files X-Plane has downloaded. \"Now\" follows the time of its weather."));
    m_forecastTime->addItem(tl("Now"));

    mapBar->addWidget(m_layerPicker);
    mapBar->addWidget(m_forecastTime);
    mapBar->addStretch();
    mapBar->addWidget(m_btnFollow);
    mapBar->addWidget(btnFit);
    mapBar->addWidget(btnZoomIn);
    mapBar->addWidget(btnZoomOut);
    mapBar->addWidget(makeMenuButton(tl("Show on Map"), showMenu, this));

    connect(m_btnFollow, &QPushButton::toggled, m_map, &FlightWeatherMapWidget::setFollowAircraft);
    connect(m_map, &FlightWeatherMapWidget::followAircraftToggled, this, [this](bool following) {
        m_btnFollow->blockSignals(true);
        m_btnFollow->setChecked(following);
        m_btnFollow->blockSignals(false);
    });
    connect(btnFit, &QPushButton::clicked, this, [this]() {
        m_map->setFollowAircraft(false);
        m_map->fitToRoute();
    });
    connect(btnZoomIn, &QPushButton::clicked, m_map, &FlightWeatherMapWidget::zoomIn);
    connect(btnZoomOut, &QPushButton::clicked, m_map, &FlightWeatherMapWidget::zoomOut);
    fillShowMenu(showMenu);
    connect(m_forecastTime, &QComboBox::currentIndexChanged, this, &FlightTrackerTab::refreshRouteWeather);
    connect(m_layerPicker, &WeatherLayerPicker::layerChanged, this, [this]() {
        showRadarOnMap();
    });
    return mapBar;
}

QWidget* FlightTrackerTab::buildWeatherWatchBar(QWidget* parent) {
    m_watchFrame = new QFrame(parent);
    m_watchFrame->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    auto* lay = new QHBoxLayout(m_watchFrame);
    lay->setContentsMargins(6, 3, 6, 3);
    lay->setSpacing(8);

    m_watchStatusBadge = new QLabel(tl("WATCH: STANDBY"), m_watchFrame);
    m_watchStatusBadge->setFont(monoFont(8.5, true));
    m_watchStatusBadge->setTextFormat(Qt::PlainText);
    m_watchStatusBadge->setStyleSheet(themed("background:#e4e4e4; color:#222222; padding:2px 6px; border:1px solid #888888;"));
    lay->addWidget(m_watchStatusBadge);

    m_watchPluginBadge = new QLabel(tl("PLUGIN: NOT CONNECTED"), m_watchFrame);
    m_watchPluginBadge->setFont(monoFont(8.5, true));
    m_watchPluginBadge->setTextFormat(Qt::PlainText);
    m_watchPluginBadge->setStyleSheet(themed("background:#e4e4e4; color:#444444; padding:2px 6px; border:1px solid #888888;"));
    lay->addWidget(m_watchPluginBadge);

    m_watchText = new QLabel(tl("Weather watch starts automatically while flying with X-Plane real weather."), m_watchFrame);
    m_watchText->setFont(monoFont(9.0));
    m_watchText->setTextFormat(Qt::PlainText);
    m_watchText->setWordWrap(true);
    lay->addWidget(m_watchText, 1);

    m_btnWatchAck = new QPushButton(tl("Acknowledge"), m_watchFrame);
    m_btnWatchAck->setVisible(false);
    connect(m_btnWatchAck, &QPushButton::clicked, this, [this]() {
        if (!m_activeWatchAlertId.isEmpty()) {
            m_controller->acknowledgeWeatherWatchAlert(m_activeWatchAlertId, m_activeWatchAlertRev);
        }
    });
    lay->addWidget(m_btnWatchAck);
    return m_watchFrame;
}

void FlightTrackerTab::updateWeatherWatchBar() {
    if (!m_watchFrame) return;
    const WeatherWatchState& st = m_controller->weatherWatchState();
    const bool pluginLinked = m_controller->pluginLinkServer() && m_controller->pluginLinkServer()->isPluginConnected();

    m_watchPluginBadge->setText(pluginLinked ? tl("PLUGIN: LINKED") : tl("PLUGIN: NOT CONNECTED"));
    m_watchPluginBadge->setStyleSheet(themed(pluginLinked
                                          ? "background:#d6f5d6; color:#0b5d1e; padding:2px 6px; border:1px solid #0b5d1e;"
                                          : "background:#e4e4e4; color:#444444; padding:2px 6px; border:1px solid #888888;"));

    const bool xpConnected = m_controller->isXPlaneConnected();
    const bool watchOn = xpConnected && (st.status == WeatherWatchStatus::On);
    QString statusLabel = tl("WATCH: ON");
    QString offReason;
    if (!xpConnected) {
        statusLabel = tl("WATCH: OFF");
        offReason = tl("X-Plane not connected");
    } else {
        switch (st.status) {
            case WeatherWatchStatus::On:
                break;
            case WeatherWatchStatus::OffNoMission:
                statusLabel = tl("WATCH: OFF");
                offReason = tl("no active mission");
                break;
            case WeatherWatchStatus::OffNotRealWeather:
                statusLabel = tl("WATCH: OFF");
                offReason = tl("X-Plane real weather is off");
                break;
            case WeatherWatchStatus::OffNoForecast:
                statusLabel = tl("WATCH: OFF");
                offReason = tl("no X-Plane forecast files for this time");
                break;
            case WeatherWatchStatus::OffOnGround:
                statusLabel = tl("WATCH: STANDBY");
                offReason = tl("on ground (arms once airborne)");
                break;
            case WeatherWatchStatus::OffOffRoute:
                statusLabel = tl("WATCH: PAUSED");
                offReason = tl("more than 50 NM off route");
                break;
            case WeatherWatchStatus::OffPaused:
                statusLabel = tl("WATCH: PAUSED");
                offReason = tl("simulator is paused");
                break;
        }
    }
    m_watchStatusBadge->setText(statusLabel);
    m_watchStatusBadge->setStyleSheet(themed(watchOn
                                          ? "background:#0a246a; color:#ffffff; padding:2px 6px; border:1px solid #0a246a;"
                                          : "background:#e4e4e4; color:#333333; padding:2px 6px; border:1px solid #888888;"));

    // Pick highest-priority open alert (unacknowledged Warning > unacknowledged Caution > acknowledged)
    const WatchAlert* shown = nullptr;
    int openCount = 0;
    for (const WatchAlert& a : st.alerts) {
        if (!a.isOpen()) continue;
        ++openCount;
        if (!shown) {
            shown = &a;
            continue;
        }
        const int curScore = (a.acknowledged ? 0 : 10) + static_cast<int>(a.level);
        const int bestScore = (shown->acknowledged ? 0 : 10) + static_cast<int>(shown->level);
        if (curScore > bestScore) shown = &a;
    }

    m_activeWatchAlertId.clear();
    m_activeWatchAlertRev = 0;
    m_btnWatchAck->setVisible(false);

    if (shown) {
        const bool isWarn = (shown->level == WatchAlertLevel::Warning);
        QString detail = tl("%1: %2").arg(isWarn ? tl("WARNING") : tl("CAUTION"), shown->title);
        if (!shown->lines.isEmpty()) detail += "  |  " + shown->lines.join(" / ");
        if (!shown->note.isEmpty()) detail += "  (" + shown->note + ")";
        if (openCount > 1) detail += tl("  [%1 open]").arg(openCount);
        if (shown->acknowledged) detail += tl("  [ACK]");

        m_watchText->setText(detail);
        if (shown->acknowledged) {
            m_watchFrame->setStyleSheet(themed("QFrame { background:#ecebe6; }"));
        } else if (isWarn) {
            m_watchFrame->setStyleSheet(themed("QFrame { background:#f8d7da; }"));
        } else {
            m_watchFrame->setStyleSheet(themed("QFrame { background:#fff3cd; }"));
        }
        if (!shown->acknowledged) {
            m_activeWatchAlertId = shown->id;
            m_activeWatchAlertRev = shown->revision;
            m_btnWatchAck->setVisible(true);
        }
        return;
    }

    if (!st.nearbyHazards.isEmpty()) {
        const WatchHazard& hz = st.nearbyHazards.first();
        QString txt = tl("NEARBY (APP ONLY): %1").arg(hz.title);
        if (!hz.lines.isEmpty()) txt += "  |  " + hz.lines.first();
        if (st.nearbyHazards.size() > 1) txt += tl("  (+%1 more)").arg(st.nearbyHazards.size() - 1);
        m_watchText->setText(txt);
        m_watchFrame->setStyleSheet(themed("QFrame { background:#eef4fb; }"));
        return;
    }

    m_watchFrame->setStyleSheet("");
    const QString readyPrefix = m_controller->isTrackedMissionStartedFromPlugin()
        ? tl("[MISSION STARTED IN X-PLANE -- READY]  ")
        : QString();
    if (watchOn) {
        QString msg = readyPrefix + tl("No significant change on the route.");
        if (!st.clearedBriefedNotes.isEmpty()) msg += "  " + st.clearedBriefedNotes.first();
        m_watchText->setText(msg);
    } else {
        m_watchText->setText(readyPrefix + tl("Weather watch off: ") + offReason + ".");
    }
}

QWidget* FlightTrackerTab::buildTelemetryPanel(QWidget* parent) {
    auto* telemBox = new QGroupBox(tl("1. Live Flight Telemetry && Route Progress"), parent);
    auto* telemLay = new QVBoxLayout(telemBox);
    telemLay->setContentsMargins(8, 6, 8, 6);
    telemLay->setSpacing(4);

    m_phaseBanner = new QLabel(tl("WAITING FOR X-PLANE TELEMETRY"), telemBox);
    m_phaseBanner->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_phaseBanner->setFont(monoFont(9.5, true));
    m_phaseBanner->setStyleSheet(themed("background:#0a246a; color:#ffffff; padding:3px 6px;"));
    telemLay->addWidget(m_phaseBanner);

    auto* tf = new QFormLayout();
    tf->setVerticalSpacing(3);
    tf->setHorizontalSpacing(8);
    m_valPos = addReadout(tf, tl("Position:"));
    m_valAlt = addReadout(tf, tl("Altitude:"));
    m_valSpeeds = addReadout(tf, tl("Speeds:"));
    m_valCourse = addReadout(tf, tl("HDG / TRK / VS:"));
    m_valFuel = addReadout(tf, tl("Fuel / Gross:"));
    m_valFuelPlan = addReadout(tf, tl("Fuel to Plan:"));
    m_valFuelPlan->setToolTip(tl("The fuel on board against the plan at this point of the route, and what is left at the landing\n"
                              "when the rest of the flight burns what was planned for it. Needed: the alternate and the reserve."));
    m_valActiveLeg = addReadout(tf, tl("Active Leg:"));
    m_valRemaining = addReadout(tf, tl("Rem / ETA:"));
    m_valRemaining->setToolTip(tl("The ETA is on the clock of the cockpit"));
    m_valDescent = addReadout(tf, tl("Descent:"));
    m_valDescent->setToolTip(tl("The top of descent from the present height with the planned descent, and the rate at the present ground speed."));
    m_valLanding = addReadout(tf, tl("Landing:"));
    m_valLanding->setToolTip(tl("With the weight at the landing as it looks now and X-Plane's report of the arrival. The distance is the one to plan with."));
    m_valReady = addReadout(tf, tl("Before Takeoff:"));
    m_valReady->setToolTip(tl("The aircraft as it stands in X-Plane against the plan: place, fuel, weights and type.\n"
                           "Wrong weights in the plan are corrected in Fleet Registry > Edit > Weight & Balance; From X-Plane fills them in there."));
    m_valOnTime = addReadout(tf, tl("On Time:"));
    m_valOnTime->setToolTip(tl("The ETA against the plan, and the next flight of this aircraft.\nEmpty when you fly more than three hours away from the planned time."));
    m_valMilestones = addReadout(tf, tl("OOOI Actuals:"));
    telemLay->addLayout(tf);
    return telemBox;
}

QWidget* FlightTrackerTab::buildAircraftWeatherPanel(QWidget* parent) {
    auto* acWxBox = new QGroupBox(tl("2. X-Plane Weather Around Aircraft"), parent);
    auto* wf = new QFormLayout(acWxBox);
    wf->setContentsMargins(8, 6, 8, 6);
    wf->setVerticalSpacing(3);
    wf->setHorizontalSpacing(8);

    m_valOat = addReadout(wf, tl("OAT / ISA:"));
    m_valAloftWind = addReadout(wf, tl("Wind Aloft:"));
    m_valQnhVis = addReadout(wf, tl("QNH / Vis:"));
    m_valClouds = addReadout(wf, tl("XP Clouds:"));
    m_valTurbulence = addReadout(wf, tl("Turbulence:"));
    m_valHazards = addReadout(wf, tl("Radar / Ice:"));
    return acWxBox;
}

QWidget* FlightTrackerTab::buildRouteWeatherPanel(QWidget* parent) {
    auto* routeWxBox = new QWidget(parent);
    auto* rwLay = new QVBoxLayout(routeWxBox);
    rwLay->setContentsMargins(8, 6, 8, 6);
    rwLay->setSpacing(4);

    m_wxSourceLabel = new QLabel(tl("Source: ---"), routeWxBox);
    m_wxSourceLabel->setTextFormat(Qt::PlainText);
    m_wxSourceLabel->setStyleSheet(themed("color:#333333; font-size:10px;"));
    rwLay->addWidget(m_wxSourceLabel);

    m_wxTable = makeRecordTable(routeWxBox, {"ICAO", tl("ROLE"), tl("CAT"), tl("WIND"), tl("CEIL / VIS"), "TEMP / QNH"});
    m_wxTable->setObjectName("routeWeather");
    m_wxTable->verticalHeader()->setDefaultSectionSize(22);
    m_wxTable->horizontalHeader()->setHighlightSections(false);
    rwLay->addWidget(m_wxTable, 1);

    m_selectedMetarLabel = new QLabel(tl("Select a station above or on the map to view its raw X-Plane METAR."), routeWxBox);
    m_selectedMetarLabel->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_selectedMetarLabel->setFont(monoFont(8.5));
    m_selectedMetarLabel->setTextFormat(Qt::PlainText);
    m_selectedMetarLabel->setWordWrap(true);
    m_selectedMetarLabel->setStyleSheet(themed("background:#ffffff; color:#000000; padding:3px 5px;"));
    rwLay->addWidget(m_selectedMetarLabel);

    connect(m_wxTable, &QTableWidget::itemSelectionChanged, this, &FlightTrackerTab::onStationTableSelectionChanged);
    connect(m_wxTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_lastWxReport.stations.size()) {
            const auto& st = m_lastWxReport.stations[row];
            m_map->centerOnLatLon(st.latitude, st.longitude);
        }
    });
    connect(m_map, &FlightWeatherMapWidget::stationClicked, this, [this](const QString& icao) {
        for (int r = 0; r < m_lastWxReport.stations.size(); ++r) {
            if (m_lastWxReport.stations[r].icao == icao) {
                m_wxTable->selectRow(r);
                break;
            }
        }
    });
    return routeWxBox;
}

QWidget* FlightTrackerTab::buildNavLogPanel(QWidget* parent) {
    auto* page = new QWidget(parent);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(8, 6, 8, 6);
    m_navLog = makeRecordTable(page, {tl("POINT"), tl("LEVEL"), tl("PLAN"), tl("FLOWN"), tl("TIME +/-"), tl("FUEL PLAN"), tl("FUEL"), tl("FUEL +/-")});
    m_navLog->setObjectName("navLog");
    m_navLog->setToolTip(tl("Time since takeoff and fuel on board at each point of the route. Bold: as flown. The others: as expected\n"
                         "with the time and the fuel at the last point. Red: less than the trip, the alternate and the reserve need from there."));
    m_navLog->verticalHeader()->setDefaultSectionSize(22);
    lay->addWidget(m_navLog);
    return page;
}

void FlightTrackerTab::showNavLog(const Mission* mission) {
    // It goes through the whole flown track: a few times a minute is enough
    constexpr qint64 kEveryMs = 5000;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString id = mission ? mission->id : QString();
    if (id == m_navLogMission && now - m_navLogAt < kEveryMs) return;
    m_navLogMission = id;
    m_navLogAt = now;
    const auto log = mission ? m_controller->liveNavLog(*mission) : DispatchController::LiveNavLog{};
    const bool live = !log.flown.isEmpty();
    m_navLog->setRowCount(static_cast<int>(log.plan.size()));
    for (int row = 0; row < log.plan.size(); ++row) {
        const NavLogRow& r = log.plan[row];
        const FlownPoint f = live ? log.flown[row] : FlownPoint{};
        const bool shown = live && !f.skipped, fuel = shown && f.fuelLbs > 0 && r.fuelLbs > 0;
        const QStringList cells{r.ident, formatLevel(r.altitudeFt), minutesSinceTakeoff(r.minutes),
                                f.skipped ? tl("left out") : shown ? minutesSinceTakeoff(f.minutes) : QString(),
                                shown ? signedNumber(f.minutes - r.minutes) : QString(), r.fuelLbs > 0 ? QString::number(shownWeight(r.fuelLbs)) : QString(),
                                fuel ? QString::number(shownWeight(f.fuelLbs)) : QString(), fuel ? signedNumber(shownWeight(f.fuelLbs) - shownWeight(r.fuelLbs)) : QString()};
        for (int c = 0; c < cells.size(); ++c) {
            auto* cell = new QTableWidgetItem(cells[c]);
            QFont font = m_navLog->font();
            font.setBold(f.passed);
            cell->setFont(font);
            if (fuel && f.fuelLbs < r.minimumFuelLbs) cell->setBackground(paper(QColor("#ffd6d6")));
            if (c > 0) cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_navLog->setItem(row, c, cell);
        }
    }
    m_navLog->resizeColumnsToContents();
}

QList<QAction*> FlightTrackerTab::menuActions() const {
    return {m_actNearest, m_actReloadWx, m_actAutoStatus, m_actPostFlight, m_actWebView, m_actSettings};
}

void FlightTrackerTab::fillShowMenu(QMenu* menu) {
    menu->setToolTipsVisible(true);
    m_actRadar = addMapToggle(menu, m_map, tl("Live Radar"), &FlightWeatherMapWidget::setShowRadarLayer);
    m_actRadar->setToolTip(tl("X-Plane's weather radar, 120 NM around the aircraft. Shown with the rain layers."));
    addMapToggles(menu, m_map);
    addMapToggle(menu, m_map, tl("Parking Stands"), &FlightWeatherMapWidget::setShowParkingSpots);
    menu->addSeparator();
    addMapStyles(menu, m_map);
    menu->addSeparator();
    menu->addAction(tl("Clear Flown Track"), m_controller, &DispatchController::clearFlightTrackAndMilestones);
}

void FlightTrackerTab::setWebViewRunning(bool running) {
    m_actWebView->setText(running ? tl("iPad View: ON") : tl("iPad View..."));
}

void FlightTrackerTab::onToggleConnect() {
    if (m_controller->xplaneClient()->isActive()) {
        m_controller->disconnectXPlane();
    } else {
        m_controller->connectXPlane();
        refreshRouteWeather();
    }
}

void FlightTrackerTab::onDataChanged() {
    m_missionsChanged = true;
    m_navLogAt = 0;
    m_refresh->request();
}

void FlightTrackerTab::fillMissionPicker() {
    const auto& missions = m_controller->data().missions;
    const QString trackedId = m_controller->trackedMissionId();

    m_missionPicker->blockSignals(true);
    m_missionPicker->clear();
    int targetIdx = 0;
    for (int i = 0; i < missions.size(); ++i) {
        const auto& m = missions[i];
        const Airport* dep = m_controller->findAirport(m.departureAirportId);
        const Airport* arr = m_controller->findAirport(m.arrivalAirportId);
        const QString label = QString("%1 (%2 -> %3) [%4]")
                                  .arg(m.missionCode,
                                       dep ? dep->icao : "----",
                                       arr ? arr->icao : "----",
                                       statusText(m.status).toUpper());
        m_missionPicker->addItem(label, m.id);
        if (m.id == trackedId) targetIdx = i;
    }
    if (!missions.isEmpty()) {
        m_missionPicker->setCurrentIndex(targetIdx);
        m_controller->setTrackedMissionId(m_missionPicker->currentData().toString());
    }
    m_missionPicker->blockSignals(false);
}

void FlightTrackerTab::refreshRouteWeather() {
    m_lastWxReport = m_controller->resolveXPlaneRouteWeather(m_controller->trackedMissionId());
    const XPlaneAircraftState& acState = m_controller->xplaneClient()->aircraftState();
    if (acState.valid) {
        m_lastWxRefreshLat = acState.latitude;
        m_lastWxRefreshLon = acState.longitude;
    }
    m_wxSourceLabel->setText(tl("Source: ") + m_lastWxReport.sourceDescription);
    m_map->setWeatherStations(m_lastWxReport.stations);
    QString note;
    fillForecastTimes();
    const QDateTime at = m_forecastTime->currentData().toDateTime();
    const WeatherForecastPtr forecast = m_controller->xplaneForecast(&note, at);
    m_map->setForecast(forecast, note);
    m_layerPicker->setTime(at);
    m_layerPicker->showOnMap();
    showRadarOnMap();
    populateWeatherTable();
}

void FlightTrackerTab::fillForecastTimes() {
    const QList<QDateTime> times = m_controller->xplaneForecastTimes();
    if (times == m_shownForecastTimes) return;
    m_shownForecastTimes = times;
    const QDateTime chosen = m_forecastTime->currentData().toDateTime();
    const QSignalBlocker quiet(m_forecastTime);
    while (m_forecastTime->count() > 1) m_forecastTime->removeItem(1);
    for (const QDateTime& t : times) m_forecastTime->addItem(textLocale().toString(t, "dd MMM HH:mm") + "Z", t);
    m_forecastTime->setCurrentIndex(chosen.isValid() ? std::max(0, m_forecastTime->findData(chosen)) : 0);
}

// The live radar is for now: it does not go with a forecast for another time.
void FlightTrackerTab::showRadarOnMap() {
    const auto layer = m_layerPicker->layer(); // nor with layers other than rain
    const bool now = m_forecastTime->currentIndex() <= 0;
    m_actRadar->setEnabled(now && (!layer || weatherLayerInfo(*layer).continuesRadar()));
    m_map->setShowRadarLayer(now && m_actRadar->isChecked());
}

void FlightTrackerTab::showLinkState(XPlaneLinkState link) {
    const auto* xp = m_controller->xplaneClient();
    const QString target = QString(" (%1:%2)").arg(xp->targetHost()).arg(xp->targetPort());
    const bool live = link == XPlaneLinkState::Live;
    const bool waiting = link == XPlaneLinkState::WaitingForSim;
    m_linkBadge->setText(live ? tl("X-PLANE: LIVE") + target : waiting ? tl("X-PLANE: WAITING") + target : tl("X-PLANE: DISCONNECTED"));
    if (link == m_shownLink) return; // a style sheet is slow to set, and this runs at every update
    m_shownLink = link;
    m_linkBadge->setStyleSheet(themed(live      ? "background:#000000; color:#33ff66; padding:3px 8px;"
                               : waiting ? "background:#ffffcc; color:#663300; padding:3px 8px;"
                                         : "background:#e4e4e4; color:#333333; padding:3px 8px;"));
    m_btnConnect->setText(live || waiting ? tl("Disconnect") : tl("Connect X-Plane"));
    updateWeatherWatchBar();
}

void FlightTrackerTab::showTracking() {
    // Sync mission dropdown if the tracked mission was changed externally (e.g. from the X-Plane plugin).
    const QString trackedId = m_controller->trackedMissionId();
    if (m_missionPicker->currentData().toString() != trackedId) {
        const int idx = m_missionPicker->findData(trackedId);
        if (idx >= 0) {
            const QSignalBlocker blocker(m_missionPicker);
            m_missionPicker->setCurrentIndex(idx);
            refreshRouteWeather();
            m_map->fitToRoute();
        }
    }

    const auto* xp = m_controller->xplaneClient();
    const XPlaneLinkState link = xp->linkState();
    showLinkState(link);

    const XPlaneAircraftState& acState = xp->aircraftState();
    // Auto-refresh nearby aerodrome weather once aircraft moves > 25 NM from last check
    if (acState.valid) {
        // Real weather switched on or off, or the clock of the weather in another quarter hour: new reports
        const auto wxMode = qMakePair(acState.weatherSource, m_controller->xplaneWeatherTimeUtc().toSecsSinceEpoch() / 900);
        const bool wxModeChanged = wxMode != m_lastWxMode;
        m_lastWxMode = wxMode;
        if (wxModeChanged || m_lastWxRefreshLat > 90.0 ||
            geo::greatCircleNm(m_lastWxRefreshLat, m_lastWxRefreshLon, acState.latitude, acState.longitude) > 25.0) {
            refreshRouteWeather();
        }
    }

    const auto mission = m_controller->findMission(m_controller->trackedMissionId());
    const Airport* dep = mission ? m_controller->findAirport(mission->departureAirportId) : nullptr;
    const Airport* arr = mission ? m_controller->findAirport(mission->arrivalAirportId) : nullptr;
    const Airport* alt = mission ? m_controller->findAirport(mission->alternateAirportId) : nullptr;
    const Aircraft* ac = mission ? m_controller->findAircraft(mission->aircraftId) : nullptr;

    showNavLog(mission ? &*mission : nullptr);
    const QList<RouteNode> nodes = buildRouteNodes(mission ? &(*mission) : nullptr, dep, arr);
    const RouteProgress prog = m_controller->currentRouteProgress();

    const QString msnLabel = mission
        ? QString("%1  %2 -> %3%4")
              .arg(mission->missionCode,
                   dep ? dep->icao : "----",
                   arr ? arr->icao : "----",
                   alt ? tl(" (ALT %1)").arg(alt->icao) : "")
        : tl("NO ACTIVE MISSION");
    const QString acLabel = ac ? ac->tailNumber : QStringLiteral("SIM-ACFT");

    m_map->setLinkStatus(link, m_lastWxReport.sourceDescription);
    m_map->setMissionRoute(msnLabel, acLabel, nodes, alt, prog);
    QList<MapParkingMarker> parkingMarkers;
    auto addAirportParking = [&](const Airport* apt, const QString& selectedName, bool isDep) {
        if (!apt) return;
        for (const ParkingSpot& sp : apt->parkingSpots) {
            const bool sel = !selectedName.isEmpty() && sp.name.compare(selectedName, Qt::CaseInsensitive) == 0;
            parkingMarkers.append({apt->icao, sp, sel, isDep});
        }
    };
    if (mission) {
        addAirportParking(dep, mission->departureParking, true);
        if (arr && (!dep || arr->id != dep->id)) {
            addAirportParking(arr, mission->arrivalParking, false);
        }
    }
    m_map->setParkingSpots(parkingMarkers);
    m_map->setAircraftState(acState);
    m_map->setFlightTrack(m_controller->flightTrack());
    m_map->setRadarCells(xp->radarCells());

    updateTelemetryPanels();
}

void FlightTrackerTab::updateTelemetryPanels() {
    const auto* xp = m_controller->xplaneClient();
    const XPlaneAircraftState& st = xp->aircraftState();
    const RouteProgress prog = m_controller->currentRouteProgress();
    const LiveFlightMilestones& ms = m_controller->flightMilestones();
    const auto mission = m_controller->findMission(m_controller->trackedMissionId());
    const MissionMetrics* met = mission ? m_controller->metricsFor(mission->id) : nullptr;

    m_actPostFlight->setEnabled(mission.has_value() &&
                                (ms.hasAnyMilestone() || mission->status == MissionStatus::InFlight ||
                                 mission->status == MissionStatus::Released));
    // A flight that completed by itself has its record: the button shows it.
    const bool debriefed = mission && isDebriefed(*mission);
    if (debriefed) m_actPostFlight->setEnabled(true);
    m_actPostFlight->setText(debriefed ? tl("Flight Debrief...") : tl("Record Post-Flight..."));
    m_actPostFlight->setToolTip(debriefed ? tl("The flight against its plan: late or early, fuel, phases, takeoff and landing")
                                          : tl("Open Post-Flight pre-filled with X-Plane off-block, takeoff, landing, and fuel"));

    const auto fmtHhMm = [](const QString& iso) {
        if (iso.isEmpty()) return QStringLiteral("--:--");
        const QDateTime dt = parseUtcDateTime(iso);
        return dt.isValid() ? dt.toUTC().toString("HH:mm") + "Z" : iso.right(5);
    };
    m_valMilestones->setText(QString("OUT %1 | OFF %2 | ON %3 | IN %4")
                                 .arg(fmtHhMm(ms.offBlockUtc),
                                      fmtHhMm(ms.takeoffUtc),
                                      fmtHhMm(ms.landingUtc),
                                      fmtHhMm(ms.onBlockUtc)));

    if (!st.valid) {
        m_phaseBanner->setText(xp->isActive()
                                   ? tl("LISTENING ON UDP - START A FLIGHT IN X-PLANE")
                                   : tl("CLICK 'CONNECT X-PLANE' TO STREAM LIVE FLIGHT & WEATHER"));
        m_valPos->setText("---");
        m_valAlt->setText("---");
        m_valSpeeds->setText("---");
        m_valCourse->setText("---");
        m_valFuel->setText("---");
        m_valFuelPlan->setText("---");
        m_valFuelPlan->setStyleSheet({});
        m_valActiveLeg->setText(prog.hasRoute
                                    ? tl("%1 -> %2 (Planned %3 NM)")
                                          .arg(prog.fromIdent, prog.toIdent)
                                          .arg(static_cast<int>(std::lround(prog.totalRouteNm)))
                                    : "---");
        m_valRemaining->setText("---");
        m_valDescent->setText("---");
        m_valLanding->setText("---");
        m_valLanding->setStyleSheet({});
        m_valReady->setText("---");
        m_valReady->setStyleSheet({});
        m_valOnTime->setText("---");
        m_valOnTime->setStyleSheet({});
        m_valOat->setText("---");
        m_valAloftWind->setText("---");
        m_valQnhVis->setText("---");
        m_valClouds->setText("---");
        m_valTurbulence->setText("---");
        m_valHazards->setText(tl("Radar cells: %1").arg(xp->radarCells().size()));
        return;
    }

    const MissionEndCheck endChk = m_controller->currentMissionEndCheck();
    const QString endHint = endChk.statusSummary();
    if (mission && isDebriefed(*mission)) {
        m_phaseBanner->setText(tl("MISSION %1 COMPLETED  |  BLOCK %2  |  FUEL USED %3").arg(mission->missionCode, blockMinutes(mission->postFlight)
                                            ? formatDuration(*blockMinutes(mission->postFlight))
                                            : QString("--")).arg(weightText(fuelUsedLbs(mission->postFlight)).toUpper()));
    } else if (!endHint.isEmpty()) {
        m_phaseBanner->setText(endHint.toUpper());
    } else {
        m_phaseBanner->setText(tl("%1PHASE: %2%3  |  %4")
                                   .arg(xp->linkState() == XPlaneLinkState::Live ? "" : tl("LAST KNOWN - "),
                                        toString(prog.phase),
                                        st.simReplay ? tl(" [REPLAY]") : st.simPaused ? tl(" [PAUSED]") : "",
                                        st.onGround ? tl("ON GROUND") : tl("AIRBORNE", "state")));
    }

    m_valPos->setText(QString("%1  %2").arg(formatCoordinate(st.latitude, true),
                                            formatCoordinate(st.longitude, false)));
    m_valAlt->setText(QString("%1 ft MSL  (%2 ft AGL)")
                          .arg(static_cast<int>(std::lround(st.altitudeMslFt)))
                          .arg(static_cast<int>(std::lround(st.altitudeAglFt))));
    m_valSpeeds->setText(QString("GS %1 kt | IAS %2 kt | TAS %3 kt")
                             .arg(static_cast<int>(std::lround(st.groundSpeedKts)))
                             .arg(static_cast<int>(std::lround(st.iasKts)))
                             .arg(static_cast<int>(std::lround(st.tasKts))));
    m_valCourse->setText(tl("HDG %1 deg | TRK %2 deg | VS %3%4 fpm")
                             .arg(static_cast<int>(std::lround(st.headingTrueDeg)), 3, 10, QChar('0'))
                             .arg(static_cast<int>(std::lround(st.trackTrueDeg)), 3, 10, QChar('0'))
                             .arg(st.verticalSpeedFpm >= 0 ? "+" : "")
                             .arg(static_cast<int>(std::lround(st.verticalSpeedFpm))));

    const int fuelLb = static_cast<int>(std::lround(st.fuelTotalLbs));
    const int grossLb = static_cast<int>(std::lround(st.grossWeightLbs));
    QString fuelLine = tl("%1 | GW %2").arg(weightInBothUnits(fuelLb)).arg(weightText(grossLb));
    if (met && met->fuel.available && met->fuel.reserveFuelLbs > 0) {
        const int aboveRes = fuelLb - met->fuel.reserveFuelLbs;
        fuelLine += QString(" [RES %1]").arg(signedWeight(aboveRes));
    }
    m_valFuel->setText(fuelLine);
    const auto outlook = met ? fuelOutlook(*met, prog, st) : std::nullopt;
    m_valFuelPlan->setText(outlook ? describeFuelOutlook(*outlook) : QString("---"));
    m_valFuelPlan->setStyleSheet(themed(!outlook || outlook->atLandingLbs >= outlook->minimumLbs ? QString()
                                 : outlook->atLandingLbs < outlook->reserveLbs ? "color:#900000; font-weight:bold;" : "color:#8a4b00;"));

    if (prog.hasRoute) {
        const QString xtkDir = std::abs(prog.crossTrackErrorNm) < 0.05
            ? tl("ON CRS")
            : QString("XTK %1 NM %2")
                  .arg(std::abs(prog.crossTrackErrorNm), 0, 'f', 1)
                  .arg(prog.crossTrackErrorNm > 0 ? tl("R", "side") : tl("L", "side"));
        m_valActiveLeg->setText(tl("%1 -> %2  (%3 NM, BRG %4 deg, %5)")
                                    .arg(prog.fromIdent, prog.toIdent)
                                    .arg(prog.distToNextNm, 0, 'f', 1)
                                    .arg(static_cast<int>(std::lround(prog.bearingToNextDeg)), 3, 10, QChar('0'))
                                    .arg(xtkDir));
        m_valRemaining->setText(QString("%1 / %2 NM (%3%) | ETE %4 | ETA %5")
                                    .arg(static_cast<int>(std::lround(prog.distanceRemainingNm)))
                                    .arg(static_cast<int>(std::lround(prog.totalRouteNm)))
                                    .arg(static_cast<int>(std::lround(prog.progressFraction * 100.0)))
                                    .arg(formatDuration(prog.eteRemainingMin))
                                    .arg(formatUtcTimeOnly(prog.etaUtc)));
    } else {
        m_valActiveLeg->setText(tl("No route selected"));
        m_valRemaining->setText("---");
    }

    const auto arrival = m_controller->arrivalBrief(prog);
    const QString descent = arrival ? describeDescent(*arrival) : QString(), landing = arrival ? describeLanding(*arrival) : QString();
    m_valDescent->setText(descent.isEmpty() ? QString("---") : descent);
    m_valLanding->setText(landing.isEmpty() ? QString("---") : landing);
    const bool tooShort = arrival && arrival->landing && (arrival->landing->tooLong() || arrival->landing->overPlanning());
    m_valLanding->setStyleSheet(themed(tooShort ? "color:#a80000; font-weight:bold;" : arrival && !arrival->betterRunway.isEmpty() ? "color:#8a4b00;" : ""));

    const auto problems = m_controller->departureProblems();
    m_valReady->setText(!problems ? QString("---") : problems->isEmpty() ? tl("All as planned") : problems->join("\n"));
    m_valReady->setStyleSheet(themed(!problems ? QString() : problems->isEmpty() ? QString("color:#006400;") : QString("color:#a80000; font-weight:bold;")));

    const auto onTime = m_controller->arrivalOutlook(prog);
    m_valOnTime->setText(!onTime ? QString("---") : lateOrEarly(onTime->delayMin) + (onTime->next.isEmpty() ? QString() : " | " + onTime->next));
    m_valOnTime->setStyleSheet(themed(onTime && onTime->nextIsLate ? "color:#8a4b00;" : QString()));

    // X-Plane Weather at Aircraft
    const double isaAtAlt = geo::isaTempC(st.altitudeMslFt);
    const double isaDev = st.ambientTempC - isaAtAlt;
    m_valOat->setText(QString("%1 C  (ISA %2%3 C)")
                          .arg(st.ambientTempC, 0, 'f', 1)
                          .arg(isaDev >= 0 ? "+" : "")
                          .arg(isaDev, 0, 'f', 1));

    const QString hwPart = prog.aloftWind.isTailwind()
        ? tl("TW %1 kt").arg(prog.aloftWind.tailwindKts())
        : tl("HW %1 kt").arg(prog.aloftWind.headwindKts);
    const QString xwPart = tl("XW %1%2 kt")
                               .arg(prog.aloftWind.crosswindKts)
                               .arg(prog.aloftWind.crosswindKts > 0 ? (prog.aloftWind.fromRight ? tl("R", "side") : tl("L", "side")) : QString());
    m_valAloftWind->setText(QString("%1 deg / %2 kt  (%3, %4)")
                                .arg(static_cast<int>(std::lround(st.windDirTrueDeg)), 3, 10, QChar('0'))
                                .arg(static_cast<int>(std::lround(st.windSpeedKts)))
                                .arg(hwPart, xwPart));

    m_valQnhVis->setText(QString("%1 hPa (%2 inHg)  |  Vis %3 SM")
                             .arg(static_cast<int>(std::lround(st.qnhHpa)))
                             .arg(st.qnhHpa / 33.8638866667, 0, 'f', 2)
                             .arg(st.visibilitySm, 0, 'f', 1));
    m_valClouds->setText(formatAircraftCloudSummary(st));
    QString turbulence = tl("Felt ") + (st.bumpG ? describeBumps(*st.bumpG) : QString("---"));
    if (const auto edr = m_controller->forecastTurbulenceAtAircraft()) turbulence += tl(" | Forecast ") + describeTurbulence(*edr);
    m_valTurbulence->setText(turbulence);
    m_valTurbulence->setToolTip(tl("Felt: the largest bump of the last 15 seconds, measured from the load factor of your aircraft in X-Plane.\n"
                                "Forecast: the real-world forecast file X-Plane downloaded, FL100 to FL450. The turbulence on the map is this one."));
    m_valHazards->setText(tl("Precip %1% | Ice %2% | Cells %3")
                              .arg(static_cast<int>(std::lround(std::max(st.precipOnAircraftRatio, st.regionRainRatio) * 100.0)))
                              .arg(static_cast<int>(std::lround(st.icingRatio * 100.0)))
                              .arg(xp->radarCells().size()));
}

void FlightTrackerTab::populateWeatherTable() {
    // The report has already changed: the selected airport is what the table still shows.
    const QTableWidgetItem* prevItem = m_wxTable->item(m_wxTable->currentRow(), 0);
    const QString prevIcao = prevItem ? prevItem->text() : QString{};

    const QSignalBlocker blocker(m_wxTable);
    m_wxTable->setRowCount(m_lastWxReport.stations.size());
    const QFont fMono = monoFont(8.8, false);
    const QFont fBold = monoFont(8.8, true);

    int selectRow = -1;
    for (int r = 0; r < m_lastWxReport.stations.size(); ++r) {
        const auto& st = m_lastWxReport.stations[r];
        if (!prevIcao.isEmpty() && st.icao == prevIcao) selectRow = r;

        auto makeItem = [&](const QString& txt, bool bold = false) {
            auto* it = new QTableWidgetItem(txt);
            it->setFont(bold ? fBold : fMono);
            if (!st.weather.metarRaw.isEmpty()) it->setToolTip(reportToolTip(st.weather));
            return it;
        };

        m_wxTable->setItem(r, 0, makeItem(st.icao, true));
        m_wxTable->setItem(r, 1, makeItem(st.role));

        auto* catItem = makeItem(st.weather.flightCategory.isEmpty() ? "---" : st.weather.flightCategory, true);
        const QString cat = st.weather.flightCategory;
        if (cat == "VFR") catItem->setForeground(ink(QColor("#005c1c")));
        else if (cat == "MVFR") catItem->setForeground(ink(QColor("#0a246a")));
        else if (cat == "IFR") catItem->setForeground(ink(QColor("#900000")));
        else if (cat == "LIFR") catItem->setForeground(ink(QColor("#800080")));
        m_wxTable->setItem(r, 2, catItem);

        m_wxTable->setItem(r, 3, makeItem(st.weather.metarRaw.isEmpty() ? "---" : formatWind(st.weather)));

        const QString ceilStr = st.weather.ceilingFt.has_value()
            ? QString("%1ft").arg(*st.weather.ceilingFt)
            : QStringLiteral("UNL");
        const QString visStr = st.weather.visibility.isEmpty() ? "---" : (st.weather.visibility + "SM");
        m_wxTable->setItem(r, 4, makeItem(st.weather.metarRaw.isEmpty() ? "---" : (ceilStr + " / " + visStr)));

        QString tq = "---";
        if (st.weather.tempC.has_value() || st.weather.qnhHpa.has_value()) {
            tq = QString("%1 / %2")
                     .arg(st.weather.tempC.has_value() ? QString("%1C").arg(static_cast<int>(std::lround(*st.weather.tempC))) : "--",
                          st.weather.qnhHpa.has_value() ? QString("Q%1").arg(static_cast<int>(std::lround(*st.weather.qnhHpa))) : "--");
        }
        m_wxTable->setItem(r, 5, makeItem(tq));
    }

    m_wxTable->resizeColumnsToContents();
    m_wxTable->horizontalHeader()->setStretchLastSection(true);
    if (selectRow >= 0) {
        m_wxTable->selectRow(selectRow);
    } else if (!m_lastWxReport.stations.isEmpty()) {
        m_wxTable->selectRow(0);
    }
    onStationTableSelectionChanged();
}

void FlightTrackerTab::onStationTableSelectionChanged() {
    const int row = m_wxTable->currentRow();
    if (row < 0 || row >= m_lastWxReport.stations.size()) {
        m_map->setHighlightedStation({});
        m_selectedMetarLabel->setText(tl("Select a station above or on the map to view its raw X-Plane METAR."));
        return;
    }
    const auto& st = m_lastWxReport.stations[row];
    m_map->setHighlightedStation(st.icao);
    m_selectedMetarLabel->setText(
        st.weather.metarRaw.isEmpty()
            ? tl("%1 (%2): No METAR found in X-Plane real-weather cache.").arg(st.icao, st.role)
            : st.weather.metarRaw + "\n" + weatherInWords(st.weather.metarRaw).join('\n'));
}

} // namespace apron
