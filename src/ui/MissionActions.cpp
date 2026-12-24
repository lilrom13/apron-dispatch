#include "MissionActions.h"
#include "RecordTable.h"
#include "app/MissionTableModel.h"
#include "domain/Language.h"

#include <QAction>

namespace apron {

MissionActions::MissionActions(RecordTable* missions) : QObject(missions), m_missions(missions) {
    const auto add = [this](const QString& text, void (MissionActions::*signal)(const QString&)) {
        auto* action = new QAction(text, this);
        connect(action, &QAction::triggered, this, [this, signal]() {
            const QString id = m_missions->selectedId();
            if (!id.isEmpty()) emit (this->*signal)(id);
        });
        m_missions->addAction(action);
        return action;
    };
    briefing = add(tl("Open Briefing"), &MissionActions::openBriefingRequested);
    edit = add(tl("Edit..."), &MissionActions::editMissionRequested);
    nextLeg = add(tl("Add Next Leg..."), &MissionActions::nextLegRequested);
    duplicate = add(tl("Duplicate"), &MissionActions::duplicateMissionRequested);
    repeat = add(tl("Repeat..."), &MissionActions::repeatMissionRequested);
    departureTimes = add(tl("Compare Departure Times..."), &MissionActions::departureTimesRequested);
    fuelStop = add(tl("Plan Fuel Stop..."), &MissionActions::fuelStopRequested);
    atcPlan = add(tl("ATC Flight Plan..."), &MissionActions::atcPlanRequested);
    setUpInSim = add(tl("Set Up in X-Plane..."), &MissionActions::setUpInSimRequested);
    routeWeather = add(tl("Weather Charts..."), &MissionActions::openRouteWeatherRequested);
    performanceTables = add(tl("Performance Tables..."), &MissionActions::openPerformanceTablesRequested);
    remove = add(tl("Delete..."), &MissionActions::deleteMissionRequested);
    m_missions->setContextMenuPolicy(Qt::ActionsContextMenu);

    connect(m_missions, &RecordTable::selectedRecordChanged, this, &MissionActions::update);
    connect(m_missions->model(), &QAbstractItemModel::modelReset, this, &MissionActions::update);
    update();
}

void MissionActions::update() {
    const bool has = !m_missions->selectedId().isEmpty();
    for (QAction* action : {briefing, edit, nextLeg, duplicate, repeat, departureTimes, fuelStop, atcPlan, setUpInSim, routeWeather, remove}) action->setEnabled(has);
    performanceTables->setVisible(has && m_missions->currentIndex().data(MissionTableModel::HasTablesRole).toBool());
}

} // namespace apron
