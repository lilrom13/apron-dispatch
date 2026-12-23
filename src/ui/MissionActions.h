#pragma once

#include <QObject>

class QAction;

namespace apron {

class RecordTable;

// What the user can do with the mission selected in a list: the buttons of the mission tabs and the
// right-click menu of their tables.
class MissionActions : public QObject {
    Q_OBJECT
public:
    explicit MissionActions(RecordTable* missions);

    QAction* briefing;
    QAction* edit;
    QAction* nextLeg;
    QAction* duplicate;
    QAction* repeat;
    QAction* departureTimes;
    QAction* fuelStop;
    QAction* atcPlan;
    QAction* setUpInSim;
    QAction* routeWeather;
    QAction* performanceTables; // only visible for an aircraft that has them
    QAction* remove;

signals:
    void openBriefingRequested(const QString& missionId);
    void editMissionRequested(const QString& missionId);
    void nextLegRequested(const QString& missionId);
    void duplicateMissionRequested(const QString& missionId);
    void repeatMissionRequested(const QString& missionId);
    void departureTimesRequested(const QString& missionId);
    void fuelStopRequested(const QString& missionId);
    void atcPlanRequested(const QString& missionId);
    void setUpInSimRequested(const QString& missionId);
    void openRouteWeatherRequested(const QString& missionId);
    void openPerformanceTablesRequested(const QString& missionId);
    void deleteMissionRequested(const QString& missionId);

private:
    void update();

    RecordTable* m_missions;
};

} // namespace apron
