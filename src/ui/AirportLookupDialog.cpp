#include "AirportLookupDialog.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

AirportLookupDialog::AirportLookupDialog(QWidget* parent)
    : QDialog(parent), m_api(new AirportsApiClient(this)) {
    setWindowTitle(tl("Online Airport Directory Lookup - AirportsAPI (airportsapi.com)"));
    resize(980, 620);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // Search Filter GroupBox
    auto* filterGroup = new QGroupBox(tl("Query Parameters (https://airportsapi.com/api)"), this);
    auto* fg = new QGridLayout(filterGroup);
    fg->setSpacing(6);

    m_continent = new QComboBox(filterGroup);
    m_continent->addItem(tl("All Continents"), QString{});
    m_continent->addItem("Europe (EU)", "EU");
    m_continent->addItem(tl("North America (NA)"), "NA");
    m_continent->addItem(tl("Asia (AS)"), "AS");
    m_continent->addItem(tl("Africa (AF)"), "AF");
    m_continent->addItem(tl("South America (SA)"), "SA");
    m_continent->addItem(tl("Oceania (OC)"), "OC");
    m_continent->addItem(tl("Antarctica (AN)"), "AN");

    m_country = new QComboBox(filterGroup);
    m_country->addItem(tl("Loading countries..."), QString{});
    m_country->setMinimumWidth(220);

    m_type = new QComboBox(filterGroup);
    m_type->addItem(tl("All Types"), QString{});
    for (const auto& t : airportTypeList()) {
        m_type->addItem(airportTypeLabel(t), t);
    }
    m_type->setCurrentIndex(0); // all types: small fields and heliports are found too

    m_code = new QLineEdit(filterGroup);
    m_code->setPlaceholderText(tl("e.g. LFPB, LSGG, KJFK"));
    m_name = new QLineEdit(filterGroup);
    m_name->setPlaceholderText(tl("e.g. Cannes, Geneva, Farnborough"));

    m_btnSearch = new QPushButton(tl("Search AirportsAPI"), filterGroup);
    m_btnSearch->setStyleSheet(themed("font-weight:bold;"));

    fg->addWidget(new QLabel(tl("Continent:"), filterGroup), 0, 0);
    fg->addWidget(m_continent, 0, 1);
    fg->addWidget(new QLabel(tl("Country:"), filterGroup), 0, 2);
    fg->addWidget(m_country, 0, 3);
    fg->addWidget(new QLabel(tl("Airport Type:"), filterGroup), 0, 4);
    fg->addWidget(m_type, 0, 5);

    fg->addWidget(new QLabel(tl("Code (ICAO):"), filterGroup), 1, 0);
    fg->addWidget(m_code, 1, 1);
    fg->addWidget(new QLabel(tl("Airport Name:"), filterGroup), 1, 2);
    fg->addWidget(m_name, 1, 3, 1, 2);
    fg->addWidget(m_btnSearch, 1, 5);
    root->addWidget(filterGroup);

    // Results Table
    m_table = new QTableWidget(0, 10, this);
    m_table->setHorizontalHeaderLabels({
        tl("ICAO / CODE"), "IATA", tl("AIRPORT NAME"), "TYPE", tl("REGION"),
        tl("COUNTRY"), "CC", "LATITUDE", "LONGITUDE", tl("ELEV (FT)")
    });
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(25);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setHighlightSections(false);
    root->addWidget(m_table, 1);

    // Bottom Pagination + Actions
    auto* bottomRow = new QHBoxLayout();
    bottomRow->setSpacing(6);

    m_btnPrev = new QPushButton(tl("< Prev Page"), this);
    m_btnNext = new QPushButton(tl("Next Page >"), this);
    m_btnPrev->setEnabled(false);
    m_btnNext->setEnabled(false);

    m_status = new QLabel(tl("Loading country catalog from airportsapi.com..."), this);
    m_status->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_status->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#000000; padding:3px 7px;"));

    m_btnImport = new QPushButton(tl("Import Selected"), this);
    m_btnImport->setStyleSheet(themed("font-weight:bold;"));
    m_btnImport->setEnabled(false);
    auto* btnClose = new QPushButton(tl("Cancel"), this);

    bottomRow->addWidget(m_btnPrev);
    bottomRow->addWidget(m_btnNext);
    bottomRow->addWidget(m_status, 1);
    bottomRow->addWidget(m_btnImport);
    bottomRow->addWidget(btnClose);
    root->addLayout(bottomRow);

    connect(m_continent, &QComboBox::currentIndexChanged, this, &AirportLookupDialog::onContinentChanged);
    connect(m_btnSearch, &QPushButton::clicked, this, &AirportLookupDialog::onSearchClicked);
    connect(m_code, &QLineEdit::returnPressed, this, &AirportLookupDialog::onSearchClicked);
    connect(m_name, &QLineEdit::returnPressed, this, &AirportLookupDialog::onSearchClicked);
    connect(m_btnPrev, &QPushButton::clicked, this, &AirportLookupDialog::onPrevPage);
    connect(m_btnNext, &QPushButton::clicked, this, &AirportLookupDialog::onNextPage);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &AirportLookupDialog::updateImportButton);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
        if (!selectedAirports().isEmpty()) accept();
    });
    connect(m_btnImport, &QPushButton::clicked, this, &QDialog::accept);
    connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);

    connect(m_api, &AirportsApiClient::countriesLoaded, this, &AirportLookupDialog::onCountriesLoaded);
    connect(m_api, &AirportsApiClient::countriesFailed, this, &AirportLookupDialog::onCountriesFailed);
    connect(m_api, &AirportsApiClient::airportsLoaded, this, &AirportLookupDialog::onAirportsLoaded);
    connect(m_api, &AirportsApiClient::airportsFailed, this, &AirportLookupDialog::onAirportsFailed);

    // Fetch countries on open, then run a first search with the default filters (all types)
    m_api->fetchAllCountries();
}

void AirportLookupDialog::onContinentChanged() {
    const QString cont = m_continent->currentData().toString();
    m_country->clear();
    m_country->addItem(tl("Loading countries..."), QString{});
    m_country->setEnabled(false);
    m_status->setText(tl("Fetching CountryResource list from airportsapi.com..."));
    m_api->fetchAllCountries(cont);
}

void AirportLookupDialog::onCountriesLoaded(const QList<CountryInfo>& countries) {
    m_country->clear();
    m_country->addItem(tl("All Countries (%1)").arg(countries.size()), QString{});
    for (const auto& c : countries) {
        m_country->addItem(QString("%1 [%2 / %3]").arg(c.name, c.code, c.continent), c.code);
    }
    m_country->setEnabled(true);
    m_status->setText(tl("READY - Loaded %1 countries from airportsapi.com. Select filters and click Search.")
                          .arg(countries.size()));

    if (m_results.isEmpty()) {
        runSearch();
    }
}

void AirportLookupDialog::onCountriesFailed(const QString& error) {
    m_country->clear();
    m_country->addItem(tl("All Countries (offline/error)"), QString{});
    m_country->setEnabled(true);
    m_status->setText(tl("COUNTRY LOAD ERROR: ") + error);
}

void AirportLookupDialog::onSearchClicked() {
    runSearch(QString{});
}

void AirportLookupDialog::onPrevPage() {
    if (!m_prevCursor.isEmpty()) runSearch(m_prevCursor);
}

void AirportLookupDialog::onNextPage() {
    if (!m_nextCursor.isEmpty()) runSearch(m_nextCursor);
}

void AirportLookupDialog::runSearch(const QString& cursor) {
    AirportSearchQuery q;
    q.countryCode = m_country->currentData().toString();
    q.codeFilter = m_code->text().trimmed();
    q.nameFilter = m_name->text().trimmed();
    q.typeFilter = m_type->currentData().toString();
    q.cursor = cursor;
    q.pageSize = 50;

    m_btnSearch->setEnabled(false);
    m_btnPrev->setEnabled(false);
    m_btnNext->setEnabled(false);
    m_status->setText(tl("QUERYING https://airportsapi.com/api ..."));
    m_api->searchAirports(q);
}

void AirportLookupDialog::onAirportsLoaded(const AirportSearchPage& page) {
    m_btnSearch->setEnabled(true);
    m_results = page.airports;
    m_nextCursor = page.nextCursor;
    m_prevCursor = page.prevCursor;

    m_btnPrev->setEnabled(!m_prevCursor.isEmpty());
    m_btnNext->setEnabled(!m_nextCursor.isEmpty());

    QFont mono("Courier New", 10);
    mono.setStyleStrategy(QFont::PreferAntialias);
    QFont monoBold("Courier New", 10);
    monoBold.setBold(true);
    monoBold.setStyleStrategy(QFont::PreferAntialias);

    m_table->setRowCount(m_results.size());
    for (int r = 0; r < m_results.size(); ++r) {
        const auto& a = m_results[r];
        auto put = [&](int c, const QString& txt, bool isMono = false, bool bold = false) {
            auto* item = new QTableWidgetItem(txt);
            if (isMono) item->setFont(bold ? monoBold : mono);
            m_table->setItem(r, c, item);
        };

        put(0, a.icao, true, true);
        put(1, a.iata.isEmpty() ? "-" : a.iata, true);
        put(2, a.name);
        put(3, a.airportType.isEmpty() ? "-" : airportTypeLabel(a.airportType), true);
        put(4, a.regionName.isEmpty() ? "-" : a.regionName);
        put(5, a.country.isEmpty() ? "-" : a.country);
        put(6, a.countryCode.isEmpty() ? "-" : a.countryCode, true);
        put(7, formatCoordinate(a.latitude, true), true);
        put(8, formatCoordinate(a.longitude, false), true);
        put(9, a.elevationFt.has_value() ? QString::number(*a.elevationFt) : "-", true);
    }

    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_status->setText(
        tl("FOUND %1 AIRPORTS ON THIS PAGE%2  (Select one or more rows and click Import Selected)")
            .arg(m_results.size())
            .arg(!m_nextCursor.isEmpty() ? tl(" - MORE PAGES AVAILABLE") : ""));
    updateImportButton();
}

void AirportLookupDialog::onAirportsFailed(const QString& error) {
    m_btnSearch->setEnabled(true);
    // The previous page is still shown: keep its paging usable so the user can retry.
    m_btnPrev->setEnabled(!m_prevCursor.isEmpty());
    m_btnNext->setEnabled(!m_nextCursor.isEmpty());
    m_status->setText(tl("API ERROR: ") + error);
}

void AirportLookupDialog::updateImportButton() {
    const int count = selectedAirports().size();
    m_btnImport->setEnabled(count > 0);
    m_btnImport->setText(count > 1 ? tl("Import Selected (%1)").arg(count) : tl("Import Selected"));
}

QList<Airport> AirportLookupDialog::selectedAirports() const {
    QSet<int> rows;
    for (const auto& idx : m_table->selectionModel()->selectedRows()) {
        rows.insert(idx.row());
    }
    QList<int> sortedRows = rows.values();
    std::sort(sortedRows.begin(), sortedRows.end());

    QList<Airport> out;
    for (int r : sortedRows) {
        if (r >= 0 && r < m_results.size()) {
            out.append(m_results[r]);
        }
    }
    return out;
}

} // namespace apron
