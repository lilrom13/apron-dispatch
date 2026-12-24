#include "FlightOffersDialog.h"
#include "UiHelpers.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTableWidget>
#include <QVBoxLayout>

namespace apron {

FlightOffersDialog::FlightOffersDialog(const DispatchController* controller, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_seed(QRandomGenerator::global()->generate()) {
    setWindowTitle(tl("Find a Flight"));
    resize(controller->data().settings.economy.enabled ? 1260 : 1100, 520);
    auto* root = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout();
    m_aircraft = new QComboBox(this);
    m_aircraft->addItem(tl("All aircraft"), QString());
    for (const Aircraft& ac : m_controller->data().aircraft) m_aircraft->addItem(QString("%1  %2").arg(ac.tailNumber, ac.model), ac.id);
    m_longest = new QComboBox(this);
    m_longest->addItem(tl("Any length"), 0);
    for (int hours : {1, 2, 3, 5}) m_longest->addItem(tl("Up to %1 h").arg(hours), hours * 60);
    auto* others = new QPushButton(tl("Other Offers"), this);
    others->setAutoDefault(false);
    bar->addWidget(new QLabel(tl("Aircraft:"), this));
    bar->addWidget(m_aircraft);
    bar->addSpacing(12);
    bar->addWidget(new QLabel(tl("Flight time:"), this));
    bar->addWidget(m_longest);
    bar->addStretch();
    bar->addWidget(others);
    root->addLayout(bar);

    const bool money = m_controller->data().settings.economy.enabled;
    const QString currency = m_controller->data().settings.economy.currency;
    QStringList headers{tl("Customer"), "Type", tl("From"), tl("To"), tl("Departure"), tl("Time"), "Distance", tl("Load"), tl("Aircraft")};
    if (money) headers << tl("Pays (%1)").arg(currency) << tl("Result (%1)").arg(currency);
    m_table = makeRecordTable(this, headers);
    root->addWidget(m_table, 1);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    root->addWidget(m_note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_take = buttons->addButton(tl("Take This Flight..."), QDialogButtonBox::AcceptRole);
    m_take->setToolTip(tl("Opens it as a new mission. Nothing is saved until you save the mission."));
    root->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(others, &QPushButton::clicked, this, [this]() {
        ++m_seed;
        refresh();
    });
    connect(m_aircraft, &QComboBox::currentIndexChanged, this, &FlightOffersDialog::refresh);
    connect(m_longest, &QComboBox::currentIndexChanged, this, &FlightOffersDialog::refresh);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() { m_take->setEnabled(chosen().has_value()); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this]() { accept(); });
    refresh();
}

std::optional<Mission> FlightOffersDialog::chosen() const {
    const QList<QTableWidgetItem*> selected = m_table->selectedItems();
    const int row = selected.isEmpty() ? -1 : selected.first()->row();
    return row >= 0 && row < m_offers.size() ? std::optional<Mission>(m_offers[row].mission) : std::nullopt;
}

void FlightOffersDialog::refresh() {
    OfferRequest wanted;
    wanted.aircraftId = m_aircraft->currentData().toString();
    wanted.maxMinutes = m_longest->currentData().toInt();
    wanted.seed = m_seed;
    wanted.nowUtc = QDateTime::currentDateTimeUtc();
    QString why;
    m_offers = m_controller->flightOffers(wanted, &why);
    m_table->setRowCount(static_cast<int>(m_offers.size()));
    for (int row = 0; row < m_offers.size(); ++row) {
        const FlightOffer& o = m_offers[row];
        const Mission& m = o.mission;
        const Airport *from = m_controller->findAirport(m.departureAirportId), *to = m_controller->findAirport(m.arrivalAirportId);
        const Aircraft* ac = m_controller->findAircraft(m.aircraftId);
        const auto place = [](const Airport* a) { return a ? QString("%1 %2").arg(a->icao, a->city) : QString(); };
        QStringList load;
        if (!m.passengers.isEmpty()) load << QString("%1 PAX").arg(m.passengers.size());
        if (m.payload.hasPayload) load << loadText(m.payload.weightKg);
        QStringList cells{m.title, tl(m.flightType), place(from), place(to), formatUtcDateTime(m.departureDateTimeUtc), formatDuration(o.metrics.estimatedMinutes),
                          QString("%1 NM").arg(o.metrics.distanceNm), load.isEmpty() ? tl("Empty") : load.join(" + "), ac ? ac->tailNumber : QString()};
        if (o.money) cells << moneyText(o.money->income, {}).trimmed() << moneyText(o.money->result(), {}).trimmed();
        for (int column = 0; column < m_table->columnCount(); ++column) {
            auto* item = new QTableWidgetItem(cells.value(column));
            if (!m.operationalNotes.isEmpty()) item->setToolTip(m.operationalNotes);
            m_table->setItem(row, column, item);
        }
    }
    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
    if (!m_offers.isEmpty()) m_table->selectRow(0);
    m_take->setEnabled(!m_offers.isEmpty());
    m_note->setText(why + (m_offers.isEmpty() ? QString() : QString(why.isEmpty() ? "" : " ") +
        tl("Each flight starts where its aircraft is, and goes to an airport of your directory. More airports there give more flights.")));
}

} // namespace apron
