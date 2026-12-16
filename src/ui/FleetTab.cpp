#include "FleetTab.h"
#include "RecordTable.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/FleetTableModel.h"

#include <QMenu>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QVBoxLayout>

namespace apron {

FleetTab::FleetTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    m_countLabel = new QLabel("(0 aircraft)", this);
    m_countLabel->setStyleSheet("color:#444444;");

    bar->addWidget(m_countLabel);
    bar->addStretch();

    auto* addMenu = new QMenu(this);
    addMenu->addAction("New Aircraft...", this, &FleetTab::addAircraftRequested);
    addMenu->addAction("From Little Navmap Performance File (.lnmperf)...", this, &FleetTab::importLnmPerfRequested);
    m_btnEdit = new QPushButton("Edit...", this);
    m_btnDel = new QPushButton("Delete...", this);

    bar->addWidget(makeMenuButton("Add Aircraft", addMenu, this));
    bar->addWidget(m_btnEdit);
    bar->addWidget(m_btnDel);
    root->addLayout(bar);

    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_controller->fleetModel());
    m_proxy->setSortRole(FleetTableModel::SortValueRole);
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setDynamicSortFilter(true);

    m_table = new RecordTable(m_proxy, FleetTableModel::AircraftIdRole, FleetTableModel::ColTail, this);
    root->addWidget(m_table, 1);

    connect(m_table, &RecordTable::selectedRecordChanged, this, &FleetTab::updateButtons);
    connect(m_table, &RecordTable::recordOpened, this, &FleetTab::editAircraftRequested);
    connect(m_btnEdit, &QPushButton::clicked, this, [this]() { emit editAircraftRequested(m_table->selectedId()); });
    connect(m_btnDel, &QPushButton::clicked, this, [this]() { emit deleteAircraftRequested(m_table->selectedId()); });

    auto* refresh = new RefreshWhenShown(this, [this]() {
        m_countLabel->setText(QString("%1 aircraft").arg(m_proxy->rowCount()));
        m_table->fitColumns();
        updateButtons();
    });
    connect(m_controller, &DispatchController::dataChanged, refresh, &RefreshWhenShown::request);
    updateButtons();
    refresh->request();
}

void FleetTab::updateButtons() {
    const bool has = !m_table->selectedId().isEmpty();
    m_btnEdit->setEnabled(has);
    m_btnDel->setEnabled(has);
}

} // namespace apron
