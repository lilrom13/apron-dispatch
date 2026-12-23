#pragma once

#include "domain/FlightTracking.h"
#include "domain/Models.h"
#include "services/XPlaneClient.h"
#include "services/XPlaneWeatherReader.h"

#include <QPair>
#include <QPointer>
#include <QWidget>
#include <optional>

class QAction;
class QComboBox;
class QFrame;
class QLabel;
class QMenu;
class QPushButton;
class QTableWidget;
class QTimer;

namespace apron {

struct Mission;

class DispatchController;
class FlightWeatherMapWidget;
class WeatherLayerPicker;
class RefreshWhenShown;
class NearbyAirportsDialog;

class FlightTrackerTab : public QWidget {
    Q_OBJECT
public:
    explicit FlightTrackerTab(DispatchController* controller, QWidget* parent = nullptr);

    QList<QAction*> menuActions() const; // for the Live Flight menu of the window
    void onToggleConnect();
    void setWebViewRunning(bool running);

signals:
    void postFlightWithActualsRequested(const QString& missionId, const apron::PostFlightRecord& prefilled);
    void debriefRequested(const QString& missionId);
    void openSettingsRequested();
    void webViewRequested();

private:
    QLayout* buildTopBar();
    QLayout* buildMapBar();
    QWidget* buildWeatherWatchBar(QWidget* parent);
    QWidget* buildTelemetryPanel(QWidget* parent);
    QWidget* buildAircraftWeatherPanel(QWidget* parent);
    QWidget* buildRouteWeatherPanel(QWidget* parent);

    void onDataChanged();
    void fillMissionPicker();
    void fillShowMenu(QMenu* menu);
    void showLinkState(XPlaneLinkState link);
    void showTracking();
    void refreshRouteWeather();
    void onStationTableSelectionChanged();
    void updateTelemetryPanels();
    void updateWeatherWatchBar();
    void populateWeatherTable();

    DispatchController* m_controller = nullptr;
    FlightWeatherMapWidget* m_map = nullptr;
    QTimer* m_wxRefreshTimer = nullptr;
    RefreshWhenShown* m_refresh = nullptr;
    bool m_missionsChanged = false;
    QPointer<NearbyAirportsDialog> m_nearest;
    std::optional<XPlaneLinkState> m_shownLink;
    XPlaneRouteWeatherReport m_lastWxReport;
    double m_lastWxRefreshLat = 999.0;
    double m_lastWxRefreshLon = 999.0;
    QList<QDateTime> m_shownForecastTimes;
    QPair<int, qint64> m_lastWxMode{-1, 0}; // weather source, quarter hour of the weather

    // Top bar
    QComboBox* m_missionPicker = nullptr;
    QLabel* m_linkBadge = nullptr;
    QPushButton* m_btnConnect = nullptr;
    QAction* m_actReloadWx = nullptr;
    QAction* m_actNearest = nullptr;
    QAction* m_actAutoStatus = nullptr;
    QAction* m_actPostFlight = nullptr;
    QAction* m_actSettings = nullptr;
    QAction* m_actWebView = nullptr;

    // Map toolbar
    QPushButton* m_btnFollow = nullptr;
    WeatherLayerPicker* m_layerPicker = nullptr;
    QTableWidget* m_navLog = nullptr;
    qint64 m_navLogAt = 0;
    QString m_navLogMission;
    QWidget* buildNavLogPanel(QWidget* parent);
    void showNavLog(const Mission* mission);
    QComboBox* m_forecastTime = nullptr; // "Now", then the times X-Plane has files for
    void fillForecastTimes();
    void showRadarOnMap();
    QAction* m_actRadar = nullptr;

    // Weather Watch banner
    QFrame* m_watchFrame = nullptr;
    QLabel* m_watchStatusBadge = nullptr;
    QLabel* m_watchPluginBadge = nullptr;
    QLabel* m_watchText = nullptr;
    QPushButton* m_btnWatchAck = nullptr;
    QString m_activeWatchAlertId;
    int m_activeWatchAlertRev = 0;

    // Telemetry & progress readouts
    QLabel* m_phaseBanner = nullptr;
    QLabel* m_valPos = nullptr;
    QLabel* m_valAlt = nullptr;
    QLabel* m_valSpeeds = nullptr;
    QLabel* m_valCourse = nullptr;
    QLabel* m_valFuel = nullptr;
    QLabel* m_valFuelPlan = nullptr;
    QLabel* m_valReady = nullptr;
    QLabel* m_valDescent = nullptr;
    QLabel* m_valLanding = nullptr;
    QLabel* m_valActiveLeg = nullptr;
    QLabel* m_valRemaining = nullptr;
    QLabel* m_valOnTime = nullptr;
    QLabel* m_valMilestones = nullptr;

    // X-Plane weather at aircraft readouts
    QLabel* m_valOat = nullptr;
    QLabel* m_valAloftWind = nullptr;
    QLabel* m_valQnhVis = nullptr;
    QLabel* m_valClouds = nullptr;
    QLabel* m_valTurbulence = nullptr;
    QLabel* m_valHazards = nullptr;

    // Route & vicinity weather table
    QLabel* m_wxSourceLabel = nullptr;
    QTableWidget* m_wxTable = nullptr;
    QLabel* m_selectedMetarLabel = nullptr;
};

} // namespace apron
