#include "DepartureTimesDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace apron {

DepartureTimesDialog::DepartureTimesDialog(const Mission& mission, const Airport* dep, const Airport* arr, WorkOut workOut, QWidget* parent)
    : QDialog(parent), m_mission(mission), m_dep(dep ? std::optional(*dep) : std::nullopt), m_arr(arr ? std::optional(*arr) : std::nullopt),
      m_workOut(std::move(workOut)) {
    setWindowTitle(tl("Compare Departure Times"));
    resize(1040, 560);
    m_range = new QComboBox(this);
    m_range->addItem(tl("6 hours before to 24 hours after"), QPoint(6, 24));
    m_range->addItem(tl("24 hours before to 24 hours after"), QPoint(24, 24));
    m_range->addItem(tl("The next 3 days"), QPoint(0, 72));
    m_step = new QComboBox(this);
    m_step->addItem(tl("every hour"), 60);
    m_step->addItem(tl("every 30 minutes"), 30);
    m_step->addItem(tl("every 15 minutes"), 15);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(QString("<b>%1</b> &nbsp; %2 - %3").arg(mission.missionCode.toHtmlEscaped(), dep ? dep->icao : "----", arr ? arr->icao : "----"), this), 1);
    top->addWidget(m_range);
    top->addWidget(m_step);

    m_table = makeRecordTable(this, {"", tl("DEPARTURE"), tl("LOCAL"), tl("ARRIVAL"), tl("LOCAL"), tl("FORECAST"), tl("ALERTS")});
    m_always = new QLabel(this);
    m_always->setWordWrap(true);
    auto* note = new QLabel(tl("A forecast (TAF) covers 9 to 30 hours. For other times only the opening hours, the light, the aircraft and the crew count, "
                            "and the reported weather is taken as it is now."), this);
    note->setWordWrap(true);
    m_use = new QPushButton(tl("Depart Then"), this);
    m_use->setDefault(true);
    auto* close = new QPushButton(tl("Close"), this);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(note, 1);
    bottom->addWidget(m_use);
    bottom->addWidget(close);
    auto* root = new QVBoxLayout(this);
    root->addLayout(top);
    root->addWidget(m_table, 1);
    root->addWidget(m_always);
    root->addLayout(bottom);

    connect(m_range, &QComboBox::currentIndexChanged, this, &DepartureTimesDialog::refresh);
    connect(m_step, &QComboBox::currentIndexChanged, this, &DepartureTimesDialog::refresh);
    connect(m_table, &QTableWidget::doubleClicked, m_use, &QPushButton::click);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() { m_use->setEnabled(m_table->currentRow() >= 0); });
    connect(m_use, &QPushButton::clicked, this, &QDialog::accept);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    refresh();
}

void DepartureTimesDialog::refresh() {
    const QPoint range = m_range->currentData().toPoint();
    const QDateTime planned = parseUtcDateTime(m_mission.departureDateTimeUtc);
    m_result = compareDepartures(m_mission, m_dep ? &*m_dep : nullptr, m_arr ? &*m_arr : nullptr,
                                 departureTimesAround(planned, range.x(), range.y(), m_step->currentData().toInt()), m_workOut);
    m_table->setRowCount(static_cast<int>(m_result.choices.size()));
    const auto local = [](const LocalTimes& t) { return t.time + (t.night ? (t.time.isEmpty() ? tl("NIGHT") : tl("  NIGHT")) : ""); };
    for (int i = 0; i < m_result.choices.size(); ++i) {
        const DepartureChoice& c = m_result.choices[i];
        QStringList titles, details;
        for (const MissionAlert& a : c.alerts) {
            titles << a.title;
            details << a.title + "\n" + a.detail;
        }
        const QStringList cells{i == m_result.best ? (c.planned ? tl("PLANNED, BEST") : tl("BEST")) : c.planned ? tl("PLANNED", "departure") : "", textLocale().toString(c.etdUtc, "dd MMM HH:mmZ").toUpper(), local(c.departure),
                                c.etaUtc.isValid() ? c.etaUtc.toString("HH:mmZ") : "--", local(c.arrival), c.forecast.join(", "),
                                titles.isEmpty() ? tl("none") : titles.join("; ")};
        for (int column = 0; column < cells.size(); ++column) {
            auto* item = new QTableWidgetItem(cells[column]);
            item->setForeground(ink(QColor(c.dangers > 0 ? "#a80000" : c.warnings > 0 ? "#7a4f00" : "#1b5e20")));
            if (c.planned || i == m_result.best) {
                QFont bold = item->font();
                bold.setBold(true);
                item->setFont(bold);
            }
            item->setToolTip(details.join("\n\n"));
            m_table->setItem(i, column, item);
        }
    }
    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
    if (m_result.best >= 0) {
        m_table->selectRow(m_result.best);
        m_table->scrollToItem(m_table->item(m_result.best, 0), QAbstractItemView::PositionAtCenter);
    }
    m_use->setEnabled(m_result.best >= 0);
    m_always->setText(m_result.always.isEmpty() ? QString() : tl("At every time: ") + m_result.always.join("; ") + ".");
    m_always->setVisible(!m_result.always.isEmpty());
}

QDateTime DepartureTimesDialog::chosenTime() const {
    const int row = m_table->currentRow();
    return row >= 0 && row < m_result.choices.size() ? m_result.choices[row].etdUtc : QDateTime();
}

} // namespace apron
