#include "MaintenanceTab.h"
#include "DefectDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/PostFlight.h"
#include "domain/TechnicalLog.h"
#include "domain/Language.h"

#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QDateTime>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

namespace {
QColor stateColor(MaintenanceState s) {
    switch (s) {
        case MaintenanceState::Overdue: return paper(QColor("#ffd6d6"));
        case MaintenanceState::DueSoon: return paper(QColor("#fff3c4"));
        case MaintenanceState::Ok: return paper(QColor("#e3f4e3"));
        case MaintenanceState::NotTracked: break;
    }
    return QColor();
}
} // namespace

MaintenanceTab::MaintenanceTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);

    auto* fleetBox = new QGroupBox(tl("Fleet Airframe Totals"), this);
    auto* fl = new QVBoxLayout(fleetBox);
    m_fleet = makeRecordTable(fleetBox, {tl("Tail"), tl("Model"), tl("Airframe Hours"), "Cycles", tl("Tracked Flights"),
                                   tl("Overdue", "maintenance"), tl("Due Soon"), tl("Items"), tl("Defects")});
    m_fleet->setMaximumHeight(200);
    fl->addWidget(m_fleet);
    root->addWidget(fleetBox);

    auto* itemsBox = new QGroupBox(tl("Maintenance Items"), this);
    auto* il = new QVBoxLayout(itemsBox);
    auto* bar = new QHBoxLayout();
    m_itemsLabel = new QLabel(tl("Select an aircraft."), itemsBox);
    m_itemsLabel->setStyleSheet(themed("font-family:'Courier New',monospace; font-weight:bold; color:#0a246a;"));
    m_btnDone = new QPushButton(tl("Mark Selected Item Done Now"), itemsBox);
    m_btnDone->setToolTip(tl("Record the item as done at the current airframe hours, cycles and today's date"));
    m_btnEdit = new QPushButton(tl("Edit Items..."), itemsBox);
    bar->addWidget(m_itemsLabel, 1);
    bar->addWidget(m_btnDone);
    bar->addWidget(m_btnEdit);
    il->addLayout(bar);
    m_items = makeRecordTable(itemsBox, {tl("Item"), tl("State"), tl("Remaining"), tl("Interval"), tl("Last Done"), "Notes"});
    il->addWidget(m_items);
    root->addWidget(itemsBox, 1);
    root->addWidget(buildTechnicalLog(), 1);

    connect(m_fleet, &QTableWidget::itemSelectionChanged, this, [this]() {
        refreshItems();
        refreshDefects();
    });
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
            this, tl("Mark Maintenance Done"),
            tl("Record '%1' as done now (current airframe hours, cycles and today's date)?").arg(it->text()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ans != QMessageBox::Yes) return;
        QString err;
        if (!m_controller->markMaintenanceDone(acId, itemId, &err)) {
            QMessageBox::warning(this, tl("Maintenance"), err);
        }
    });
    auto* refreshShown = new RefreshWhenShown(this, [this]() { refresh(); });
    connect(m_controller, &DispatchController::dataChanged, refreshShown, &RefreshWhenShown::request);
    refreshShown->request();
}

QWidget* MaintenanceTab::buildTechnicalLog() {
    auto* box = new QGroupBox(tl("Technical Log"), this);
    auto* lay = new QVBoxLayout(box);
    auto* bar = new QHBoxLayout();
    m_showFixed = new QCheckBox(tl("Show fixed defects"), box);
    m_btnReport = new QPushButton(tl("Report a Defect..."), box);
    m_btnReport->setToolTip(tl("The aircraft stays on the ground until the defect is fixed, or deferred to a date"));
    m_btnDefect = new QPushButton(tl("Defer, Fix or Edit..."), box);
    bar->addWidget(m_showFixed);
    bar->addStretch();
    bar->addWidget(m_btnReport);
    bar->addWidget(m_btnDefect);
    lay->addLayout(bar);
    m_defects = makeRecordTable(box, {tl("Reported"), tl("State"), tl("Defect"), tl("Deferred To"), tl("Limits"), "Mission", tl("Repair")});
    lay->addWidget(m_defects);
    connect(m_showFixed, &QCheckBox::toggled, this, &MaintenanceTab::refreshDefects);
    connect(m_btnReport, &QPushButton::clicked, this, [this]() { editDefect(true); });
    connect(m_btnDefect, &QPushButton::clicked, this, [this]() { editDefect(false); });
    connect(m_defects, &QTableWidget::itemDoubleClicked, this, [this]() { editDefect(false); });
    return box;
}

void MaintenanceTab::editDefect(bool isNew) {
    const Aircraft* ac = m_controller->findAircraft(selectedAircraftId());
    if (!ac) return;
    const QString aircraftId = ac->id; // the fleet may change while the window is open
    Defect defect;
    if (!isNew) {
        const QTableWidgetItem* row = m_defects->item(m_defects->currentRow(), 0);
        const QString id = row ? row->data(Qt::UserRole).toString() : QString();
        const auto it = std::find_if(ac->defects.cbegin(), ac->defects.cend(), [&id](const Defect& d) { return d.id == id; });
        if (id.isEmpty() || it == ac->defects.cend()) return;
        defect = *it;
    }
    DefectDialog dlg(defect, ac->tailNumber, QDateTime::currentDateTimeUtc().date(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->saveDefect(aircraftId, dlg.defect(), &err)) QMessageBox::warning(this, tl("Technical Log"), err);
}

void MaintenanceTab::refreshDefects() {
    const Aircraft* ac = m_controller->findAircraft(selectedAircraftId());
    const QTableWidgetItem* selected = m_defects->item(m_defects->currentRow(), 0);
    const QString keep = selected ? selected->data(Qt::UserRole).toString() : QString();
    m_defects->setRowCount(0);
    m_btnReport->setEnabled(ac != nullptr);
    const QDate today = QDateTime::currentDateTimeUtc().date();
    const QList<Defect> all = ac ? ac->defects : QList<Defect>{};
    for (auto it = all.crbegin(); it != all.crend(); ++it) { // the newest first
        const Defect& d = *it;
        const DefectState state = defectState(d, today);
        if (state == DefectState::Fixed && !m_showFixed->isChecked()) continue;
        QStringList limits;
        if (d.maxFlightLevel > 0) limits << tl("Not above FL%1").arg(d.maxFlightLevel, 3, 10, QChar('0'));
        if (!d.restriction.isEmpty()) limits << d.restriction;
        const int r = m_defects->rowCount();
        m_defects->insertRow(r);
        const QStringList cells{d.reportedOn, toString(state), d.text, d.deferredTo, limits.join("; "), d.missionCode,
                                QStringList{d.fixedOn, d.work}.join(" ").trimmed()};
        const QColor background = stateColor(isOnTheGround(state)             ? MaintenanceState::Overdue
                                             : state == DefectState::Deferred ? MaintenanceState::DueSoon
                                                                              : MaintenanceState::Ok);
        for (int c = 0; c < cells.size(); ++c) {
            auto* cell = new QTableWidgetItem(cells[c]);
            if (c == 0) cell->setData(Qt::UserRole, d.id);
            cell->setBackground(background);
            m_defects->setItem(r, c, cell);
        }
        if (r == 0 || d.id == keep) m_defects->selectRow(r);
    }
    m_defects->resizeColumnsToContents();
    m_defects->horizontalHeader()->setStretchLastSection(true);
    m_btnDefect->setEnabled(m_defects->rowCount() > 0);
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
    const QDate today = QDateTime::currentDateTimeUtc().date();
    for (const Aircraft& ac : m_controller->data().aircraft) {
        const AirframeTotals totals = m_controller->airframeTotalsFor(ac.id);
        const QList<MaintenanceStatus> st = m_controller->maintenanceFor(ac.id);
        int overdue = 0;
        int dueSoon = 0;
        for (const auto& s : st) {
            if (s.state == MaintenanceState::Overdue) ++overdue;
            if (s.state == MaintenanceState::DueSoon) ++dueSoon;
        }
        const QList<Defect> defects = unfixedDefects(ac);
        const bool grounded = std::any_of(defects.cbegin(), defects.cend(), [&today](const Defect& d) { return isOnTheGround(defectState(d, today)); });
        const int r = m_fleet->rowCount();
        m_fleet->insertRow(r);
        const QStringList cells = {ac.tailNumber, ac.model, QString::number(totals.hours, 'f', 1),
                                   QString::number(totals.cycles), QString::number(totals.trackedFlights),
                                   QString::number(overdue), QString::number(dueSoon), QString::number(st.size()),
                                   QString::number(defects.size())};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c == 0) item->setData(Qt::UserRole, ac.id);
            if (overdue > 0 || grounded) item->setBackground(stateColor(MaintenanceState::Overdue));
            else if (dueSoon > 0 || !defects.isEmpty()) item->setBackground(stateColor(MaintenanceState::DueSoon));
            m_fleet->setItem(r, c, item);
        }
        if (ac.id == keep) keepRow = r;
    }
    m_fleet->resizeColumnsToContents();
    m_fleet->horizontalHeader()->setStretchLastSection(true);
    if (m_fleet->rowCount() > 0) m_fleet->selectRow(keepRow);
    m_fleet->blockSignals(false);
    refreshItems();
    refreshDefects();
}

void MaintenanceTab::refreshItems() {
    const QString acId = selectedAircraftId();
    const Aircraft* ac = m_controller->findAircraft(acId);
    m_items->setRowCount(0);
    m_btnEdit->setEnabled(ac != nullptr);
    if (!ac) {
        m_itemsLabel->setText(tl("Select an aircraft."));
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
        if (item.intervalCycles > 0) interval << tl("%1 cyc").arg(item.intervalCycles);
        if (item.intervalDays > 0) interval << tl("%1 d").arg(item.intervalDays);
        QStringList last;
        if (item.lastDoneHours > 0) last << QString("%1 h").arg(item.lastDoneHours, 0, 'f', 1);
        if (item.lastDoneCycles > 0) last << tl("%1 cyc").arg(item.lastDoneCycles);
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
                              ? tl("%1: no maintenance items. Use Edit Items... to add inspections.").arg(ac->tailNumber)
                              : QString("%1  |  %2 H  |  %3 CYC").arg(ac->tailNumber)
                                    .arg(totals.hours, 0, 'f', 1).arg(totals.cycles));
    m_btnDone->setEnabled(!ac->maintenance.isEmpty());
}

} // namespace apron
