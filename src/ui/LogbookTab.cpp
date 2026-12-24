#include "LogbookTab.h"
#include "ReplayDialog.h"
#include "StatisticsDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/PostFlight.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>

namespace apron {

namespace {
QString hhmm(int minutes) {
    return QString("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0'));
}

QString csvField(QString s) {
    if (s.contains(',') || s.contains('"') || s.contains('\n')) {
        s.replace("\"", "\"\"");
        return "\"" + s + "\"";
    }
    return s;
}
} // namespace

LogbookTab::LogbookTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);

    auto* bar = new QHBoxLayout();
    bar->addWidget(new QLabel(tl("Pilot:"), this));
    m_pilotFilter = new QComboBox(this);
    m_pilotFilter->setMinimumWidth(200);
    bar->addWidget(m_pilotFilter);
    m_summary = new QLabel(this);
    m_summary->setStyleSheet(themed("font-family:'Courier New',monospace; font-weight:bold; color:#0a246a;"));
    bar->addWidget(m_summary, 1);
    auto* statistics = new QPushButton(tl("Statistics..."), this);
    statistics->setToolTip(tl("Hours, landings, punctuality and fuel of all completed flights, or of one pilot or aircraft."));
    connect(statistics, &QPushButton::clicked, this, [this]() { StatisticsDialog(m_controller, this).exec(); });
    bar->addWidget(statistics);
    m_debrief = new QPushButton(tl("Flight Debrief..."), this);
    m_debrief->setToolTip(tl("The selected flight against its plan: late or early, fuel, phases, takeoff and landing."));
    bar->addWidget(m_debrief);
    m_replay = new QPushButton(tl("Replay Flight..."), this);
    m_replay->setToolTip(tl("Plays the recorded track of the selected flight. Flights followed in X-Plane have one."));
    bar->addWidget(m_replay);
    auto* btnExport = new QPushButton(tl("Export CSV..."), this);
    bar->addWidget(btnExport);
    root->addLayout(bar);

    auto* totalsBox = new QGroupBox(tl("Pilot Totals"), this);
    auto* totals = new QVBoxLayout(totalsBox);
    m_totals = makeRecordTable(totalsBox, {tl("Pilot"), tl("Flights"), tl("Block"), tl("Flight"), tl("PIC"), tl("SIC"), tl("Night"), tl("Landings"), tl("At Night"), tl("Last Flight")});
    m_totals->setMaximumHeight(170);
    totals->addWidget(m_totals);
    root->addWidget(totalsBox);

    auto* entriesBox = new QGroupBox(tl("Logbook Entries (completed flights with post-flight records)"), this);
    auto* el = new QVBoxLayout(entriesBox);
    m_entries = makeRecordTable(entriesBox, {"Date", "Mission", tl("From"), tl("To"), tl("Aircraft"), "Type", tl("Pilot"), tl("Role"),
                                       tl("Block"), tl("Flight"), tl("Night"), tl("Ldg")});
    el->addWidget(m_entries);
    root->addWidget(entriesBox, 1);

    connect(m_pilotFilter, &QComboBox::currentIndexChanged, this, &LogbookTab::refresh);
    connect(btnExport, &QPushButton::clicked, this, &LogbookTab::exportCsv);
    connect(m_entries, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        const QTableWidgetItem* it = m_entries->item(row, 1);
        if (it) emit openBriefingRequested(it->data(Qt::UserRole).toString());
    });
    connect(m_entries, &QTableWidget::itemSelectionChanged, this, &LogbookTab::updateFlightButtons);
    connect(m_debrief, &QPushButton::clicked, this, [this]() { emit debriefRequested(selectedMissionId()); });
    connect(m_replay, &QPushButton::clicked, this, [this]() {
        ReplayDialog dlg(m_controller, selectedMissionId(), this);
        dlg.exec();
    });
    updateFlightButtons();
    auto* refreshShown = new RefreshWhenShown(this, [this]() { refresh(); });
    connect(m_controller, &DispatchController::dataChanged, refreshShown, &RefreshWhenShown::request);
    refreshShown->request();
}

QString LogbookTab::selectedMissionId() const {
    const QTableWidgetItem* it = m_entries->item(m_entries->currentRow(), 1);
    return it ? it->data(Qt::UserRole).toString() : QString();
}

void LogbookTab::updateFlightButtons() {
    m_debrief->setEnabled(!selectedMissionId().isEmpty());
    m_replay->setEnabled(m_controller->hasSavedTrack(selectedMissionId()));
}

void LogbookTab::refresh() {
    const QList<LogbookEntry> all = m_controller->logbook();
    const QList<PilotTotals> totals = pilotTotals(all);

    const QString selected = m_pilotFilter->currentData().toString();
    m_pilotFilter->blockSignals(true);
    m_pilotFilter->clear();
    m_pilotFilter->addItem(tl("All Pilots"), QString());
    for (const auto& t : totals) m_pilotFilter->addItem(t.pilot, t.pilot);
    const int idx = m_pilotFilter->findData(selected);
    m_pilotFilter->setCurrentIndex(idx >= 0 ? idx : 0);
    m_pilotFilter->blockSignals(false);
    const QString pilot = m_pilotFilter->currentData().toString();

    m_totals->setRowCount(0);
    for (const auto& t : totals) {
        if (!pilot.isEmpty() && t.pilot != pilot) continue;
        const int r = m_totals->rowCount();
        m_totals->insertRow(r);
        const QStringList cells = {t.pilot, QString::number(t.flights), hhmm(t.blockMinutes), hhmm(t.airborneMinutes),
                                   hhmm(t.picMinutes), hhmm(t.sicMinutes), hhmm(t.nightMinutes), QString::number(t.landings),
                                   QString::number(t.nightLandings), t.lastFlightUtc};
        for (int c = 0; c < cells.size(); ++c) m_totals->setItem(r, c, new QTableWidgetItem(cells[c]));
    }
    m_totals->resizeColumnsToContents();
    m_totals->horizontalHeader()->setStretchLastSection(true);

    m_entries->setRowCount(0);
    int block = 0;
    int air = 0;
    int night = 0;
    int shown = 0;
    for (const auto& e : all) {
        if (!pilot.isEmpty() && e.pilot != pilot) continue;
        const int r = m_entries->rowCount();
        m_entries->insertRow(r);
        const QStringList cells = {e.dateUtc, e.missionCode, e.departureIcao, e.arrivalIcao, e.aircraftTail,
                                   e.aircraftType, e.pilot, tl(e.role), hhmm(e.blockMinutes), hhmm(e.airborneMinutes),
                                   hhmm(e.nightMinutes), QString::number(e.landings) + (e.nightLandings > 0 ? " N" : "")};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c == 1) item->setData(Qt::UserRole, e.missionId);
            if (c == 3 && !e.plannedArrivalIcao.isEmpty()) {
                item->setText(e.arrivalIcao + " (DIV)");
                item->setToolTip(tl("Diverted, planned to %1").arg(e.plannedArrivalIcao));
            }
            m_entries->setItem(r, c, item);
        }
        block += e.blockMinutes;
        air += e.airborneMinutes;
        night += e.nightMinutes;
        ++shown;
    }
    updateFlightButtons();
    m_entries->resizeColumnsToContents();
    m_entries->horizontalHeader()->setStretchLastSection(true);
    m_summary->setText(all.isEmpty()
                           ? tl("No completed flights yet. Record actuals on the Briefing tab (More > Post-Flight...).")
                           : tl("%1 ENTRIES | BLOCK %2 | FLIGHT %3 | NIGHT %4").arg(shown).arg(hhmm(block), hhmm(air), hhmm(night)));
}

void LogbookTab::exportCsv() {
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, tl("Export Logbook"), docs + "/apron-logbook.csv",
                                                      tl("CSV Files (*.csv)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QMessageBox::critical(this, tl("Export Failed"), f.errorString());
        return;
    }
    QTextStream out(&f);
    out << "date_utc,mission,from,to,aircraft,type,pilot,role,block_min,flight_min,landings,diverted_from,night_min,night_landings\n";
    const QString pilot = m_pilotFilter->currentData().toString();
    for (const auto& e : m_controller->logbook()) {
        if (!pilot.isEmpty() && e.pilot != pilot) continue;
        out << QStringList{csvField(e.dateUtc), csvField(e.missionCode), csvField(e.departureIcao),
                           csvField(e.arrivalIcao), csvField(e.aircraftTail), csvField(e.aircraftType),
                           csvField(e.pilot), e.role, QString::number(e.blockMinutes),
                           QString::number(e.airborneMinutes), QString::number(e.landings), csvField(e.plannedArrivalIcao),
                           QString::number(e.nightMinutes), QString::number(e.nightLandings)}
                   .join(',')
            << "\n";
    }
    emit statusNotification(tl("LOGBOOK EXPORTED: ") + path);
}

} // namespace apron
