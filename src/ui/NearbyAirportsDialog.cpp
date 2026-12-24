#include "NearbyAirportsDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/WeatherWords.h"
#include "domain/Language.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace apron {

NearbyAirportsDialog::NearbyAirportsDialog(DispatchController* controller, QWidget* parent) : QDialog(parent), m_controller(controller) {
    setWindowTitle(tl("Nearest Airports"));
    resize(860, 380);
    auto* root = new QVBoxLayout(this);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    root->addWidget(m_note);
    m_table = makeRecordTable(this, {tl("Airport"), tl("Name"), tl("Course", "course"), "Distance", tl("Time"), tl("Longest Runway"), tl("Fuel Left"), tl("Weather")});
    root->addWidget(m_table, 1);
    m_report = new QLabel(this);
    m_report->setTextFormat(Qt::PlainText);
    m_report->setWordWrap(true);
    m_report->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_report->setFont(monoFont(9.0));
    root->addWidget(m_report);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &NearbyAirportsDialog::showReport);

    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &NearbyAirportsDialog::refresh);
    timer->start(5000);
    refresh();
}

void NearbyAirportsDialog::refresh() {
    const int row = m_table->currentRow();
    const QString chosen = row >= 0 && row < m_shown.size() ? m_shown[row].field.icao : QString();
    m_shown = m_controller->airportsAroundAircraft();
    const QSignalBlocker quiet(m_table);
    m_table->setRowCount(static_cast<int>(m_shown.size()));
    int keep = 0;
    for (int i = 0; i < m_shown.size(); ++i) {
        const NearbyAirport& a = m_shown[i];
        if (a.field.icao == chosen) keep = i;
        const QStringList cells{a.field.icao, a.name.isEmpty() ? tl("not in the directory") : a.name,
                                QString("%1° true").arg(std::lround(a.bearingTrueDeg) % 360, 3, 10, QChar('0')), QString("%1 NM").arg(std::lround(a.distanceNm)),
                                a.minutes > 0 ? QString("%1 min").arg(a.minutes) : QString("---"), QString("%1 ft").arg(a.field.longestPavedFt),
                                a.fuelLeftLbs ? weightText(*a.fuelLeftLbs) : QString("---"),
                                a.weather.metarRaw.isEmpty() ? tl("no report") : a.weather.flightCategory};
        for (int column = 0; column < cells.size(); ++column) {
            auto* item = new QTableWidgetItem(cells[column]);
            if (a.fuelLeftLbs && *a.fuelLeftLbs <= 0) item->setForeground(ink(QColor("#a80000")));
            m_table->setItem(i, column, item);
        }
    }
    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
    if (!m_shown.isEmpty()) m_table->selectRow(keep);
    if (!m_controller->isXPlaneConnected()) m_note->setText(tl("Connect X-Plane to see the airports around the aircraft."));
    else if (m_shown.isEmpty()) m_note->setText(tl("No airport with a runway that is long enough within 400 NM."));
    else m_note->setText(tl("Paved runways, long enough for the aircraft of the tracked mission. Time and fuel are to an approach there, without wind."));
    if (!m_controller->hasRunwayCache()) m_note->setText(m_note->text() + tl(" Only airports of your directory: the runway list has not been downloaded yet (Airports > Download Runways for Every Airport)."));
    showReport();
}

void NearbyAirportsDialog::showReport() {
    const int row = m_table->currentRow();
    m_report->setText(row >= 0 && row < m_shown.size() ? (QStringList{m_shown[row].weather.metarRaw} + weatherInWords(m_shown[row].weather.metarRaw)).join('\n') : QString());
}

} // namespace apron
