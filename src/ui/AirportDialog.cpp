#include "AirportDialog.h"
#include "app/Theme.h"
#include "domain/AirportRadio.h"
#include "domain/Daylight.h"
#include "domain/OpeningHours.h"
#include "services/XPlaneAirportParser.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QTimeZone>
#include <QVBoxLayout>

namespace apron {

AirportDialog::AirportDialog(const std::optional<Airport>& initial, QWidget* parent, const QString& xplaneFolder)
    : QDialog(parent), m_api(new AirportsApiClient(this)), m_xplaneFolder(xplaneFolder) {
    setWindowTitle(initial ? tl("Edit Airport - %1").arg(initial->icao) : tl("Add New Airport"));
    setMinimumWidth(620);

    if (initial) m_existingId = initial->id;

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    auto* idGroup = new QGroupBox(tl("Identification && Location"), this);
    auto* idForm = new QFormLayout(idGroup);
    idForm->setSpacing(6);

    auto* codeRow = new QHBoxLayout();
    m_icao = new QLineEdit(this);
    m_icao->setMaxLength(8);
    m_icao->setPlaceholderText("LFPB");
    m_btnLookup = new QPushButton(tl("Lookup ICAO (AirportsAPI)"), this);
    m_iata = new QLineEdit(this);
    m_iata->setMaxLength(3);
    m_iata->setFixedWidth(55);
    m_iata->setPlaceholderText("LBG");
    codeRow->addWidget(m_icao);
    codeRow->addWidget(m_btnLookup);
    codeRow->addSpacing(6);
    codeRow->addWidget(new QLabel(tl("IATA:"), this));
    codeRow->addWidget(m_iata);
    idForm->addRow(tl("ICAO / Code *:"), codeRow);

    m_lookupStatus = new QLabel(this);
    m_lookupStatus->setVisible(false);
    m_lookupStatus->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#0a246a;"));
    idForm->addRow("", m_lookupStatus);

    m_name = new QLineEdit(this);
    m_name->setPlaceholderText("Paris-Le Bourget Airport");
    idForm->addRow(tl("Airport Name *:"), m_name);

    m_airportType = new QComboBox(this);
    m_airportType->addItem("", QString{});
    for (const auto& t : airportTypeList()) m_airportType->addItem(airportTypeLabel(t), t);
    idForm->addRow(tl("Airport Type:"), m_airportType);

    auto* locRow = new QHBoxLayout();
    m_city = new QLineEdit(this);
    m_region = new QLineEdit(this);
    m_region->setPlaceholderText(tl("Region / State"));
    locRow->addWidget(m_city, 1);
    locRow->addSpacing(6);
    locRow->addWidget(new QLabel(tl("Region:"), this));
    locRow->addWidget(m_region, 1);
    idForm->addRow(tl("City *:"), locRow);

    auto* countryRow = new QHBoxLayout();
    m_country = new QLineEdit(this);
    m_countryCode = new QLineEdit(this);
    m_countryCode->setMaxLength(2);
    m_countryCode->setFixedWidth(40);
    m_countryCode->setPlaceholderText("FR");
    m_continent = new QLineEdit(this);
    m_continent->setMaxLength(2);
    m_continent->setFixedWidth(40);
    m_continent->setPlaceholderText("EU");
    countryRow->addWidget(m_country, 1);
    countryRow->addSpacing(6);
    countryRow->addWidget(new QLabel(tl("ISO:"), this));
    countryRow->addWidget(m_countryCode);
    countryRow->addWidget(new QLabel(tl("Cont:"), this));
    countryRow->addWidget(m_continent);
    idForm->addRow(tl("Country *:"), countryRow);

    m_timeZone = new QLineEdit(this);
    QStringList zones;
    for (const QByteArray& id : QTimeZone::availableTimeZoneIds()) zones << QString::fromUtf8(id);
    auto* completer = new QCompleter(zones, m_timeZone);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    m_timeZone->setCompleter(completer);
    idForm->addRow(tl("Time Zone:"), m_timeZone);
    m_openingHours = new QLineEdit(this);
    m_openingHours->setObjectName("openingHours");
    m_openingHours->setPlaceholderText(tl("For example 06:00-23:00"));
    m_openingHours->setToolTip(tl("In local time. A mission that is there at another time gets an alert.\n"
                               "06:00-23:00\nMon-Fri 07:00-20:00, Sat 09:00-12:00 14:00-18:00\nSR-SS (sunrise to sunset)\nH24"));
    idForm->addRow(tl("Open:"), m_openingHours);
    connect(m_countryCode, &QLineEdit::textChanged, this, &AirportDialog::showGuessedZone);
    root->addWidget(idGroup);

    auto* navGroup = new QGroupBox(tl("Navigation && Runway Data"), this);
    auto* navForm = new QFormLayout(navGroup);
    navForm->setSpacing(6);

    m_lat = new QDoubleSpinBox(this);
    m_lat->setRange(-90.0, 90.0);
    m_lat->setDecimals(6);
    m_lat->setSingleStep(0.01);
    navForm->addRow(tl("Latitude (dec) *:"), m_lat);

    m_lon = new QDoubleSpinBox(this);
    m_lon->setRange(-180.0, 180.0);
    m_lon->setDecimals(6);
    m_lon->setSingleStep(0.01);
    connect(m_lon, &QDoubleSpinBox::valueChanged, this, &AirportDialog::showGuessedZone);
    navForm->addRow(tl("Longitude (dec) *:"), m_lon);

    auto* elevRow = new QHBoxLayout();
    m_hasElev = new QCheckBox(tl("Specify"), this);
    m_elev = new QSpinBox(this);
    m_elev->setRange(-1500, 18000);
    m_elev->setSuffix(" ft");
    m_elev->setEnabled(false);
    connect(m_hasElev, &QCheckBox::toggled, m_elev, &QSpinBox::setEnabled);
    elevRow->addWidget(m_hasElev);
    elevRow->addWidget(m_elev, 1);
    navForm->addRow(tl("Field Elevation:"), elevRow);

    auto* rwyRow = new QHBoxLayout();
    m_hasRwy = new QCheckBox(tl("Specify"), this);
    m_rwy = new QSpinBox(this);
    m_rwy->setRange(1000, 20000);
    m_rwy->setSuffix(" ft");
    m_rwy->setValue(8000);
    m_rwy->setEnabled(false);
    connect(m_hasRwy, &QCheckBox::toggled, m_rwy, &QSpinBox::setEnabled);
    rwyRow->addWidget(m_hasRwy);
    rwyRow->addWidget(m_rwy, 1);
    navForm->addRow(tl("Longest Runway:"), rwyRow);
    root->addWidget(navGroup);

    auto* fboGroup = new QGroupBox(tl("Handling && Airfield Remarks"), this);
    auto* fboForm = new QFormLayout(fboGroup);
    m_fbo = new QLineEdit(this);
    m_fbo->setPlaceholderText("Signature Aviation / Jet Aviation...");
    fboForm->addRow(tl("Preferred FBO:"), m_fbo);
    m_fuelPrice = new QDoubleSpinBox(this);
    m_fuelPrice->setRange(0.0, 1000.0);
    m_fuelPrice->setSingleStep(0.05);
    m_fuelPrice->setSuffix(tl(" a US gallon"));
    m_fuelPrice->setSpecialValueText(tl("Usual price of the airline"));
    fboForm->addRow(tl("Fuel Price:"), m_fuelPrice);

    m_notes = new QPlainTextEdit(this);
    m_notes->setMaximumHeight(68);
    fboForm->addRow(tl("Airfield Notes:"), m_notes);
    root->addWidget(fboGroup);

    auto* rwyGroup = new QGroupBox(tl("Runways (headings true; leave a heading empty if unknown)"), this);
    auto* rwyLay = new QVBoxLayout(rwyGroup);
    m_runways = new QTableWidget(0, 8, rwyGroup);
    m_runways->setHorizontalHeaderLabels({tl("End 1"), tl("End 2"), tl("Length (ft)"), tl("Width (ft)"), tl("Surface"),
                                          tl("End 1 Hdg"), tl("End 2 Hdg"), tl("Closed (Y/N)")});
    m_runways->verticalHeader()->setVisible(false);
    m_runways->verticalHeader()->setDefaultSectionSize(22);
    m_runways->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_runways->horizontalHeader()->setStretchLastSection(true);
    m_runways->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_runways->setMinimumHeight(110);
    rwyLay->addWidget(m_runways);
    auto* rwyBtns = new QHBoxLayout();
    auto* btnAddRwy = new QPushButton(tl("+ Add Runway"), rwyGroup);
    auto* btnDelRwy = new QPushButton(tl("Remove Selected"), rwyGroup);
    auto* rwyHint = new QLabel(tl("Left empty, this is filled from OurAirports after saving."), rwyGroup);
    rwyHint->setStyleSheet(themed("color:#444444;"));
    rwyBtns->addWidget(btnAddRwy);
    rwyBtns->addWidget(btnDelRwy);
    rwyBtns->addWidget(rwyHint, 1);
    rwyLay->addLayout(rwyBtns);
    connect(btnAddRwy, &QPushButton::clicked, this, [this]() {
        const int r = m_runways->rowCount();
        m_runways->insertRow(r);
        m_runways->setItem(r, 4, new QTableWidgetItem("ASP"));
        m_runways->setItem(r, 7, new QTableWidgetItem("N"));
    });
    connect(btnDelRwy, &QPushButton::clicked, this, [this]() {
        const int r = m_runways->currentRow();
        if (r >= 0) m_runways->removeRow(r);
    });
    root->addWidget(rwyGroup, 1);

    auto* parkGroup = new QGroupBox(tl("Parking Spots / Ramp Stands (X-Plane apt.dat 1300)"), this);
    auto* parkLay = new QVBoxLayout(parkGroup);
    m_parking = new QTableWidget(0, 6, parkGroup);
    m_parking->setHorizontalHeaderLabels({tl("Stand Name"), "Type", "Latitude", "Longitude", tl("Hdg (T)"), tl("Size")});
    m_parking->verticalHeader()->setVisible(false);
    m_parking->verticalHeader()->setDefaultSectionSize(22);
    m_parking->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_parking->horizontalHeader()->setStretchLastSection(true);
    m_parking->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_parking->setMinimumHeight(110);
    parkLay->addWidget(m_parking);
    auto* parkBtns = new QHBoxLayout();
    auto* btnAddPark = new QPushButton(tl("+ Add Stand"), parkGroup);
    auto* btnDelPark = new QPushButton(tl("Remove Selected"), parkGroup);
    auto* btnImpPark = new QPushButton(tl("Import from X-Plane..."), parkGroup);
    btnImpPark->setStyleSheet(themed("font-weight:bold; color:#0a246a;"));
    parkBtns->addWidget(btnAddPark);
    parkBtns->addWidget(btnDelPark);
    parkBtns->addWidget(btnImpPark);
    parkBtns->addStretch();
    parkLay->addLayout(parkBtns);
    connect(btnAddPark, &QPushButton::clicked, this, [this]() {
        const int r = m_parking->rowCount();
        m_parking->insertRow(r);
        m_parking->setItem(r, 0, new QTableWidgetItem(tl("Stand 1")));
        m_parking->setItem(r, 1, new QTableWidgetItem("tie_down"));
        m_parking->setItem(r, 2, new QTableWidgetItem(QString::number(m_lat->value(), 'f', 6)));
        m_parking->setItem(r, 3, new QTableWidgetItem(QString::number(m_lon->value(), 'f', 6)));
        m_parking->setItem(r, 4, new QTableWidgetItem("0"));
        m_parking->setItem(r, 5, new QTableWidgetItem("B"));
    });
    connect(btnDelPark, &QPushButton::clicked, this, [this]() {
        const int r = m_parking->currentRow();
        if (r >= 0) m_parking->removeRow(r);
    });
    connect(btnImpPark, &QPushButton::clicked, this, [this]() {
        const QString icao = m_icao->text().trimmed().toUpper();
        if (icao.length() < 3) {
            QMessageBox::information(this, tl("X-Plane Parking Import"), tl("Enter an ICAO code first (e.g. LFPB)."));
            return;
        }
        QString err;
        const XPlaneAirport found = loadXPlaneAirports(m_xplaneFolder, {icao}, &err).value(icao);
        const QList<ParkingSpot> spots = found.stands;
        if (!found.frequencies.isEmpty()) m_frequencies = found.frequencies;
        if (!found.landingAids.isEmpty()) m_landingAids = found.landingAids;
        showRadio();
        if (spots.isEmpty()) {
            QMessageBox::warning(this, tl("X-Plane Parking Import"),
                                 err.isEmpty() ? tl("No parking stands found for %1 in X-Plane apt.dat.").arg(icao) : err);
            return;
        }
        m_initialParking = spots;
        populateParkingTable(spots);
        QMessageBox::information(this, tl("X-Plane Parking Import"),
                                 tl("Imported %1 parking stand(s) for %2 from X-Plane.").arg(spots.size()).arg(icao));
    });
    root->addWidget(parkGroup, 1);

    m_radio = new QLabel(this);
    m_radio->setWordWrap(true);
    m_radio->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(m_radio);
    if (initial) {
        m_frequencies = initial->frequencies;
        m_landingAids = initial->landingAids;
        m_notices = initial->notices;
        m_icao->setText(initial->icao);
        m_iata->setText(initial->iata);
        m_name->setText(initial->name);
        m_airportType->setCurrentIndex(m_airportType->findData(initial->airportType));
        m_city->setText(initial->city);
        m_region->setText(initial->regionName);
        m_country->setText(initial->country);
        m_countryCode->setText(initial->countryCode);
        m_continent->setText(initial->continent);
        m_lat->setValue(initial->latitude);
        m_lon->setValue(initial->longitude);
        if (initial->elevationFt.has_value()) {
            m_hasElev->setChecked(true);
            m_elev->setValue(*initial->elevationFt);
        }
        if (initial->longestRunwayFt.has_value()) {
            m_hasRwy->setChecked(true);
            m_rwy->setValue(*initial->longestRunwayFt);
        }
        m_fbo->setText(initial->fboName);
        m_notes->setPlainText(initial->notes);
        m_fuelPrice->setValue(initial->fuelPricePerGal);
        m_timeZone->setText(initial->timeZone);
        m_openingHours->setText(initial->openingHours);
        m_initialRunways = initial->runways;
        for (const Runway& rw : initial->runways) {
            const int r = m_runways->rowCount();
            m_runways->insertRow(r);
            auto set = [&](int c, const QString& t) { m_runways->setItem(r, c, new QTableWidgetItem(t)); };
            set(0, rw.leIdent);
            set(1, rw.heIdent);
            set(2, QString::number(rw.lengthFt));
            set(3, rw.widthFt > 0 ? QString::number(rw.widthFt) : QString());
            set(4, rw.surface);
            set(5, rw.leHeadingTrue >= 0 ? QString::number(rw.leHeadingTrue, 'f', 0) : QString());
            set(6, rw.heHeadingTrue >= 0 ? QString::number(rw.heHeadingTrue, 'f', 0) : QString());
            set(7, rw.closed ? "Y" : "N");
        }
        m_initialParking = initial->parkingSpots;
        populateParkingTable(initial->parkingSpots);
    }
    showRadio();
    showGuessedZone();

    connect(m_btnLookup, &QPushButton::clicked, this, &AirportDialog::onLookupIcao);
    connect(m_api, &AirportsApiClient::airportLookupSucceeded, this, &AirportDialog::onLookupSucceeded);
    connect(m_api, &AirportsApiClient::airportLookupFailed, this, &AirportDialog::onLookupFailed);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &AirportDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

void AirportDialog::onLookupIcao() {
    const QString code = m_icao->text().trimmed().toUpper();
    if (code.isEmpty()) {
        QMessageBox::information(this, tl("AirportsAPI Lookup"), tl("Enter an ICAO or airport code (e.g. LFPB, LSGG, KJFK) first."));
        return;
    }
    m_btnLookup->setEnabled(false);
    m_lookupStatus->setVisible(true);
    m_lookupStatus->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#0a246a;"));
    m_lookupStatus->setText(tl("Querying https://airportsapi.com/api/airports/") + code + " ...");
    m_api->lookupAirportByCode(code);
}

void AirportDialog::onLookupSucceeded(const Airport& apt) {
    m_btnLookup->setEnabled(true);
    m_icao->setText(apt.icao);
    m_iata->setText(apt.iata);
    m_name->setText(apt.name);
    m_airportType->setCurrentIndex(m_airportType->findData(apt.airportType));
    if (m_city->text().trimmed().isEmpty() || !apt.regionName.isEmpty()) {
        m_city->setText(apt.city);
    }
    m_region->setText(apt.regionName);
    m_country->setText(apt.country);
    m_countryCode->setText(apt.countryCode);
    m_continent->setText(apt.continent);
    m_lat->setValue(apt.latitude);
    m_lon->setValue(apt.longitude);
    if (apt.elevationFt.has_value()) {
        m_hasElev->setChecked(true);
        m_elev->setValue(*apt.elevationFt);
    }
    m_lookupStatus->setVisible(true);
    m_lookupStatus->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#005c1c;"));
    m_lookupStatus->setText(
        tl("LOADED FROM AIRPORTSAPI: %1 - %2 [%3 / %4]")
            .arg(apt.icao, apt.country, apt.countryCode, apt.continent));
}

void AirportDialog::onLookupFailed(const QString& error) {
    m_btnLookup->setEnabled(true);
    m_lookupStatus->setVisible(true);
    m_lookupStatus->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#900000;"));
    m_lookupStatus->setText(tl("LOOKUP FAILED: ") + error);
}

QList<Runway> AirportDialog::runwaysFromTable() const {
    auto text = [this](int r, int c) {
        const QTableWidgetItem* it = m_runways->item(r, c);
        return it ? it->text().trimmed() : QString();
    };
    QList<Runway> out;
    for (int r = 0; r < m_runways->rowCount(); ++r) {
        Runway rw;
        rw.leIdent = text(r, 0).toUpper();
        rw.heIdent = text(r, 1).toUpper();
        if (rw.leIdent.isEmpty() && rw.heIdent.isEmpty()) continue;
        // Keep fields the table does not show (lighting, displaced thresholds, elevations).
        for (const Runway& old : m_initialRunways) {
            if (old.leIdent == rw.leIdent && old.heIdent == rw.heIdent) {
                rw = old;
                break;
            }
        }
        rw.lengthFt = text(r, 2).toInt();
        rw.widthFt = text(r, 3).toInt();
        rw.surface = text(r, 4).toUpper();
        bool ok = false;
        const double le = text(r, 5).toDouble(&ok);
        rw.leHeadingTrue = ok ? le : -1.0;
        const double he = text(r, 6).toDouble(&ok);
        rw.heHeadingTrue = ok ? he : -1.0;
        rw.closed = text(r, 7).startsWith('Y', Qt::CaseInsensitive);
        out.append(rw);
    }
    return out;
}

void AirportDialog::populateParkingTable(const QList<ParkingSpot>& spots) {
    m_parking->setRowCount(0);
    for (const ParkingSpot& sp : spots) {
        const int r = m_parking->rowCount();
        m_parking->insertRow(r);
        auto set = [&](int c, const QString& t) { m_parking->setItem(r, c, new QTableWidgetItem(t)); };
        set(0, sp.name);
        set(1, sp.type);
        set(2, QString::number(sp.latitude, 'f', 6));
        set(3, QString::number(sp.longitude, 'f', 6));
        set(4, QString::number(sp.headingTrueDeg, 'f', 1));
        set(5, sp.sizeCode);
    }
}

QList<ParkingSpot> AirportDialog::parkingFromTable() const {
    auto text = [this](int r, int c) {
        const QTableWidgetItem* it = m_parking->item(r, c);
        return it ? it->text().trimmed() : QString();
    };
    QList<ParkingSpot> out;
    for (int r = 0; r < m_parking->rowCount(); ++r) {
        ParkingSpot sp;
        sp.name = text(r, 0);
        if (sp.name.isEmpty()) continue;
        for (const ParkingSpot& old : m_initialParking) {
            if (old.name.compare(sp.name, Qt::CaseInsensitive) == 0) {
                sp = old;
                sp.name = text(r, 0);
                break;
            }
        }
        const QString t = text(r, 1).toLower();
        if (!t.isEmpty()) sp.type = t;
        bool okLat = false, okLon = false, okHdg = false;
        const double lat = text(r, 2).toDouble(&okLat);
        const double lon = text(r, 3).toDouble(&okLon);
        const double hdg = text(r, 4).toDouble(&okHdg);
        if (okLat) sp.latitude = lat;
        if (okLon) sp.longitude = lon;
        if (okHdg) sp.headingTrueDeg = hdg;
        sp.sizeCode = text(r, 5).toUpper();
        out.append(sp);
    }
    return out;
}

void AirportDialog::onAccept() {
    for (const Runway& rw : runwaysFromTable()) {
        if (rw.lengthFt <= 0) {
            QMessageBox::warning(this, tl("Validation Error"),
                                 tl("Runway %1/%2 needs a length in feet.").arg(rw.leIdent, rw.heIdent));
            return;
        }
    }
    const QString icao = m_icao->text().trimmed().toUpper();
    if (icao.length() < 3) {
        QMessageBox::warning(this, tl("Validation Error"), tl("ICAO / Airport code must be at least 3 characters (e.g. LFPB)."));
        return;
    }
    if (m_name->text().trimmed().isEmpty() || m_city->text().trimmed().isEmpty() || m_country->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tl("Validation Error"), tl("Airport name, city, and country are required."));
        return;
    }
    if (const QString zone = m_timeZone->text().trimmed(); !zone.isEmpty() && !QTimeZone(zone.toUtf8()).isValid()) {
        QMessageBox::warning(this, tl("Validation Error"), tl("\"%1\" is no time zone. Choose one from the list that opens while you type, for example a city.").arg(zone));
        return;
    }
    if (const QString hours = m_openingHours->text().trimmed(); !hours.isEmpty() && !parseOpeningHours(hours)) {
        QMessageBox::warning(this, tl("Validation Error"), tl("The opening hours \"%1\" cannot be read. Write them like this:\n\n06:00-23:00\n"
                                                               "Mon-Fri 07:00-20:00, Sat 09:00-12:00\nSR-SS (sunrise to sunset)\nH24").arg(hours));
        return;
    }
    if (m_lat->value() == 0.0 && m_lon->value() == 0.0) {
        QMessageBox::warning(this, tl("Validation Error"), tl("The airport has no position: enter its latitude and longitude, or look it up."));
        return;
    }
    accept();
}

void AirportDialog::showGuessedZone() {
    Airport a;
    a.countryCode = m_countryCode->text();
    a.longitude = m_lon->value();
    const auto zone = localZone(a);
    m_timeZone->setPlaceholderText(!zone ? tl("For example Europe/Paris") : tl("%1, from the country%2")
                                       .arg(QString::fromUtf8(zone->zone.id()), zone->guessed ? tl(" and the longitude: check it") : ""));
}

void AirportDialog::showRadio() {
    Airport a;
    a.frequencies = m_frequencies;
    QStringList lines;
    if (const QString line = radioLine(a); !line.isEmpty()) lines << tl("Radio: ") + line;
    QStringList aids;
    for (const LandingAid& aid : m_landingAids) aids << QString("%1: %2").arg(aid.runway, landingAidText(aid));
    if (!aids.isEmpty()) lines << tl("Landing aids: ") + aids.join("; ");
    m_radio->setText(lines.isEmpty() ? tl("Radio frequencies come with the stands from X-Plane.") : lines.join("\n"));
}

Airport AirportDialog::resultAirport() const {
    Airport a;
    a.id = m_existingId;
    a.icao = m_icao->text().trimmed().toUpper();
    a.iata = m_iata->text().trimmed().toUpper();
    a.name = m_name->text().trimmed();
    a.airportType = m_airportType->currentData().toString();
    a.city = m_city->text().trimmed();
    a.regionName = m_region->text().trimmed();
    a.country = m_country->text().trimmed();
    a.countryCode = m_countryCode->text().trimmed().toUpper();
    a.continent = m_continent->text().trimmed().toUpper();
    a.latitude = m_lat->value();
    a.longitude = m_lon->value();
    if (m_hasElev->isChecked()) a.elevationFt = m_elev->value();
    if (m_hasRwy->isChecked()) a.longestRunwayFt = m_rwy->value();
    a.fboName = m_fbo->text().trimmed();
    a.notes = m_notes->toPlainText().trimmed();
    a.fuelPricePerGal = m_fuelPrice->value();
    a.runways = runwaysFromTable();
    a.parkingSpots = parkingFromTable();
    a.frequencies = m_frequencies;
    a.landingAids = m_landingAids;
    a.notices = m_notices;
    a.timeZone = m_timeZone->text().trimmed();
    a.openingHours = m_openingHours->text().trimmed();
    return a;
}

} // namespace apron
