#pragma once

#include "domain/MissionStatus.h"
#include "domain/Models.h"
#include <QWidget>
#include <memory>
#include <optional>

class QAction;
class QComboBox;
class QLabel;
class QMenu;
class QTextDocument;
class QTextEdit;
class QTimer;
class QToolButton;

namespace apron {

class DispatchController;
class RefreshWhenShown;
struct Mission;

class BriefingTab : public QWidget {
    Q_OBJECT
public:
    explicit BriefingTab(DispatchController* controller, QWidget* parent = nullptr);
    ~BriefingTab() override;

    void selectMission(const QString& missionId);
    void triggerPrint();
    void triggerExportPdf();
    void exportTripSheet();
    std::unique_ptr<QTextDocument> tripSheet() const; // of all flights of the trip; null without a mission

signals:
    void editMissionRequested(const QString& missionId);
    void statusChangeRequested(const QString& missionId, apron::MissionStatus to);
    void postFlightRequested(const QString& missionId);
    void debriefRequested(const QString& missionId);
    void openRouteWeatherRequested(const QString& missionId);
    void atcPlanRequested(const QString& missionId);
    void setUpInSimRequested(const QString& missionId);
    void noticesRequested(const QStringList& airportIds);
    void openPerformanceTablesRequested(const QString& missionId);
    void statusNotification(const QString& message);

private:
    void onDataChanged();
    void renderBriefing();
    void copyPlainText();
    void sendRouteToXPlane();
    void fillAirportCharts();
    void showHistory();
    std::optional<Mission> currentMission() const;
    bool writePdf(const QTextDocument& doc, const QString& title, const QString& footer, const QString& path);
    void rebuildStatusMenu(const std::optional<Mission>& m);
    // Repaints the state line; called on render and every minute so the weather age stays current.
    void updateStateLine();

    DispatchController* m_controller = nullptr;
    RefreshWhenShown* m_refresh = nullptr;
    QString m_selectedMissionId;
    bool m_rawTextMode = false;

    QComboBox* m_missionPicker = nullptr;
    QAction* m_actEdit = nullptr;
    QAction* m_actTables = nullptr;
    QAction* m_actCharts = nullptr;
    QToolButton* m_btnStatus = nullptr;
    QMenu* m_statusMenu = nullptr;
    QAction* m_actPostFlight = nullptr;
    QAction* m_actDebrief = nullptr;
    QAction* m_actCopy = nullptr;
    QAction* m_actToXPlane = nullptr;
    QMenu* m_airportCharts = nullptr;
    QAction* m_actPrint = nullptr;
    QAction* m_actPdf = nullptr;
    QLabel* m_stateLine = nullptr;
    QTimer* m_wxAgeTimer = nullptr;
    QString m_stateLineBase;        // state line without the weather part
    int m_stateDangers = 0;
    int m_stateWarnings = 0;
    WeatherBriefing m_shownWeather; // weather of the mission on screen
    QTextEdit* m_viewer = nullptr;
    std::unique_ptr<QTextDocument> m_currentDoc;
};

} // namespace apron
