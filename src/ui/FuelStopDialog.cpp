#include "FuelStopDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/Economy.h"
#include "domain/Language.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace apron {

FuelStopDialog::FuelStopDialog(DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_missionId(missionId) {
    setWindowTitle(tl("Plan Fuel Stop"));
    resize(1080, 520);
    m_flight = new QLabel(this);
    m_flight->setWordWrap(true);
    m_ground = new QSpinBox(this);
    m_ground->setRange(10, 600);
    m_ground->setSingleStep(5);
    m_ground->setValue(40);
    m_ground->setSuffix(" min");
    m_ground->setKeyboardTracking(false);
    auto* top = new QHBoxLayout;
    top->addWidget(m_flight, 1);
    top->addWidget(new QLabel(tl("On the ground:"), this));
    top->addWidget(m_ground);

    QStringList headers{tl("STOP"), tl("NAME"), tl("FIRST LEG"), tl("SECOND LEG"), tl("DETOUR"), tl("TOTAL TIME"), tl("RUNWAY"), tl("FUEL TO LOAD")};
    if (controller->data().settings.economy.enabled) headers << tl("FUEL PRICE");
    headers << tl("WEATHER") << tl("NOT POSSIBLE BECAUSE");
    m_table = makeRecordTable(this, headers);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);

    m_use = new QPushButton(tl("Land There"), this);
    m_use->setDefault(true);
    auto* close = new QPushButton(tl("Close"), this);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_note, 1);
    bottom->addWidget(m_use);
    bottom->addWidget(close);
    auto* root = new QVBoxLayout(this);
    root->addLayout(top);
    root->addWidget(m_table, 1);
    root->addLayout(bottom);

    connect(m_ground, &QSpinBox::valueChanged, this, &FuelStopDialog::refresh);
    connect(m_table, &QTableWidget::doubleClicked, m_use, &QPushButton::click);
    connect(m_use, &QPushButton::clicked, this, &QDialog::accept);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    refresh();
}

void FuelStopDialog::refresh() {
    const auto mission = m_controller->findMission(m_missionId);
    if (!mission) return;
    const MissionMetrics direct = m_controller->computeMetrics(*mission);
    const Airport *from = m_controller->findAirport(mission->departureAirportId), *to = m_controller->findAirport(mission->arrivalAirportId);
    const Aircraft* own = m_controller->findAircraft(mission->aircraftId);
    const auto nmAndTime = [](const MissionMetrics& m) { return QString("%1 NM, %2").arg(m.distanceNm).arg(formatDuration(m.estimatedMinutes)); };

    const int row = m_table->currentRow();
    const QString chosen = row >= 0 && row < m_stops.size() ? m_stops[row].place.field.icao : QString();
    m_stops = m_controller->fuelStops(*mission, m_ground->value());
    m_flight->setText(tl("<b>%1</b> &nbsp; %2 - %3, direct %4").arg(mission->missionCode, from ? from->icao : "----", to ? to->icao : "----", nmAndTime(direct)));
    const EconomySettings& economy = m_controller->data().settings.economy;
    const QSignalBlocker quiet(m_table);
    m_table->setRowCount(static_cast<int>(m_stops.size()));
    int keep = 0;
    for (int i = 0; i < m_stops.size(); ++i) {
        const FuelStop& s = m_stops[i];
        if (s.place.field.icao == chosen) keep = i;
        QStringList cells{s.place.field.icao, s.place.name.isEmpty() ? tl("not in the directory") : s.place.name, nmAndTime(s.first), nmAndTime(s.second),
                          QString("%1 NM").arg(std::lround(s.place.detourNm)), formatDuration(s.totalMinutes), QString("%1 ft").arg(s.place.field.longestPavedFt),
                          QString("%1 + %2").arg(shownWeight(s.first.fuel.totalRequiredLbs)).arg(weightText(s.second.fuel.totalRequiredLbs))};
        if (economy.enabled) cells << (s.fuelPrice ? moneyText(*s.fuelPrice, economy.currency) : QString("--"));
        cells << (s.weather.metarRaw.isEmpty() ? tl("no report") : s.weather.flightCategory) << s.problem;
        for (int column = 0; column < cells.size(); ++column) {
            auto* item = new QTableWidgetItem(cells[column]);
            if (!s.problem.isEmpty()) item->setForeground(ink(QColor("#a80000")));
            item->setToolTip(reportToolTip(s.weather));
            m_table->setItem(i, column, item);
        }
    }
    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
    if (!m_stops.isEmpty()) m_table->selectRow(keep);
    const bool open = mission->status == MissionStatus::Draft || mission->status == MissionStatus::Scheduled;
    m_use->setEnabled(open && !m_stops.isEmpty());

    QStringList notes;
    if (!open) notes << tl("Only a mission that is not briefed yet can be split.");
    if (!own || !from || !to) notes << tl("Choose the aircraft and both airports of the mission first.");
    else if (m_stops.isEmpty()) notes << tl("No airport on the way with a runway that is long enough and both legs in range.");
    else notes << tl("The passengers stay on board. The second leg becomes a mission of its own in the same trip, and both need a route.");
    if (!m_controller->hasRunwayCache()) notes << tl("Only airports of your directory: the runway list has not been downloaded yet (Airports > Download Runways for Every Airport).");
    m_note->setText(notes.join(' '));
}

void FuelStopDialog::accept() {
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_stops.size()) return;
    QString error;
    if (!m_controller->addFuelStop(m_missionId, m_stops[row], m_ground->value(), &error)) {
        QMessageBox::warning(this, tl("Fuel Stop Not Planned"), error);
        return;
    }
    QDialog::accept();
}

} // namespace apron
