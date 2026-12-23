#pragma once

#include "domain/MissionStatus.h"

#include <QWidget>

class QLabel;
class QPushButton;

namespace apron {

class DispatchController;
class FleetScheduleWidget;
class MissionActions;
class MissionFilterProxyModel;
class RecordTable;
struct Mission;

class OperationsTab : public QWidget {
    Q_OBJECT
public:
    explicit OperationsTab(DispatchController* controller, QWidget* parent = nullptr);

    MissionActions* actions() const { return m_actions; }

signals:
    void missionRescheduled(const apron::Mission& before, const apron::Mission& after);
    void statusChangeRequested(const QString& missionId, apron::MissionStatus to);
    void postFlightRequested(const QString& missionId);
    void debriefRequested(const QString& missionId);

private:
    QWidget* buildWeekView();
    void onDataChanged();
    void updateInspector();
    void doNextStep();
    void moveMission(const QString& missionId, const QString& aircraftId, const QDateTime& departureUtc);

    DispatchController* m_controller = nullptr;
    MissionFilterProxyModel* m_proxy = nullptr;

    QLabel* m_statActive = nullptr;
    QLabel* m_statPax = nullptr;
    QLabel* m_statPayload = nullptr;
    QLabel* m_statAirports = nullptr;
    QLabel* m_statFleet = nullptr;
    QLabel* m_statAlerts = nullptr;
    QLabel* m_statMaint = nullptr;

    RecordTable* m_table = nullptr;
    FleetScheduleWidget* m_schedule = nullptr;
    MissionActions* m_actions = nullptr;

    QLabel* m_inspHeader = nullptr;
    QLabel* m_nextStep = nullptr;
    QPushButton* m_btnNextStep = nullptr;
    QLabel* m_inspDep = nullptr;
    QLabel* m_inspArr = nullptr;
    QLabel* m_inspCrew = nullptr;
    QLabel* m_inspAircraft = nullptr;
    QLabel* m_inspPax = nullptr;
    QLabel* m_inspPayload = nullptr;
    QLabel* m_inspDepFbo = nullptr;
    QLabel* m_inspArrFbo = nullptr;
    QLabel* m_inspNotes = nullptr;
    QLabel* m_inspAlerts = nullptr;
    QLabel* m_inspWeather = nullptr;

};

} // namespace apron
