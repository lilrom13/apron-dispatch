#include "MissionsTab.h"
#include "MissionActions.h"
#include "RecordTable.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/MissionFilterProxyModel.h"
#include "app/MissionTableModel.h"
#include "domain/Models.h"
#include "domain/Language.h"

#include <QMenu>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace apron {

MissionsTab::MissionsTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);

    bar->addWidget(new QLabel(tl("Search:"), this));
    m_search = new QLineEdit(this);
    m_search->setFixedWidth(220);
    m_search->setPlaceholderText(tl("Code, ICAO, city, PAX, cargo..."));
    bar->addWidget(m_search);

    bar->addWidget(new QLabel(tl("Status:"), this));
    m_statusFilter = new QComboBox(this);
    m_statusFilter->addItem(tl("All", "missions"), "All");
    addChoices(m_statusFilter, missionStatusList());
    bar->addWidget(m_statusFilter);

    m_payloadOnly = new QCheckBox(tl("Payload flights only"), this);
    bar->addWidget(m_payloadOnly);
    bar->addStretch();

    m_proxy = new MissionFilterProxyModel(this);
    m_proxy->setSourceModel(m_controller->missionModel());

    m_table = new RecordTable(m_proxy, MissionTableModel::MissionIdRole, MissionTableModel::ColEtd, this);
    m_actions = new MissionActions(m_table);
    connect(m_table, &RecordTable::recordOpened, m_actions, &MissionActions::editMissionRequested);

    auto* more = new QMenu(this);
    more->addActions({m_actions->nextLeg, m_actions->duplicate, m_actions->repeat, m_actions->departureTimes, m_actions->fuelStop, m_actions->atcPlan, m_actions->setUpInSim, m_actions->routeWeather, m_actions->performanceTables});
    more->addSeparator();
    more->addAction(m_actions->remove);
    bar->addWidget(makeButton(m_actions->briefing, this, "font-weight:bold;"));
    bar->addWidget(makeButton(m_actions->edit, this));
    bar->addWidget(makeMenuButton(tl("More"), more, this));
    root->addLayout(bar);
    root->addWidget(m_table, 1);

    m_refresh = new RefreshWhenShown(this, [this]() { m_table->fitColumns(); });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& text) {
        m_proxy->setSearchText(text);
        m_refresh->request();
    });
    connect(m_statusFilter, &QComboBox::currentIndexChanged, this, [this]() {
        m_proxy->setStatusFilter(m_statusFilter->currentData().toString());
        m_refresh->request();
    });
    connect(m_payloadOnly, &QCheckBox::toggled, this, [this](bool on) {
        m_proxy->setPayloadOnly(on);
        m_refresh->request();
    });

    connect(m_controller, &DispatchController::dataChanged, m_refresh, &RefreshWhenShown::request);
    m_refresh->request();
}

} // namespace apron
