#include "AirportsTab.h"
#include "RecordTable.h"
#include "UiHelpers.h"
#include "app/AirportTableModel.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QVBoxLayout>

namespace apron {

AirportsTab::AirportsTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    bar->addWidget(new QLabel(tl("Search Local Airports:"), this));

    m_search = new QLineEdit(this);
    m_search->setFixedWidth(230);
    m_search->setPlaceholderText(tl("ICAO, IATA, name, city, country, FBO..."));
    bar->addWidget(m_search);

    m_countLabel = new QLabel(tl("(0 records)"), this);
    m_countLabel->setStyleSheet(themed("color:#444444;"));
    bar->addWidget(m_countLabel);
    bar->addStretch();

    auto* addMenu = new QMenu(this);
    addMenu->addAction(tl("Look Up Online..."), this, &AirportsTab::lookupOnlineRequested);
    addMenu->addAction(tl("Enter by Hand..."), this, &AirportsTab::addAirportRequested);
    auto* runwayMenu = new QMenu(this);
    runwayMenu->addAction(tl("Download for Every Airport..."), this, &AirportsTab::downloadRunwaysRequested);
    runwayMenu->addAction(tl("Load runways.csv from File..."), this, &AirportsTab::importRunwaysFileRequested);
    auto* btnRunways = makeMenuButton(tl("Runways"), runwayMenu, this);
    btnRunways->setToolTip(tl("Runways are added automatically. Use this to refresh every airport from OurAirports "
                           "(replaces hand-edited runways)"));
    auto* btnParking = new QPushButton(tl("Import XP Parking"), this);
    btnParking->setToolTip(tl("Scan X-Plane 12 apt.dat and import parking stands / gates for every airport in this list"));
    connect(btnParking, &QPushButton::clicked, this, &AirportsTab::importXPlaneParkingRequested);
    m_btnEdit = new QPushButton(tl("Edit..."), this);
    m_btnDel = new QPushButton(tl("Delete..."), this);
    m_btnNotices = new QPushButton(tl("Notices..."), this);
    m_btnNotices->setToolTip(tl("NOTAMs of the selected airport: what they close is left out of the planning"));

    bar->addWidget(makeMenuButton(tl("Add Airport"), addMenu, this));
    bar->addWidget(btnRunways);
    bar->addWidget(btnParking);
    bar->addWidget(m_btnEdit);
    bar->addWidget(m_btnNotices);
    bar->addWidget(m_btnDel);
    root->addLayout(bar);

    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_controller->airportModel());
    m_proxy->setFilterRole(AirportTableModel::SearchHaystackRole);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterKeyColumn(0);
    m_proxy->setSortRole(AirportTableModel::SortValueRole);
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setDynamicSortFilter(true);

    m_table = new RecordTable(m_proxy, AirportTableModel::AirportIdRole, AirportTableModel::ColIcao, this);
    root->addWidget(m_table, 1);

    m_refresh = new RefreshWhenShown(this, [this]() {
        m_countLabel->setText(tl("(%1 records)").arg(m_proxy->rowCount()));
        m_table->fitColumns();
        updateButtons();
    });
    connect(m_controller, &DispatchController::dataChanged, m_refresh, &RefreshWhenShown::request);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& text) {
        m_proxy->setFilterFixedString(text.trimmed());
        m_refresh->request();
    });
    connect(m_table, &RecordTable::selectedRecordChanged, this, &AirportsTab::updateButtons);
    connect(m_table, &RecordTable::recordOpened, this, &AirportsTab::editAirportRequested);
    connect(m_btnEdit, &QPushButton::clicked, this, [this]() { emit editAirportRequested(m_table->selectedId()); });
    connect(m_btnNotices, &QPushButton::clicked, this, [this]() { emit noticesRequested(m_table->selectedId()); });
    connect(m_btnDel, &QPushButton::clicked, this, [this]() { emit deleteAirportRequested(m_table->selectedId()); });
    updateButtons();
    m_refresh->request();
}

void AirportsTab::updateButtons() {
    const bool has = !m_table->selectedId().isEmpty();
    m_btnEdit->setEnabled(has);
    m_btnDel->setEnabled(has);
    m_btnNotices->setEnabled(has);
}

} // namespace apron
