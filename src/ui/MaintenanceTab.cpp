#include "MaintenanceTab.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "domain/PostFlight.h"

#include <QBrush>
#include <QColor>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace apron {

namespace {
QColor stateColor(MaintenanceState s) {
    switch (s) {
        case MaintenanceState::Overdue: return QColor("#ffd6d6");
        case MaintenanceState::DueSoon: return QColor("#fff3c4");
        case MaintenanceState::Ok: return QColor("#e3f4e3");
        case MaintenanceState::NotTracked: break;
    }
    return QColor();
}
} // namespace

MaintenanceTab::MaintenanceTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);

    auto* fleetBox = new QGroupBox("Fleet Airframe Totals", this);
    auto* fl = new QVBoxLayout(fleetBox);
    m_fleet = makeRecordTable(fleetBox, {"Tail", "Model", "Airframe Hours", "Cycles", "Tracked Flights",
                                   "Overdue", "Due Soon", "Items"});
    m_fleet->setMaximumHeight(200);
    fl->addWidget(m_fleet);
    root->addWidget(fleetBox);

    auto* itemsBox = new QGroupBox("Maintenance Items", this);
    auto* il = new QVBoxLayout(itemsBox);
    auto* bar = new QHBoxLayout();
    m_itemsLabel = new QLabel("Select an aircraft.", itemsBox);
    m_itemsLabel->setStyleSheet("font-family:'Courier New',monospace; font-weight:bold; color:#0a246a;");
    m_btnDone = new QPushButton("Mark Selected Item Done Now", itemsBox);
    m_btnDone->setToolTip("Record the item as done at the current airframe hours, cycles and today's date");
    m_btnEdit = new QPushButton("Edit Items...", itemsBox);
    bar->addWidget(m_itemsLabel, 1);
    bar->addWidget(m_btnDone);
    bar->addWidget(m_btnEdit);
    il->addLayout(bar);
    m_items = makeRecordTable(itemsBox, {"Item", "State", "Remaining", "Interval", "Last Done", "Notes"});
    il->addWidget(m_items);
    root->addWidget(itemsBox, 1);

    connect(m_fleet, &QTableWidget::itemSelectionChanged, this, &MaintenanceTab::refreshItems);
    connect(m_btnEdit, &QPushButton::clicked, this, [this]() {
        const QString id = selectedAircraftId();
        if (!id.isEmpty()) emit editAircraftRequested(id);
    });
    connect(m_btnDone, &QPushButton::clicked, this, [this]() {
        const QString acId = selectedAircraftId();
        const QTableWidgetItem* it = m_items->item(m_items->currentRow(), 0);
        if (acId.isEmpty() || !it) return;
        const QString itemId = it->data(Qt::UserRole).toString(); // the table may be filled again while the question is open
        const auto ans = QMessageBox::question(
            this, "Mark Maintenance Done",
            QString("Record '%1' as done now (current airframe hours, cycles and today's date)?").arg(it->text()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ans != QMessageBox::Yes) return;
        QString err;
        if (!m_controller->markMaintenanceDone(acId, itemId, &err)) {
            QMessageBox::warning(this, "Maintenance", err);
        }
    });
    auto* refreshShown = new RefreshWhenShown(this, [this]() { refresh(); });
    connect(m_controller, &DispatchController::dataChanged, refreshShown, &RefreshWhenShown::request);
    refreshShown->request();
}

QString MaintenanceTab::selectedAircraftId() const {
    const QTableWidgetItem* it = m_fleet->item(m_fleet->currentRow(), 0);
    return it ? it->data(Qt::UserRole).toString() : QString();
}

void MaintenanceTab::refresh() {
    const QString keep = selectedAircraftId();
    m_fleet->blockSignals(true);
    m_fleet->setRowCount(0);
    int keepRow = 0;
    for (const Aircraft& ac : m_controller->data().aircraft) {
        const AirframeTotals totals = m_controller->airframeTotalsFor(ac.id);
        const QList<MaintenanceStatus> st = m_controller->maintenanceFor(ac.id);
        int overdue = 0;
        int dueSoon = 0;
        for (const auto& s : st) {
            if (s.state == MaintenanceState::Overdue) ++overdue;
            if (s.state == MaintenanceState::DueSoon) ++dueSoon;
        }
        const int r = m_fleet->rowCount();
        m_fleet->insertRow(r);
        const QStringList cells = {ac.tailNumber, ac.model, QString::number(totals.hours, 'f', 1),
                                   QString::number(totals.cycles), QString::number(totals.trackedFlights),
                                   QString::number(overdue), QString::number(dueSoon), QString::number(st.size())};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c == 0) item->setData(Qt::UserRole, ac.id);
            if (overdue > 0) item->setBackground(stateColor(MaintenanceState::Overdue));
            else if (dueSoon > 0) item->setBackground(stateColor(MaintenanceState::DueSoon));
            m_fleet->setItem(r, c, item);
        }
        if (ac.id == keep) keepRow = r;
    }
    m_fleet->resizeColumnsToContents();
    m_fleet->horizontalHeader()->setStretchLastSection(true);
    if (m_fleet->rowCount() > 0) m_fleet->selectRow(keepRow);
    m_fleet->blockSignals(false);
    refreshItems();
}

void MaintenanceTab::refreshItems() {
    const QString acId = selectedAircraftId();
    const Aircraft* ac = m_controller->findAircraft(acId);
    m_items->setRowCount(0);
    m_btnEdit->setEnabled(ac != nullptr);
    if (!ac) {
        m_itemsLabel->setText("Select an aircraft.");
        m_btnDone->setEnabled(false);
        return;
    }
    const QList<MaintenanceStatus> statuses = m_controller->maintenanceFor(acId);
    for (const MaintenanceItem& item : ac->maintenance) {
        MaintenanceStatus st;
        for (const auto& s : statuses) {
            if (s.itemId == item.id) st = s;
        }
        QStringList interval;
        if (item.intervalHours > 0) interval << QString("%1 h").arg(item.intervalHours, 0, 'f', 1);
        if (item.intervalCycles > 0) interval << QString("%1 cyc").arg(item.intervalCycles);
        if (item.intervalDays > 0) interval << QString("%1 d").arg(item.intervalDays);
        QStringList last;
        if (item.lastDoneHours > 0) last << QString("%1 h").arg(item.lastDoneHours, 0, 'f', 1);
        if (item.lastDoneCycles > 0) last << QString("%1 cyc").arg(item.lastDoneCycles);
        if (!item.lastDoneDate.isEmpty()) last << item.lastDoneDate;

        const int r = m_items->rowCount();
        m_items->insertRow(r);
        const QStringList cells = {item.name, toString(st.state), st.summary, interval.join(" / "),
                                   last.join(" / "), item.notes};
        for (int c = 0; c < cells.size(); ++c) {
            auto* cell = new QTableWidgetItem(cells[c]);
            if (c == 0) cell->setData(Qt::UserRole, item.id);
            const QColor bg = stateColor(st.state);
            if (bg.isValid()) cell->setBackground(bg);
            m_items->setItem(r, c, cell);
        }
    }
    m_items->resizeColumnsToContents();
    m_items->horizontalHeader()->setStretchLastSection(true);
    const AirframeTotals totals = m_controller->airframeTotalsFor(acId);
    m_itemsLabel->setText(ac->maintenance.isEmpty()
                              ? QString("%1: no maintenance items. Use Edit Items... to add inspections.").arg(ac->tailNumber)
                              : QString("%1  |  %2 H  |  %3 CYC").arg(ac->tailNumber)
                                    .arg(totals.hours, 0, 'f', 1).arg(totals.cycles));
    m_btnDone->setEnabled(!ac->maintenance.isEmpty());
}

} // namespace apron
