#include "AircraftDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "printing/LoadingGraph.h"
#include "domain/AircraftSpec.h"
#include "domain/AviationCalc.h"
#include "domain/Checklist.h"
#include "domain/FuelPlanner.h"
#include "domain/WeightBalance.h"

#include <QDate>
#include <QHeaderView>
#include <QTabWidget>
#include <QTableWidget>
#include <QUuid>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace apron {

AircraftDialog::AircraftDialog(const std::optional<Aircraft>& initial, const QList<PerformanceTables>& tables, QWidget* parent,
                               const BurnHistory& burn)
    : QDialog(parent), m_tables(tables) {
    setWindowTitle(initial && !initial->id.isEmpty()
                       ? QString("Edit Aircraft - %1").arg(initial->tailNumber)
                       : "Add Aircraft");
    setMinimumWidth(640);
    resize(720, 700);

    if (initial) {
        m_existingId = initial->id;
        m_initialMaintenance = initial->maintenance;
        m_defects = initial->defects;
        m_atc = initial->atc;
        m_xplaneFile = initial->xplaneFile;
    }

    auto* outer = new QVBoxLayout(this);
    outer->setSpacing(8);
    auto* tabs = new QTabWidget(this);
    outer->addWidget(tabs, 1);
    auto* generalPage = new QWidget(tabs);
    auto* root = new QVBoxLayout(generalPage);
    root->setSpacing(8);

    auto* topBar = new QHBoxLayout();
    m_fileStatus = new QLabel(this);
    m_fileStatus->setWordWrap(true);
    m_fileStatus->setTextFormat(Qt::RichText);
    topBar->addWidget(m_fileStatus, 1);
    m_btnReset = new QPushButton("Reset to Aircraft File", this);
    m_btnReset->setToolTip("Clears the values entered for this tail (weights, limits, capacity, cruise, category) "
                           "so the aircraft file gives them again. Arms, stations and maintenance are kept.");
    connect(m_btnReset, &QPushButton::clicked, this, &AircraftDialog::resetToAircraftFile);
    topBar->addWidget(m_btnReset);
    root->addLayout(topBar);

    auto* idGroup = new QGroupBox("Aircraft Registration", this);
    auto* idGrid = new QGridLayout(idGroup);
    idGrid->setSpacing(6);

    m_tail = new QLineEdit(this);
    m_tail->setPlaceholderText("F-HVLD");
    m_icaoType = new QLineEdit(this);
    m_icaoType->setMaxLength(8);
    m_icaoType->setPlaceholderText("C25A");
    m_model = new QLineEdit(this);
    m_model->setPlaceholderText("Citation CJ2");
    m_category = new QComboBox(this);
    m_category->addItem(QString(), QString()); // "From file (...)": text set by refreshFileHints()
    for (const QString& c : aircraftCategoryList()) m_category->addItem(c, c);
    m_homeBase = new QLineEdit(this);
    m_homeBase->setMaxLength(4);
    m_homeBase->setPlaceholderText("LFPB");

    idGrid->addWidget(new QLabel("Tail Number *:", this), 0, 0);
    idGrid->addWidget(m_tail, 0, 1);
    idGrid->addWidget(new QLabel("ICAO Type:", this), 0, 2);
    idGrid->addWidget(m_icaoType, 0, 3);

    idGrid->addWidget(new QLabel("Model *:", this), 1, 0);
    idGrid->addWidget(m_model, 1, 1, 1, 3);

    idGrid->addWidget(new QLabel("Category:", this), 2, 0);
    idGrid->addWidget(m_category, 2, 1);
    idGrid->addWidget(new QLabel("Home Base ICAO:", this), 2, 2);
    idGrid->addWidget(m_homeBase, 2, 3);
    root->addWidget(idGroup);

    auto* perfGroup = new QGroupBox("Performance && Limits", this);
    auto* pg = new QGridLayout(perfGroup);
    pg->setSpacing(6);

    // 0 = not set for this tail: the aircraft file (or an estimate) gives the value, shown as the special text.
    const auto mkSpin = [this](int max, const QString& suffix, int step) {
        auto* s = new QSpinBox(this);
        s->setRange(0, max);
        s->setSuffix(suffix);
        s->setSingleStep(step);
        return s;
    };
    m_maxPax = mkSpin(500, " PAX", 1);
    m_maxPayload = mkSpin(shownLoad(50000), " " + loadUnitName(), 10);
    m_cruise = mkSpin(700, " KTAS", 5);
    m_range = mkSpin(12000, " NM", 50);
    m_minRwy = mkSpin(15000, " ft", 50);

    pg->addWidget(new QLabel("Max PAX:", this), 0, 0);
    pg->addWidget(m_maxPax, 0, 1);
    pg->addWidget(new QLabel("Max Payload:", this), 0, 2);
    pg->addWidget(m_maxPayload, 0, 3);

    pg->addWidget(new QLabel("Cruise Speed:", this), 1, 0);
    pg->addWidget(m_cruise, 1, 1);
    pg->addWidget(new QLabel("Max Range:", this), 1, 2);
    pg->addWidget(m_range, 1, 3);

    pg->addWidget(new QLabel("Min Runway:", this), 2, 0);
    pg->addWidget(m_minRwy, 2, 1);
    root->addWidget(perfGroup);

    auto* moneyGroup = new QGroupBox("Money", this);
    auto* mg = new QGridLayout(moneyGroup);
    mg->setSpacing(6);
    m_charterPrice = mkSpin(1000000, " an hour", 100);
    m_charterPrice->setToolTip("What a customer pays for a block hour, unless the mission has a price of its own");
    m_hourlyCost = mkSpin(1000000, " an hour", 50);
    m_hourlyCost->setToolTip("Maintenance, insurance and lease for a block hour, without fuel and crew");
    for (QSpinBox* spin : {m_charterPrice, m_hourlyCost}) spin->setSpecialValueText("Not set");
    mg->addWidget(new QLabel("Charter Price:", this), 0, 0);
    mg->addWidget(m_charterPrice, 0, 1);
    mg->addWidget(new QLabel("Operating Cost:", this), 0, 2);
    mg->addWidget(m_hourlyCost, 0, 3);
    root->addWidget(moneyGroup);

    // Fuel: from the aircraft file only. Without one (or without its climb, cruise and descent tables) the plan
    // uses typical figures for the category, and this says so in red.
    auto* fuelGroup = new QGroupBox("Fuel && Burn", this);
    auto* fl = new QVBoxLayout(fuelGroup);
    m_fuelInfo = new QLabel(fuelGroup);
    m_fuelInfo->setWordWrap(true);
    m_fuelInfo->setTextFormat(Qt::RichText);
    fl->addWidget(m_fuelInfo);
    auto* burnRow = new QHBoxLayout();
    m_burnCorrection = new QSpinBox(fuelGroup);
    m_burnCorrection->setRange(BurnHistory::kLowestPct, BurnHistory::kHighestPct);
    m_burnCorrection->setSuffix(" %");
    m_burnCorrection->setToolTip("For all fuel of this tail but the taxi: 5 % for an aircraft that burns 5 % more than the figures above.\n"
                                 "Flights already flown keep the plan they were flown with.");
    burnRow->addWidget(new QLabel("Burn Correction:", fuelGroup));
    burnRow->addWidget(m_burnCorrection);
    auto* history = new QLabel(fuelGroup);
    history->setWordWrap(true);
    history->setText(burn.enough() ? describeBurn(burn)
                                   : QString("After %1 recorded flights, this says what the aircraft really burns (%2 so far).")
                                         .arg(BurnHistory::kFewest).arg(burn.flights.size()));
    QStringList flown;
    for (const BurnSample& s : burn.flights) {
        flown << QString("%1: planned %2 lb, burned %3 lb, %4").arg(s.missionCode).arg(s.plannedLbs).arg(s.burnedLbs).arg(signedPercent(s.correctionPct));
    }
    history->setToolTip(flown.join('\n'));
    burnRow->addWidget(history, 1);
    if (burn.enough()) {
        auto* use = new QPushButton("Use " + signedPercent(burn.measuredPct), fuelGroup);
        connect(use, &QPushButton::clicked, this, [this, burn]() { m_burnCorrection->setValue(burn.measuredPct); });
        burnRow->addWidget(use);
    }
    fl->addLayout(burnRow);
    root->addWidget(fuelGroup);

    auto* noteGroup = new QGroupBox("Remarks / Flight Planning Notes", this);
    auto* noteLay = new QVBoxLayout(noteGroup);
    m_notes = new QPlainTextEdit(this);
    m_notes->setMinimumHeight(60);
    noteLay->addWidget(m_notes);
    root->addWidget(noteGroup, 1);

    tabs->addTab(generalPage, "General && Fuel");
    tabs->addTab(buildWeightBalancePage(), "Weight && Balance");
    tabs->addTab(buildLimitsMaintenancePage(), "Limits && Maintenance");
    tabs->addTab(buildChecklistPage(), "Checklists");
    tabs->addTab(buildEmergencyPage(), "Emergency");

    if (initial) {
        applyAircraftToFields(*initial);
    }
    for (QLineEdit* e : {m_icaoType, m_model}) connect(e, &QLineEdit::textChanged, this, &AircraftDialog::refreshFileHints);
    connect(m_category, &QComboBox::currentIndexChanged, this, &AircraftDialog::refreshFileHints);
    for (QSpinBox* spin : overridableSpins()) {
        connect(spin, &QSpinBox::valueChanged, this, &AircraftDialog::refreshFileHints);
    }
    refreshFileHints();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &AircraftDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    outer->addWidget(buttons);
}

namespace {
QTableWidget* makeEditTable(QWidget* parent, const QStringList& headers) {
    auto* t = new QTableWidget(0, headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(24);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setAlternatingRowColors(true);
    return t;
}

void setCell(QTableWidget* t, int row, int col, const QString& text) {
    t->setItem(row, col, new QTableWidgetItem(text));
}

QString cellText(const QTableWidget* t, int row, int col) {
    const QTableWidgetItem* it = t->item(row, col);
    return it ? it->text().trimmed() : QString();
}

QString num(double v, int decimals = 1) {
    return v == 0.0 ? QString() : QString::number(v, 'f', decimals);
}

QHBoxLayout* addRemoveRow(QWidget* parent, QTableWidget* table, const std::function<void()>& onAdd) {
    auto* row = new QHBoxLayout();
    auto* add = new QPushButton("+ Add Row", parent);
    auto* del = new QPushButton("Remove Selected", parent);
    QObject::connect(add, &QPushButton::clicked, parent, [onAdd]() { onAdd(); });
    QObject::connect(del, &QPushButton::clicked, parent, [table]() {
        const int r = table->currentRow();
        if (r >= 0) table->removeRow(r);
    });
    row->addWidget(add);
    row->addWidget(del);
    row->addStretch();
    return row;
}
} // namespace

QWidget* AircraftDialog::buildWeightBalancePage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* note = new QLabel("Weights in lb, arms in inches aft of datum. A weight left at 0 comes from the aircraft "
                            "file. Leave arms at 0 to check weights only.", page);
    note->setWordWrap(true);
    root->addWidget(note);

    auto* wBox = new QGroupBox("Weights && Limits", page);
    auto* g = new QGridLayout(wBox);
    auto mkW = [&](QWidget* p) {
        auto* s = new QSpinBox(p);
        s->setRange(0, 1000000);
        s->setSingleStep(10);
        s->setSuffix(" lb");
        s->setSpecialValueText("not set");
        return s;
    };
    auto mkArm = [&](QWidget* p) {
        auto* s = new QDoubleSpinBox(p);
        s->setRange(0.0, 2000.0);
        s->setDecimals(1);
        s->setSuffix(" in");
        s->setSpecialValueText("not set");
        return s;
    };
    m_bow = mkW(wBox);
    m_bowArm = mkArm(wBox);
    m_maxRamp = mkW(wBox);
    m_mtow = mkW(wBox);
    m_mlw = mkW(wBox);
    m_mzfw = mkW(wBox);
    m_fuelArm = mkArm(wBox);
    g->addWidget(new QLabel("Basic Operating Wt (incl. crew):", wBox), 0, 0);
    g->addWidget(m_bow, 0, 1);
    g->addWidget(new QLabel("BOW Arm:", wBox), 0, 2);
    g->addWidget(m_bowArm, 0, 3);
    g->addWidget(new QLabel("Max Ramp Weight:", wBox), 1, 0);
    g->addWidget(m_maxRamp, 1, 1);
    g->addWidget(new QLabel("Max Takeoff Weight:", wBox), 1, 2);
    g->addWidget(m_mtow, 1, 3);
    g->addWidget(new QLabel("Max Landing Weight:", wBox), 2, 0);
    g->addWidget(m_mlw, 2, 1);
    g->addWidget(new QLabel("Max Zero Fuel Weight:", wBox), 2, 2);
    g->addWidget(m_mzfw, 2, 3);
    g->addWidget(new QLabel("Fuel Arm:", wBox), 3, 0);
    g->addWidget(m_fuelArm, 3, 1);
    m_fromSim = new QPushButton("From X-Plane", wBox);
    m_fromSim->setToolTip("BOW and MTOW of the aircraft that is loaded in X-Plane");
    connect(m_fromSim, &QPushButton::clicked, this, &AircraftDialog::takeFromSim);
    m_simNote = new QLabel(wBox);
    m_simNote->setWordWrap(true);
    m_simNote->setStyleSheet(themed("color:#444444;"));
    g->addWidget(m_fromSim, 3, 3);
    g->addWidget(m_simNote, 4, 0, 1, 4);
    m_fromSim->hide(); // until X-Plane says something
    m_simNote->hide();
    root->addWidget(wBox);

    auto* sBox = new QGroupBox("Loading Stations (passengers fill Pax rows in order; baggage/cargo fill their compartments)", page);
    auto* sl = new QVBoxLayout(sBox);
    m_stations = makeEditTable(sBox, {"Name", "Kind (Pax/Baggage/Cargo)", "Arm (in)", "Max (lb)", "Seats"});
    m_stations->setMinimumHeight(120);
    sl->addWidget(m_stations);
    sl->addLayout(addRemoveRow(sBox, m_stations, [this]() {
        const int r = m_stations->rowCount();
        m_stations->insertRow(r);
        setCell(m_stations, r, 0, QString("Station %1").arg(r + 1));
        setCell(m_stations, r, 1, "Pax");
    }));
    root->addWidget(sBox, 1);

    auto* eBox = new QGroupBox("CG Envelope (forward / aft limit at each gross weight)", page);
    auto* el = new QVBoxLayout(eBox);
    m_envelope = makeEditTable(eBox, {"Gross Weight (lb)", "Fwd Limit (in)", "Aft Limit (in)"});
    m_envelope->setMinimumHeight(100);
    auto* limitsRow = new QHBoxLayout();
    limitsRow->addWidget(m_envelope, 1);
    m_envelopeGraph = new QLabel(eBox);
    m_envelopeGraph->setAlignment(Qt::AlignCenter);
    m_envelopeGraph->setMinimumWidth(360);
    limitsRow->addWidget(m_envelopeGraph);
    el->addLayout(limitsRow);
    el->addLayout(addRemoveRow(eBox, m_envelope, [this]() { m_envelope->insertRow(m_envelope->rowCount()); }));
    connect(m_envelope->model(), &QAbstractItemModel::dataChanged, this, &AircraftDialog::showEnvelope);
    connect(m_envelope->model(), &QAbstractItemModel::rowsRemoved, this, &AircraftDialog::showEnvelope);
    for (QSpinBox* limit : {m_mtow, m_mlw, m_mzfw}) connect(limit, &QSpinBox::valueChanged, this, &AircraftDialog::showEnvelope);
    showEnvelope();
    root->addWidget(eBox, 1);
    return page;
}

QWidget* AircraftDialog::buildLimitsMaintenancePage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);

    auto* limBox = new QGroupBox("Wind Limits", page);
    auto* lf = new QFormLayout(limBox);
    m_maxXwind = new QSpinBox(limBox);
    m_maxXwind->setRange(0, 60);
    m_maxXwind->setSuffix(" kt");
    m_maxTwind = new QSpinBox(limBox);
    m_maxTwind->setRange(0, 30);
    m_maxTwind->setSuffix(" kt");
    lf->addRow("Max Demonstrated Crosswind:", m_maxXwind);
    lf->addRow("Max Tailwind:", m_maxTwind);
    root->addWidget(limBox);

    auto* afBox = new QGroupBox("Airframe Totals Before Tracking", page);
    auto* af = new QFormLayout(afBox);
    m_baseHours = new QDoubleSpinBox(afBox);
    m_baseHours->setRange(0.0, 200000.0);
    m_baseHours->setDecimals(1);
    m_baseHours->setSuffix(" h");
    m_baseCycles = new QSpinBox(afBox);
    m_baseCycles->setRange(0, 1000000);
    af->addRow("Airframe Hours:", m_baseHours);
    af->addRow("Cycles (landings):", m_baseCycles);
    auto* afNote = new QLabel("Completed flights with post-flight records are added on top of these values.", afBox);
    afNote->setWordWrap(true);
    af->addRow(afNote);
    root->addWidget(afBox);

    auto* mBox = new QGroupBox("Maintenance Items (leave an interval empty when it does not apply)", page);
    auto* ml = new QVBoxLayout(mBox);
    m_maintTable = makeEditTable(mBox, {"Item", "Every (h)", "Every (cyc)", "Every (days)",
                                        "Last Done (h)", "Last Done (cyc)", "Last Done (yyyy-MM-dd)", "Notes"});
    m_maintTable->setMinimumHeight(160);
    ml->addWidget(m_maintTable);
    ml->addLayout(addRemoveRow(mBox, m_maintTable, [this]() {
        const int r = m_maintTable->rowCount();
        m_maintTable->insertRow(r);
        setCell(m_maintTable, r, 0, "New inspection");
        setCell(m_maintTable, r, 6, QDate::currentDate().toString(Qt::ISODate));
    }));
    root->addWidget(mBox, 1);
    return page;
}

QWidget* AircraftDialog::buildChecklistPage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    auto* how = new QLabel("For the Checklists page of the iPad view. One item in a line, its answer after three dots: "
                           "<b>Parking brake ... SET</b>. A line that starts with <b>#</b> begins a new list. Left empty, the checklists of "
                           "another aircraft of this type are used, else standard ones.", page);
    how->setWordWrap(true);
    root->addWidget(how);
    m_checklists = new QPlainTextEdit(page);
    m_checklists->setFont(monoFont(10));
    m_checklists->setPlaceholderText("# Before start\nParking brake ... SET\nFuel on board ... {FUEL}");
    root->addWidget(m_checklists, 1);
    auto* figures = new QLabel("Filled in from the mission: " + checklistFigures().join("  "), page);
    figures->setWordWrap(true);
    figures->setTextFormat(Qt::PlainText);
    figures->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(figures);

    auto* bar = new QHBoxLayout();
    auto* standard = new QPushButton("Start from Standard Checklists", page);
    auto* count = new QLabel(page);
    bar->addWidget(standard);
    bar->addWidget(count, 1, Qt::AlignRight);
    root->addLayout(bar);
    connect(standard, &QPushButton::clicked, this, [this]() { m_checklists->setPlainText(standardChecklists()); });
    const auto changed = [this, standard, count]() {
        const QString text = m_checklists->toPlainText();
        qsizetype items = 0;
        const QList<Checklist> lists = parseChecklists(text);
        for (const Checklist& list : lists) items += list.items.size();
        count->setText(lists.isEmpty() ? QString() : QString("%1 lists, %2 items").arg(lists.size()).arg(items));
        standard->setEnabled(text.trimmed().isEmpty()); // never over what was written
    };
    connect(m_checklists, &QPlainTextEdit::textChanged, this, changed);
    changed();
    return page;
}

QWidget* AircraftDialog::buildEmergencyPage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    auto* how = new QLabel("Emergency procedures for the Checklists page of the iPad view, behind its <b>Emergency</b> button. Written like the "
                           "checklists, with one <b>#</b> list per emergency. Left empty, those of the aircraft file are used, else those of another aircraft of this type. "
                           "There are no standard ones: take them from the manual of the aircraft.", page);
    how->setWordWrap(true);
    root->addWidget(how);
    m_emergencies = new QPlainTextEdit(page);
    m_emergencies->setFont(monoFont(10));
    m_emergencies->setPlaceholderText("# Name of the emergency\nFirst action ... ANSWER\nSecond action ... ANSWER");
    root->addWidget(m_emergencies, 1);
    return page;
}

const PerformanceTables* AircraftDialog::matchingTables() const {
    Aircraft typed;
    typed.icaoType = m_icaoType->text();
    typed.model = m_model->text();
    return findPerformanceTables(m_tables, &typed);
}

QList<QSpinBox*> AircraftDialog::overridableSpins() const {
    return {m_maxPax, m_maxPayload, m_cruise, m_range, m_minRwy, m_bow, m_maxRamp, m_mtow, m_mlw, m_mzfw,
            m_maxXwind, m_maxTwind};
}

void AircraftDialog::refreshFileHints() {
    const PerformanceTables* t = matchingTables();
    Aircraft typed;
    typed.icaoType = m_icaoType->text().trimmed();
    typed.model = m_model->text().trimmed();
    typed.category = m_category->currentData().toString(); // a chosen category changes the estimates
    const ResolvedAircraft file = resolveAircraft(typed, t); // every figure of typed is 0: the file's, else estimates
    const Aircraft& f = file.aircraft;
    const AircraftSources& s = file.sources;
    const QLocale loc(QLocale::English);

    if (t) {
        const QString how = !typed.icaoType.isEmpty() && t->icaoTypes.contains(typed.icaoType, Qt::CaseInsensitive)
                                ? QString("matched by ICAO type %1").arg(typed.icaoType.toUpper())
                                : QString("matched by model name");
        m_fileStatus->setText(themed("<b>Aircraft file:</b> %1 <span style='color:#555'>(%2, %3)</span>")
                                  .arg(t->name.toHtmlEscaped(), t->fileName.toHtmlEscaped(), how));
    } else {
        m_fileStatus->setText("<b>Aircraft file:</b> none for this type. Values left at 0 are estimates for the "
                              "category: enter them here, or add an aircraft file for the type.");
    }
    m_btnReset->setEnabled(t != nullptr);

    // The text shown at 0, and a mark on a value of the tail that differs from the file.
    const auto hint = [&](QSpinBox* spin, int fileValue, ValueSource source, const QString& unit,
                          const QString& ifNone = "not set") {
        QString text;
        if (source == ValueSource::File) text = QString("From file: %1%2").arg(loc.toString(fileValue), unit);
        else if (source == ValueSource::Estimate) text = QString("Estimate: %1%2").arg(loc.toString(fileValue), unit);
        else text = ifNone;
        spin->setSpecialValueText(text);
        const bool differs = source == ValueSource::File && spin->value() != 0 && spin->value() != fileValue;
        spin->setStyleSheet(themed(differs ? "QSpinBox { font-weight: bold; color: #8a4b00; }" : QString()));
        spin->setToolTip(differs ? QString("Entered for this tail: differs from the aircraft file (%1%2). "
                                           "Set 0 to use the file.").arg(loc.toString(fileValue), unit)
                                 : QString());
    };
    hint(m_maxPax, f.maxPassengers, s.maxPassengers, " PAX");
    hint(m_maxPayload, shownLoad(f.maxPayloadKg), s.maxPayloadKg, " " + loadUnitName());
    hint(m_cruise, f.cruiseSpeedKts, s.cruiseSpeedKts, " KTAS");
    hint(m_range, f.maxRangeNm, s.maxRangeNm, " NM");
    hint(m_minRwy, f.minRunwayFt, s.minRunwayFt, " ft");
    hint(m_bow, f.wb.bowLbs, s.bowLbs, " lb");
    hint(m_maxRamp, f.wb.maxRampLbs, s.maxRampLbs, " lb");
    hint(m_mtow, f.wb.mtowLbs, s.mtowLbs, " lb");
    hint(m_mlw, f.wb.mlwLbs, s.mlwLbs, " lb");
    hint(m_mzfw, f.wb.mzfwLbs, s.mzfwLbs, " lb");
    hint(m_maxXwind, f.limits.maxCrosswindKts, s.maxCrosswindKts, " kt",
         QString("default (%1 kt)").arg(kDefaultMaxCrosswindKts));
    hint(m_maxTwind, f.limits.maxTailwindKts, s.maxTailwindKts, " kt",
         QString("default (%1 kt)").arg(kDefaultMaxTailwindKts));

    const QString category = f.category.isEmpty() ? QString("aircraft") : f.category;
    const CategoryFuel est = categoryFuel(f.category);
    const QString red = themed("<span style='color:#c00000; font-weight:bold'>%1</span>");
    if (t) {
        QString text = QString("From the aircraft file: usable %1 lb, taxi %2 lb, contingency %3 %, alternate %4 KTAS "
                               "at %5 lb/h, %6.")
                           .arg(loc.toString(t->usableFuelLbs), loc.toString(t->taxiFuelLbs))
                           .arg(t->contingencyPercent, 0, 'f', 0)
                           .arg(loc.toString(static_cast<int>(t->alternateKtas)),
                                loc.toString(static_cast<int>(t->alternateFuelFlowLph)),
                                t->avgas() ? QString("avgas") : QString("Jet A-1"));
        if (t->hasProfile()) text += " Trip fuel and the 45 min reserve come from its climb, cruise and descent tables.";
        else text += "<br>" + red.arg(QString("The aircraft file has no climb, cruise and descent tables: trip fuel and "
                                              "reserve are estimates for a %1 (%2 lb/h).")
                                          .arg(category.toHtmlEscaped(), loc.toString(static_cast<int>(est.burnLph))));
        m_fuelInfo->setText(text);
    } else {
        m_fuelInfo->setText(red.arg(QString("No aircraft file: fuel is an estimate for a %1 (burn %2 lb/h, usable %3 lb, "
                                            "taxi %4 lb, Jet A-1). Add an aircraft file for real figures.")
                                        .arg(category.toHtmlEscaped(), loc.toString(static_cast<int>(est.burnLph)),
                                             loc.toString(est.usableLbs), loc.toString(est.taxiLbs))));
    }

    const ResolvedAircraft fromFile = aircraftFileDefaults(typed, t);
    m_category->setItemText(0, fromFile.sources.category == ValueSource::File
                                   ? QString("From file (%1)").arg(fromFile.aircraft.category)
                                   : QString("Not set"));
}

void AircraftDialog::resetToAircraftFile() {
    for (QSpinBox* spin : overridableSpins()) spin->setValue(0);
    m_category->setCurrentIndex(0);
    refreshFileHints();
}

void AircraftDialog::setSimAircraft(const SimAircraft& sim) {
    m_sim = sim;
    m_fromSim->setVisible(sim.emptyLbs > 0);
}

void AircraftDialog::takeFromSim() {
    const QString type = m_icaoType->text().trimmed().toUpper();
    m_simNote->show();
    if (!m_sim.type.isEmpty() && !type.isEmpty() && m_sim.type != type) {
        m_simNote->setText(QString("X-Plane has a %1 loaded, this aircraft is a %2: nothing was changed.").arg(m_sim.type, type));
        return;
    }
    const int pilot = kgToLbs(kStandardPaxWeightKg);
    m_bow->setValue(m_sim.emptyLbs + pilot);
    if (m_sim.maxLbs > 0) m_mtow->setValue(m_sim.maxLbs);
    m_simNote->setText(QString("BOW is %1 lb, empty in X-Plane, and %2 lb for one pilot. Add a second pilot, bags and catering if you carry them.")
                           .arg(m_sim.emptyLbs).arg(pilot));
}

// The entered limits as a picture: a typing mistake shows at once
void AircraftDialog::showEnvelope() {
    WeightBalanceResult limits;
    limits.spec = weightSpecFromFields();
    const double sharp = devicePixelRatioF();
    QPixmap picture = QPixmap::fromImage(loadingGraph(limits, QSize(360, 170), sharp));
    picture.setDevicePixelRatio(sharp);
    if (picture.isNull()) m_envelopeGraph->setText("Two limits or more show the graph.");
    else m_envelopeGraph->setPixmap(picture);
}

WeightBalanceSpec AircraftDialog::weightSpecFromFields() const {
    WeightBalanceSpec w;
    w.bowLbs = m_bow->value();
    w.bowArmIn = m_bowArm->value();
    w.maxRampLbs = m_maxRamp->value();
    w.mtowLbs = m_mtow->value();
    w.mlwLbs = m_mlw->value();
    w.mzfwLbs = m_mzfw->value();
    w.fuelArmIn = m_fuelArm->value();
    for (int r = 0; r < m_stations->rowCount(); ++r) {
        LoadStation st;
        st.name = cellText(m_stations, r, 0);
        if (st.name.isEmpty()) continue;
        const QString kind = cellText(m_stations, r, 1).toLower();
        st.kind = kind.startsWith("bag") ? "Baggage" : (kind.startsWith("car") ? "Cargo" : "Pax");
        st.armIn = cellText(m_stations, r, 2).toDouble();
        st.maxLbs = cellText(m_stations, r, 3).toInt();
        st.seats = st.kind == "Pax" ? std::max(0, cellText(m_stations, r, 4).toInt()) : 0;
        w.stations.append(st);
    }
    for (int r = 0; r < m_envelope->rowCount(); ++r) {
        CgLimitPoint pt;
        pt.weightLbs = cellText(m_envelope, r, 0).toInt();
        pt.fwdArmIn = cellText(m_envelope, r, 1).toDouble();
        pt.aftArmIn = cellText(m_envelope, r, 2).toDouble();
        if (pt.weightLbs > 0 && pt.aftArmIn > pt.fwdArmIn) w.envelope.append(pt);
    }
    std::sort(w.envelope.begin(), w.envelope.end(),
              [](const CgLimitPoint& a, const CgLimitPoint& b) { return a.weightLbs < b.weightLbs; });
    return w;
}

QList<MaintenanceItem> AircraftDialog::maintenanceFromTable() const {
    QList<MaintenanceItem> items;
    for (int r = 0; r < m_maintTable->rowCount(); ++r) {
        MaintenanceItem it;
        const QTableWidgetItem* nameItem = m_maintTable->item(r, 0);
        it.id = nameItem ? nameItem->data(Qt::UserRole).toString() : QString();
        if (it.id.isEmpty()) it.id = "mx-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        it.name = cellText(m_maintTable, r, 0);
        if (it.name.isEmpty()) continue;
        it.intervalHours = cellText(m_maintTable, r, 1).toDouble();
        it.intervalCycles = cellText(m_maintTable, r, 2).toInt();
        it.intervalDays = cellText(m_maintTable, r, 3).toInt();
        it.lastDoneHours = cellText(m_maintTable, r, 4).toDouble();
        it.lastDoneCycles = cellText(m_maintTable, r, 5).toInt();
        it.lastDoneDate = cellText(m_maintTable, r, 6);
        it.notes = cellText(m_maintTable, r, 7);
        items.append(it);
    }
    return items;
}

void AircraftDialog::applyAircraftToFields(const Aircraft& ac) {
    if (!ac.tailNumber.isEmpty()) m_tail->setText(ac.tailNumber);
    m_icaoType->setText(ac.icaoType);
    m_model->setText(ac.model);
    m_category->setCurrentIndex(std::max(0, m_category->findData(ac.category)));
    if (!ac.homeBaseIcao.isEmpty()) m_homeBase->setText(ac.homeBaseIcao);
    m_maxPax->setValue(ac.maxPassengers);
    m_burnCorrection->setValue(ac.burnCorrectionPct);
    m_charterPrice->setValue(ac.charterPricePerHour);
    m_hourlyCost->setValue(ac.costPerHour);
    m_checklists->setPlainText(ac.checklists);
    m_emergencies->setPlainText(ac.emergencyChecklists);
    m_payloadBeforeKg = ac.maxPayloadKg;
    m_maxPayload->setValue(shownLoad(ac.maxPayloadKg));
    m_cruise->setValue(ac.cruiseSpeedKts);
    m_range->setValue(ac.maxRangeNm);
    m_minRwy->setValue(ac.minRunwayFt);

    m_notes->setPlainText(ac.notes);

    // Weight & balance, limits and maintenance
    {
        m_bow->setValue(ac.wb.bowLbs);
        m_bowArm->setValue(ac.wb.bowArmIn);
        m_maxRamp->setValue(ac.wb.maxRampLbs);
        m_mtow->setValue(ac.wb.mtowLbs);
        m_mlw->setValue(ac.wb.mlwLbs);
        m_mzfw->setValue(ac.wb.mzfwLbs);
        m_fuelArm->setValue(ac.wb.fuelArmIn);
        m_stations->setRowCount(0);
        for (const auto& st : ac.wb.stations) {
            const int r = m_stations->rowCount();
            m_stations->insertRow(r);
            setCell(m_stations, r, 0, st.name);
            setCell(m_stations, r, 1, st.kind);
            setCell(m_stations, r, 2, num(st.armIn));
            setCell(m_stations, r, 3, st.maxLbs > 0 ? QString::number(st.maxLbs) : QString());
            setCell(m_stations, r, 4, st.seats > 0 ? QString::number(st.seats) : QString());
        }
        m_envelope->setRowCount(0);
        for (const auto& pt : ac.wb.envelope) {
            const int r = m_envelope->rowCount();
            m_envelope->insertRow(r);
            setCell(m_envelope, r, 0, QString::number(pt.weightLbs));
            setCell(m_envelope, r, 1, num(pt.fwdArmIn));
            setCell(m_envelope, r, 2, num(pt.aftArmIn));
        }
    }

    m_maxXwind->setValue(ac.limits.maxCrosswindKts);
    m_maxTwind->setValue(ac.limits.maxTailwindKts);
    m_baseHours->setValue(ac.baseAirframeHours);
    m_baseCycles->setValue(ac.baseCycles);
    m_maintTable->setRowCount(0);
    for (const auto& it : ac.maintenance) {
        const int r = m_maintTable->rowCount();
        m_maintTable->insertRow(r);
        setCell(m_maintTable, r, 0, it.name);
        m_maintTable->item(r, 0)->setData(Qt::UserRole, it.id);
        setCell(m_maintTable, r, 1, num(it.intervalHours));
        setCell(m_maintTable, r, 2, it.intervalCycles > 0 ? QString::number(it.intervalCycles) : QString());
        setCell(m_maintTable, r, 3, it.intervalDays > 0 ? QString::number(it.intervalDays) : QString());
        setCell(m_maintTable, r, 4, num(it.lastDoneHours));
        setCell(m_maintTable, r, 5, it.lastDoneCycles > 0 ? QString::number(it.lastDoneCycles) : QString());
        setCell(m_maintTable, r, 6, it.lastDoneDate);
        setCell(m_maintTable, r, 7, it.notes);
    }
}

void AircraftDialog::onAccept() {
    if (m_tail->text().trimmed().isEmpty() || m_model->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, "Validation Error", "Tail number and aircraft model are required.");
        return;
    }
    // Checked with the weights the tail will be planned with: its own, completed by the aircraft file.
    const WeightBalanceSpec w = effectiveWeightSpec(resultAircraft(), matchingTables());
    QStringList problems;
    if (w.mtowLbs > 0 && w.bowLbs >= w.mtowLbs) problems << "Basic operating weight must be below MTOW.";
    if (w.mlwLbs > 0 && w.mtowLbs > 0 && w.mlwLbs > w.mtowLbs) problems << "MLW cannot exceed MTOW.";
    if (w.maxRampLbs > 0 && w.mtowLbs > 0 && w.maxRampLbs < w.mtowLbs) problems << "Max ramp weight cannot be below MTOW.";
    if (w.mzfwLbs > 0 && w.bowLbs > 0 && w.mzfwLbs <= w.bowLbs) problems << "MZFW must be above the basic operating weight.";
    for (const MaintenanceItem& it : maintenanceFromTable()) {
        if (!it.lastDoneDate.isEmpty() && !QDate::fromString(it.lastDoneDate, Qt::ISODate).isValid()) {
            problems << QString("Maintenance item '%1': last done date must be yyyy-MM-dd.").arg(it.name);
        }
    }
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, "Validation Error", problems.join("\n"));
        return;
    }
    accept();
}

Aircraft AircraftDialog::resultAircraft() const {
    Aircraft ac;
    ac.id = m_existingId;
    ac.tailNumber = m_tail->text().trimmed().toUpper();
    ac.icaoType = m_icaoType->text().trimmed().toUpper();
    ac.model = m_model->text().trimmed();
    ac.category = m_category->currentData().toString();
    ac.homeBaseIcao = m_homeBase->text().trimmed().toUpper();
    ac.maxPassengers = m_maxPax->value();
    ac.maxPayloadKg = enteredLoad(m_maxPayload->value(), m_payloadBeforeKg);
    ac.cruiseSpeedKts = m_cruise->value();
    ac.maxRangeNm = m_range->value();
    ac.minRunwayFt = m_minRwy->value();
    ac.notes = m_notes->toPlainText().trimmed();

    ac.wb = weightSpecFromFields();
    ac.limits.maxCrosswindKts = m_maxXwind->value();
    ac.limits.maxTailwindKts = m_maxTwind->value();
    ac.baseAirframeHours = m_baseHours->value();
    ac.baseCycles = m_baseCycles->value();
    ac.maintenance = maintenanceFromTable();
    ac.defects = m_defects;
    ac.atc = m_atc;
    ac.xplaneFile = m_xplaneFile;
    ac.burnCorrectionPct = m_burnCorrection->value();
    ac.charterPricePerHour = m_charterPrice->value();
    ac.costPerHour = m_hourlyCost->value();
    ac.checklists = m_checklists->toPlainText().trimmed();
    ac.emergencyChecklists = m_emergencies->toPlainText().trimmed();
    return ac;
}

} // namespace apron
