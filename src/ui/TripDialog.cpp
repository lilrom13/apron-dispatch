#include "TripDialog.h"
#include "UiHelpers.h"
#include "services/XPlaneWeatherReader.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimeZone>
#include <QVBoxLayout>

namespace apron {

TripDialog::TripDialog(const DispatchController* controller, QWidget* parent) : QDialog(parent), m_controller(controller) {
    setWindowTitle(tl("New Trip"));
    resize(860, 560);
    auto* root = new QVBoxLayout(this);

    auto* box = new QGroupBox(tl("Trip", "journey"), this);
    auto* columns = new QHBoxLayout(box);
    auto* left = new QFormLayout();
    auto* right = new QFormLayout();
    columns->addLayout(left, 3);
    columns->addLayout(right, 2);

    m_airports = new QLineEdit(box);
    m_airports->setPlaceholderText("LFPB LFMN LSGG LFPB");
    m_airports->setToolTip(tl("The airports in order, by ICAO code. They have to be in the airport directory."));
    m_title = new QLineEdit(box);
    m_title->setPlaceholderText(tl("Optional, on every leg"));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_departure = new QDateTimeEdit(now.addSecs(3600 - now.time().minute() * 60 - now.time().second()), box);
    m_departure->setTimeZone(QTimeZone::utc());
    m_departure->setDisplayFormat("yyyy-MM-dd HH:mm 'Z'");
    m_departure->setCalendarPopup(true);
    m_turnaround = new QSpinBox(box);
    m_turnaround->setRange(15, 14 * 24 * 60);
    m_turnaround->setSingleStep(15);
    m_turnaround->setSuffix(" min");
    m_turnaround->setValue(kTurnaroundMin);
    m_turnaround->setToolTip(tl("From the arrival of a leg to the departure of the next one. Change single legs afterwards; the later ones can move with them."));
    left->addRow(tl("Airports *:"), m_airports);
    left->addRow(tl("Title:"), m_title);
    left->addRow(tl("First departure:"), m_departure);
    left->addRow(tl("Time on the ground:"), m_turnaround);

    m_aircraft = new QComboBox(box);
    m_aircraft->addItem(tl("Unassigned"), QString());
    for (const Aircraft& ac : m_controller->data().aircraft) m_aircraft->addItem(QString("%1  %2").arg(ac.tailNumber, ac.model), ac.id);
    m_aircraft->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    if (m_aircraft->count() == 2) m_aircraft->setCurrentIndex(1);
    const auto crewBox = [&](const QString& name) {
        auto* combo = new QComboBox(box);
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        for (const CrewMember& c : m_controller->data().crew) {
            if (c.position != "Cabin Crew") combo->addItem(c.name);
        }
        combo->setEditText(name);
        return combo;
    };
    m_captain = crewBox(m_controller->data().defaultCaptain);
    m_firstOfficer = crewBox({});
    m_type = new QComboBox(box);
    addChoices(m_type, flightTypeList());
    right->addRow(tl("Aircraft:"), m_aircraft);
    right->addRow(tl("Captain:"), m_captain);
    right->addRow(tl("First officer:"), m_firstOfficer);
    right->addRow(tl("Type:"), m_type);
    root->addWidget(box);

    m_legs = makeRecordTable(this, {tl("Leg"), tl("From"), tl("To"), tl("Departure"), tl("Arrival"), tl("Time"), "Distance", tl("Alerts")});
    root->addWidget(m_legs, 1);
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    root->addWidget(m_summary);

    m_routes = new QCheckBox(tl("Find a route for each leg"), this);
    m_routes->setToolTip(tl("Along the airways, from X-Plane's navigation data, when the missions are created."));
    const bool hasXPlane = !XPlaneWeatherReader::detectXPlaneFolder(m_controller->data().settings.xplaneFolder).isEmpty();
    m_routes->setChecked(hasXPlane);
    m_routes->setEnabled(hasXPlane);
    root->addWidget(m_routes);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_create = buttons->addButton(tl("Create Missions"), QDialogButtonBox::AcceptRole);
    m_create->setToolTip(tl("Each leg becomes a draft. Add its passengers and weather in the mission form."));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_airports, &QLineEdit::textChanged, this, &TripDialog::refresh);
    connect(m_departure, &QDateTimeEdit::dateTimeChanged, this, &TripDialog::refresh);
    connect(m_turnaround, &QSpinBox::valueChanged, this, &TripDialog::refresh);
    connect(m_aircraft, &QComboBox::currentIndexChanged, this, &TripDialog::refresh);
    connect(m_captain, &QComboBox::editTextChanged, this, &TripDialog::refresh);
    connect(m_firstOfficer, &QComboBox::editTextChanged, this, &TripDialog::refresh);
    refresh();
}

TripRequest TripDialog::request() const {
    TripRequest r;
    static const QRegularExpression separators("[^A-Z0-9]+"); // spaces, commas, dashes or arrows
    r.airports = m_airports->text().toUpper().split(separators, Qt::SkipEmptyParts);
    r.departureUtc = m_departure->dateTime().toUTC();
    r.turnaroundMin = m_turnaround->value();
    r.aircraftId = m_aircraft->currentData().toString();
    r.captain = m_captain->currentText().trimmed();
    r.firstOfficer = m_firstOfficer->currentText().trimmed();
    r.flightType = m_type->currentData().toString();
    r.title = m_title->text().trimmed();
    r.withRoutes = m_routes->isChecked();
    return r;
}

void TripDialog::refresh() {
    TripRequest wanted = request();
    wanted.withRoutes = false; // this is for every letter that is typed
    QString error;
    const QList<Mission> legs = m_controller->planTrip(wanted, &error);
    m_create->setEnabled(!legs.isEmpty());
    m_legs->setRowCount(static_cast<int>(legs.size()));
    QList<TripLeg> trip;
    for (int row = 0; row < legs.size(); ++row) {
        const MissionMetrics met = m_controller->computeMetrics(legs[row]);
        const QString &from = wanted.airports[row], &to = wanted.airports[row + 1];
        QStringList alerts;
        for (const MissionAlert& a : met.alerts) {
            if (a.level == AlertLevel::Danger) alerts << a.title;
        }
        const QDateTime departure = parseUtcDateTime(legs[row].departureDateTimeUtc);
        trip.append({{}, {}, from, to, departure, met.etaUtc});
        const QStringList cells{QString::number(row + 1), from, to, formatUtcDateTime(legs[row].departureDateTimeUtc), formatUtcTimeOnly(met.etaUtc),
                                formatDuration(met.estimatedMinutes), QString("%1 NM").arg(met.distanceNm), alerts.join(", ")};
        for (int column = 0; column < cells.size(); ++column) m_legs->setItem(row, column, new QTableWidgetItem(cells[column]));
    }
    m_legs->resizeColumnsToContents();
    m_legs->horizontalHeader()->setStretchLastSection(true);
    if (!legs.isEmpty()) m_summary->setText(tripSummary(trip) + tl(". Flight times are estimates until each leg has its route and weather."));
    else m_summary->setText(wanted.airports.size() < 2 ? tl("Enter two airports or more.") : error);
}

} // namespace apron
