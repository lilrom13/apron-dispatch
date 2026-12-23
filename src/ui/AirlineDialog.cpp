#include "AirlineDialog.h"
#include "app/Theme.h"
#include "printing/Colours.h"

#include <QBuffer>
#include <QColorDialog>
#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace apron {

namespace {
enum CrewColumn { ColName, ColPosition, ColLicence, ColLicenceExpiry, ColMedicalExpiry, ColBase, ColSimbrief, ColNotes, ColCount };
constexpr QSize kLogoPreview(160, 36);
}

AirlineDialog::AirlineDialog(const AppData& data, QWidget* parent) : QDialog(parent), m_initial(data.settings) {
    setWindowTitle("Airline Profile and Crew");
    resize(980, 640);
    auto* root = new QVBoxLayout(this);

    auto* airlineBox = new QGroupBox("Airline", this);
    auto* form = new QFormLayout(airlineBox);
    m_name = new QLineEdit(m_initial.airlineName, airlineBox);
    m_name->setPlaceholderText("Shown in the window and at the top of every briefing");
    m_code = new QLineEdit(m_initial.airlineCode, airlineBox);
    m_code->setPlaceholderText("1 to 4 letters or digits");
    m_code->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z0-9]{1,4}"), m_code));
    m_code->setToolTip("Starts the codes of new missions, for example VA-2612-001");
    m_callsign = new QLineEdit(m_initial.airlineCallsign, airlineBox);
    m_callsign->setPlaceholderText("Radio callsign, e.g. APRON");
    form->addRow("Name *:", m_name);
    form->addRow("Code *:", m_code);
    form->addRow("Callsign:", m_callsign);
    auto* logoRow = new QHBoxLayout();
    m_logoPicture = new QLabel(airlineBox);
    m_logoPicture->setMinimumHeight(kLogoPreview.height());
    auto* chooseLogo = new QPushButton("Choose...", airlineBox);
    chooseLogo->setToolTip("A PNG or JPEG picture, printed at the top of every briefing");
    m_removeLogo = new QPushButton("Remove", airlineBox);
    logoRow->addWidget(m_logoPicture);
    logoRow->addWidget(chooseLogo);
    logoRow->addWidget(m_removeLogo);
    m_colour = new QPushButton(airlineBox);
    m_colour->setToolTip("Of the headings of the briefing and of the bar at the top of the window");
    m_removeColour = new QPushButton("Remove", airlineBox);
    logoRow->addSpacing(24);
    logoRow->addWidget(new QLabel("Colour:", airlineBox));
    logoRow->addWidget(m_colour);
    logoRow->addWidget(m_removeColour);
    logoRow->addStretch();
    form->addRow("Logo:", logoRow);
    setColour(m_initial.airlineColour);
    connect(m_colour, &QPushButton::clicked, this, &AirlineDialog::chooseColour);
    connect(m_removeColour, &QPushButton::clicked, this, [this]() { setColour({}); });
    setLogo(m_initial.airlineLogo);
    connect(chooseLogo, &QPushButton::clicked, this, &AirlineDialog::chooseLogo);
    connect(m_removeLogo, &QPushButton::clicked, this, [this]() { setLogo({}); });
    root->addWidget(airlineBox);

    auto* crewBox = new QGroupBox("Crew", this);
    auto* crewLay = new QVBoxLayout(crewBox);
    m_crew = new QTableWidget(0, ColCount, crewBox);
    m_crew->setHorizontalHeaderLabels({"Name", "Position", "Licence No.", "Licence Until", "Medical Until", "Base (ICAO)", "SimBrief ID", "Notes"});
    m_crew->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_crew->verticalHeader()->setVisible(false);
    m_crew->setColumnWidth(ColName, 190);
    m_crew->setColumnWidth(ColPosition, 120);
    m_crew->setColumnWidth(ColLicence, 130);
    for (int column : {ColLicenceExpiry, ColMedicalExpiry}) {
        m_crew->horizontalHeaderItem(column)->setToolTip("Optional, as yyyy-MM-dd. Flights after this date get an alert.");
    }
    m_crew->horizontalHeader()->setStretchLastSection(true);
    crewLay->addWidget(m_crew);

    auto* bar = new QHBoxLayout();
    auto* btnAdd = new QPushButton("Add Crew Member", crewBox);
    auto* btnRemove = new QPushButton("Remove", crewBox);
    m_defaultCaptain = new QComboBox(crewBox);
    m_defaultCaptain->setEditable(true);
    m_defaultCaptain->setInsertPolicy(QComboBox::NoInsert);
    m_defaultCaptain->setMinimumWidth(220);
    m_defaultCaptain->setToolTip("Put on new missions, and used when a mission has no captain");
    bar->addWidget(btnAdd);
    bar->addWidget(btnRemove);
    bar->addStretch();
    bar->addWidget(new QLabel("Default captain:", crewBox));
    bar->addWidget(m_defaultCaptain);
    crewLay->addLayout(bar);

    auto* limits = new QHBoxLayout();
    const auto addLimit = [&](const QString& label, int value, int most, const QString& tip) {
        auto* spin = new QSpinBox(crewBox);
        spin->setRange(0, most);
        spin->setSuffix(" h");
        spin->setSpecialValueText("No limit");
        spin->setValue(value);
        spin->setToolTip(tip);
        limits->addWidget(new QLabel(label, crewBox));
        limits->addWidget(spin);
        limits->addSpacing(14);
        return spin;
    };
    const CrewLimits& set = m_initial.crewLimits;
    m_maxDuty = addLimit("Longest duty:", set.maxDutyHours, 48, "From an hour before the first flight of a pilot to half an hour after the last one");
    m_minRest = addLimit("Least rest:", set.minRestHours, 48, "Flights with less rest between them count as one duty");
    m_minRest->setSpecialValueText("None");
    m_maxHours = addLimit("Flight time in 28 days:", set.maxFlightHours28Days, 400, "Off-block to on-block, planned and flown");
    limits->addStretch();
    crewLay->addLayout(limits);
    root->addWidget(crewBox, 1);

    auto* planBox = new QGroupBox("Limits of the airline: a flight that breaks one gets an alert", this);
    auto* planRow = new QHBoxLayout(planBox);
    const auto addPlan = [&](const QString& label, auto* spin, const QString& suffix, const QString& tip) {
        spin->setSuffix(suffix);
        spin->setSpecialValueText("Not checked");
        spin->setToolTip(tip);
        planRow->addWidget(new QLabel(label, planBox));
        planRow->addWidget(spin);
        planRow->addSpacing(14);
    };
    const auto whole = [&](int value, int most, int step) {
        auto* spin = new QSpinBox(planBox);
        spin->setRange(0, most);
        spin->setSingleStep(step);
        spin->setValue(value);
        return spin;
    };
    m_turnaround = whole(m_initial.minTurnaroundMin, 240, 5);
    m_minCeiling = whole(m_initial.minimums.ceilingFt, 10000, 100);
    m_maxWind = whole(m_initial.minimums.maxWindKts, 100, 1);
    m_minVisibility = new QDoubleSpinBox(planBox);
    m_minVisibility->setRange(0.0, 10.0);
    m_minVisibility->setSingleStep(0.5);
    m_minVisibility->setDecimals(2);
    m_minVisibility->setValue(m_initial.minimums.visibilitySm);
    addPlan("Time on the ground:", m_turnaround, " min", "The least of an aircraft, from the arrival of a flight to the departure of its next one");
    addPlan("Lowest ceiling:", m_minCeiling, " ft", "At the departure, the arrival and the alternate: in the METAR of now, or in the TAF for later");
    addPlan("Least visibility:", m_minVisibility, " SM", "The same. 1 SM is 1,600 m, 3 SM are 5 km");
    addPlan("Strongest wind:", m_maxWind, " kt", "The same, with the gusts");
    planRow->addStretch();
    root->addWidget(planBox);

    const EconomySettings& money = m_initial.economy;
    m_money = new QGroupBox("Money: income, costs and result of every flight", this);
    m_money->setCheckable(true);
    m_money->setChecked(money.enabled);
    m_money->setToolTip("The charter price and the operating cost of an aircraft are in its own window, the fuel price of an airport in the airport's.");
    auto* moneyRow = new QHBoxLayout(m_money);
    const auto addMoney = [&](const QString& label, QWidget* field, const QString& tip) {
        field->setToolTip(tip);
        moneyRow->addWidget(new QLabel(label, m_money));
        moneyRow->addWidget(field);
        moneyRow->addSpacing(14);
    };
    m_currency = new QLineEdit(money.currency, m_money);
    m_currency->setMaxLength(5);
    m_currency->setMaximumWidth(60);
    m_fuelPrice = new QDoubleSpinBox(m_money);
    m_fuelPrice->setRange(0.0, 1000.0);
    m_fuelPrice->setSingleStep(0.05);
    m_fuelPrice->setValue(money.fuelPricePerGal);
    const auto amount = [&](int value) {
        auto* spin = new QSpinBox(m_money);
        spin->setRange(0, 1000000);
        spin->setSingleStep(10);
        spin->setValue(value);
        return spin;
    };
    m_crewCost = amount(money.crewCostPerHour);
    m_airportFee = amount(money.airportFee);
    addMoney("Currency:", m_currency, "As it is written behind the amounts");
    addMoney("Fuel, a US gallon:", m_fuelPrice, "Where an airport has no price of its own");
    addMoney("Crew, a block hour:", m_crewCost, "All pilots together");
    addMoney("Each landing:", m_airportFee, "Landing and handling fees");
    moneyRow->addStretch();
    root->addWidget(m_money);

    for (const CrewMember& member : data.crew) addCrewRow(member);
    fillCaptains();
    m_defaultCaptain->setEditText(data.defaultCaptain);

    connect(btnAdd, &QPushButton::clicked, this, [this]() {
        addCrewRow({});
        m_crew->setCurrentCell(m_crew->rowCount() - 1, ColName);
        m_crew->editItem(m_crew->currentItem());
    });
    connect(btnRemove, &QPushButton::clicked, this, [this]() {
        if (m_crew->currentRow() >= 0) m_crew->removeRow(m_crew->currentRow());
        fillCaptains();
    });
    connect(m_crew, &QTableWidget::cellChanged, this, &AirlineDialog::fillCaptains);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    for (auto* button : buttons->buttons()) static_cast<QPushButton*>(button)->setAutoDefault(false); // Enter ends a cell edit
    connect(buttons, &QDialogButtonBox::accepted, this, &AirlineDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

void AirlineDialog::addCrewRow(const CrewMember& member) {
    const int row = m_crew->rowCount();
    m_crew->insertRow(row);
    auto* position = new QComboBox(m_crew);
    position->addItems(crewPositions());
    position->setCurrentText(member.position);
    connect(position, &QComboBox::currentIndexChanged, this, &AirlineDialog::fillCaptains);
    m_crew->setCellWidget(row, ColPosition, position);
    m_crew->setItem(row, ColName, new QTableWidgetItem(member.name));
    m_crew->setItem(row, ColLicence, new QTableWidgetItem(member.licence));
    m_crew->setItem(row, ColLicenceExpiry, new QTableWidgetItem(member.licenceExpiry));
    m_crew->setItem(row, ColMedicalExpiry, new QTableWidgetItem(member.medicalExpiry));
    m_crew->setItem(row, ColBase, new QTableWidgetItem(member.baseIcao));
    m_crew->setItem(row, ColSimbrief, new QTableWidgetItem(member.simbriefId));
    m_crew->setItem(row, ColNotes, new QTableWidgetItem(member.notes));
}

void AirlineDialog::fillCaptains() {
    const QString chosen = m_defaultCaptain->currentText();
    m_defaultCaptain->clear();
    for (const CrewMember& member : crew()) {
        if (member.position == "Captain") m_defaultCaptain->addItem(member.name);
    }
    m_defaultCaptain->setEditText(chosen);
}

void AirlineDialog::setLogo(const QString& base64) {
    m_initial.airlineLogo = base64;
    const QImage logo = QImage::fromData(QByteArray::fromBase64(base64.toLatin1()), "PNG");
    m_logoPicture->setPixmap(logo.isNull() ? QPixmap() : QPixmap::fromImage(logo.scaled(kLogoPreview, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    m_logoPicture->setVisible(!logo.isNull());
    m_removeLogo->setEnabled(!base64.isEmpty());
}

void AirlineDialog::setColour(const QString& name) {
    const QColor colour(name);
    m_initial.airlineColour = colour.isValid() ? colour.name() : QString();
    m_colour->setText(colour.isValid() ? colour.name().toUpper() : "Choose...");
    m_colour->setStyleSheet(themed(colour.isValid() ? QString("background:%1; color:%2; padding:3px 12px;").arg(colour.name(), readableOn(colour).name()) : QString()));
    m_removeColour->setEnabled(colour.isValid());
}

void AirlineDialog::chooseColour() {
    const QColor now(m_initial.airlineColour);
    const QColor colour = QColorDialog::getColor(now.isValid() ? now : QColor("#0a246a"), this, "Airline Colour");
    if (colour.isValid()) setColour(colour.name());
}

void AirlineDialog::chooseLogo() {
    const QString path = QFileDialog::getOpenFileName(this, "Choose Airline Logo", QString{}, "Pictures (*.png *.jpg *.jpeg *.bmp)");
    if (path.isEmpty()) return;
    const QString logo = logoFromPicture(QImage(path));
    if (logo.isEmpty()) QMessageBox::warning(this, "Logo Not Read", "This file is not a picture the program can read.");
    else setLogo(logo);
}

QString AirlineDialog::logoFromPicture(const QImage& picture) {
    if (picture.isNull()) return {};
    // Sharp in print and still small: it is kept in the data file, so a backup has it too.
    constexpr QSize kStored(800, 160);
    const bool large = picture.width() > kStored.width() || picture.height() > kStored.height();
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    (large ? picture.scaled(kStored, Qt::KeepAspectRatio, Qt::SmoothTransformation) : picture).save(&buffer, "PNG");
    return QString::fromLatin1(png.toBase64());
}

void AirlineDialog::onAccept() {
    setFocus(); // ends an open cell edit, so its text counts
    if (m_name->text().trimmed().isEmpty() || m_code->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, "Airline Not Complete", "Enter a name and a code for the airline.");
        return;
    }
    for (const CrewMember& member : crew()) {
        for (const QString& date : {member.licenceExpiry, member.medicalExpiry}) {
            if (date.isEmpty() || QDate::fromString(date, Qt::ISODate).isValid()) continue;
            QMessageBox::warning(this, "Date Not Understood",
                                 QString("\"%1\" of %2 is not a date. Write it as year-month-day, for example 2027-06-30.").arg(date, member.name));
            return;
        }
    }
    accept();
}

DispatchSettings AirlineDialog::settings() const {
    DispatchSettings s = m_initial;
    s.airlineName = m_name->text().trimmed();
    s.airlineCode = m_code->text().trimmed().toUpper();
    s.airlineCallsign = m_callsign->text().trimmed().toUpper();
    s.economy = {m_money->isChecked(), m_currency->text().trimmed().toUpper(), m_fuelPrice->value(), m_crewCost->value(), m_airportFee->value()};
    s.crewLimits = {m_maxDuty->value(), m_minRest->value(), m_maxHours->value()};
    s.minTurnaroundMin = m_turnaround->value();
    s.minimums = {m_minCeiling->value(), m_minVisibility->value(), m_maxWind->value()};
    return s;
}

QString AirlineDialog::defaultCaptain() const {
    return m_defaultCaptain->currentText().trimmed();
}

QList<CrewMember> AirlineDialog::crew() const {
    QList<CrewMember> members;
    for (int row = 0; row < m_crew->rowCount(); ++row) {
        const auto text = [this, row](int column) {
            const QTableWidgetItem* item = m_crew->item(row, column);
            return item ? item->text().trimmed() : QString();
        };
        if (text(ColName).isEmpty()) continue;
        const auto* position = qobject_cast<QComboBox*>(m_crew->cellWidget(row, ColPosition));
        members.append({text(ColName), position ? position->currentText() : QString(), text(ColLicence),
                        text(ColLicenceExpiry), text(ColMedicalExpiry), text(ColBase).toUpper(), text(ColSimbrief), text(ColNotes)});
    }
    return members;
}

} // namespace apron
