#include "AircraftDialog.h"
#include "domain/WeightBalance.h"
#include "services/LnmPerfParser.h"

#include <QDate>
#include <QHeaderView>
#include <QTabWidget>
#include <QTableWidget>
#include <QUuid>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace apron {

AircraftDialog::AircraftDialog(const std::optional<Aircraft>& initial, const QList<PerformanceTables>& tables, QWidget* parent)
    : QDialog(parent), m_tables(tables) {
    setWindowTitle(initial && !initial->id.isEmpty()
                       ? QString("Edit Aircraft - %1").arg(initial->tailNumber)
                       : "Add Aircraft");
    setMinimumWidth(640);
    resize(720, 700);

    if (initial) {
        m_existingId = initial->id;
        m_initialMaintenance = initial->maintenance;
    }

    auto* outer = new QVBoxLayout(this);
    outer->setSpacing(8);
    auto* tabs = new QTabWidget(this);
    outer->addWidget(tabs, 1);
    auto* generalPage = new QWidget(tabs);
    auto* root = new QVBoxLayout(generalPage);
    root->setSpacing(8);

    auto* topBar = new QHBoxLayout();
    auto* btnImport = new QPushButton("Import Little Navmap (.lnmperf)...", this);
    btnImport->setStyleSheet("font-weight:bold; color:#0a246a;");
    connect(btnImport, &QPushButton::clicked, this, &AircraftDialog::onImportLnmPerf);
    topBar->addWidget(btnImport);
    topBar->addStretch();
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
    m_category->addItems(aircraftCategoryList());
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

    m_maxPax = new QSpinBox(this);
    m_maxPax->setRange(1, 60);
    m_maxPax->setValue(4);

    m_maxPayload = new QSpinBox(this);
    m_maxPayload->setRange(0, 50000);
    m_maxPayload->setSuffix(" kg");
    m_maxPayload->setValue(590);

    m_cruise = new QSpinBox(this);
    m_cruise->setRange(80, 700);
    m_cruise->setSuffix(" KTAS");
    m_cruise->setValue(340);

    m_range = new QSpinBox(this);
    m_range->setRange(100, 12000);
    m_range->setSuffix(" NM");
    m_range->setValue(1150);

    m_minRwy = new QSpinBox(this);
    m_minRwy->setRange(500, 15000);
    m_minRwy->setSuffix(" ft");
    m_minRwy->setValue(3110);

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

    // Fuel / Little Navmap Profile Group
    auto* fuelGroup = new QGroupBox("Fuel && Burn Profile (Little Navmap .lnmperf)", this);
    auto* fg = new QGridLayout(fuelGroup);
    fg->setSpacing(6);

    m_hasFuelProfile = new QCheckBox("Enable fuel planning calculations on Mission Briefing", this);
    fg->addWidget(m_hasFuelProfile, 0, 0, 1, 4);

    auto makeFuelSpin = [this](double maxVal, const QString& suffix) {
        auto* s = new QDoubleSpinBox(this);
        s->setRange(0.0, maxVal);
        s->setDecimals(1);
        s->setSuffix(suffix);
        return s;
    };

    m_usableFuel = makeFuelSpin(200000.0, " lb");
    m_cruiseFlow = makeFuelSpin(20000.0, " lb/h");
    m_taxiFuel = makeFuelSpin(5000.0, " lb");
    m_reserveFuel = makeFuelSpin(50000.0, " lb");
    m_contingencyPct = makeFuelSpin(50.0, " %");
    m_contingencyPct->setValue(5.0);
    m_climbFlow = makeFuelSpin(30000.0, " lb/h");
    m_descentFlow = makeFuelSpin(20000.0, " lb/h");

    fg->addWidget(new QLabel("Usable Fuel:", this), 1, 0);
    fg->addWidget(m_usableFuel, 1, 1);
    fg->addWidget(new QLabel("Cruise Burn:", this), 1, 2);
    fg->addWidget(m_cruiseFlow, 1, 3);

    fg->addWidget(new QLabel("Taxi Fuel:", this), 2, 0);
    fg->addWidget(m_taxiFuel, 2, 1);
    fg->addWidget(new QLabel("Reserve Fuel:", this), 2, 2);
    fg->addWidget(m_reserveFuel, 2, 3);

    fg->addWidget(new QLabel("Climb Burn:", this), 3, 0);
    fg->addWidget(m_climbFlow, 3, 1);
    fg->addWidget(new QLabel("Descent Burn:", this), 3, 2);
    fg->addWidget(m_descentFlow, 3, 3);

    fg->addWidget(new QLabel("Contingency:", this), 4, 0);
    fg->addWidget(m_contingencyPct, 4, 1);

    auto syncFuelEnabled = [this](bool on) {
        for (auto* w : {m_usableFuel, m_cruiseFlow, m_taxiFuel, m_reserveFuel,
                        m_contingencyPct, m_climbFlow, m_descentFlow}) {
            w->setEnabled(on);
        }
    };
    connect(m_hasFuelProfile, &QCheckBox::toggled, this, syncFuelEnabled);
    syncFuelEnabled(false);
    root->addWidget(fuelGroup);

    auto* noteGroup = new QGroupBox("Remarks / Flight Planning Notes", this);
    auto* noteLay = new QVBoxLayout(noteGroup);
    m_notes = new QPlainTextEdit(this);
    m_notes->setMaximumHeight(82);
    noteLay->addWidget(m_notes);
    root->addWidget(noteGroup);

    tabs->addTab(generalPage, "General && Fuel");
    tabs->addTab(buildWeightBalancePage(), "Weight && Balance");
    tabs->addTab(buildLimitsMaintenancePage(), "Limits && Maintenance");

    if (initial) {
        applyAircraftToFields(*initial);
    }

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

    auto* topRow = new QHBoxLayout();
    auto* note = new QLabel("Weights in lb, arms in inches aft of datum. Leave arms at 0 to check weights only.", page);
    note->setWordWrap(true);
    m_btnWeights = new QPushButton("Use Weights from Aircraft File", page);
    m_btnWeights->setToolTip("Needs an aircraft file for this ICAO type (Airline > Add Aircraft File)");
    connect(m_btnWeights, &QPushButton::clicked, this, &AircraftDialog::loadWeightsFromTables);
    const auto follow = [this]() { m_btnWeights->setEnabled(matchingTables() != nullptr); };
    connect(m_icaoType, &QLineEdit::textChanged, this, follow);
    connect(m_model, &QLineEdit::textChanged, this, follow);
    follow();
    topRow->addWidget(note, 1);
    topRow->addWidget(m_btnWeights);
    root->addLayout(topRow);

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
    el->addWidget(m_envelope);
    el->addLayout(addRemoveRow(eBox, m_envelope, [this]() { m_envelope->insertRow(m_envelope->rowCount()); }));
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
    m_maxXwind->setSpecialValueText("default (25 kt)");
    m_maxTwind = new QSpinBox(limBox);
    m_maxTwind->setRange(0, 30);
    m_maxTwind->setSuffix(" kt");
    m_maxTwind->setSpecialValueText("default (10 kt)");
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

const PerformanceTables* AircraftDialog::matchingTables() const {
    Aircraft typed;
    typed.icaoType = m_icaoType->text();
    typed.model = m_model->text();
    return findPerformanceTables(m_tables, &typed);
}

void AircraftDialog::loadWeightsFromTables() {
    const PerformanceTables* t = matchingTables();
    if (!t) return;
    m_bow->setValue(t->weights.bowLbs);
    m_maxRamp->setValue(t->weights.maxRampLbs);
    m_mtow->setValue(t->weights.mtowLbs);
    m_mlw->setValue(t->weights.mlwLbs);
    m_mzfw->setValue(t->weights.mzfwLbs);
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
    m_perf = ac.perf;
    if (!ac.tailNumber.isEmpty()) m_tail->setText(ac.tailNumber);
    m_icaoType->setText(ac.icaoType);
    m_model->setText(ac.model);
    m_category->setCurrentText(ac.category);
    if (!ac.homeBaseIcao.isEmpty()) m_homeBase->setText(ac.homeBaseIcao);
    m_maxPax->setValue(ac.maxPassengers);
    m_maxPayload->setValue(ac.maxPayloadKg);
    m_cruise->setValue(ac.cruiseSpeedKts);
    m_range->setValue(ac.maxRangeNm);
    m_minRwy->setValue(ac.minRunwayFt);

    m_hasFuelProfile->setChecked(ac.perf.hasFuelProfile);
    m_usableFuel->setValue(ac.perf.usableFuelLbs);
    m_cruiseFlow->setValue(ac.perf.cruiseFuelFlowLph);
    m_taxiFuel->setValue(ac.perf.taxiFuelLbs);
    m_reserveFuel->setValue(ac.perf.reserveFuelLbs);
    m_contingencyPct->setValue(ac.perf.contingencyPercent);
    m_climbFlow->setValue(ac.perf.climbFuelFlowLph);
    m_descentFlow->setValue(ac.perf.descentFuelFlowLph);

    m_notes->setPlainText(ac.notes);

    // Weight & balance, limits and maintenance (absent from .lnmperf imports: keep what is entered)
    if (ac.wb.hasWeights() || !ac.wb.stations.isEmpty() || !ac.wb.envelope.isEmpty() || !m_existingId.isEmpty()) {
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
    if (!ac.wb.hasWeights() && m_bow->value() == 0) loadWeightsFromTables();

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

void AircraftDialog::onImportLnmPerf() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Import Little Navmap Aircraft Performance",
        QString{},
        "Little Navmap Performance (*.lnmperf *.xml);;All Files (*)");
    if (path.isEmpty()) return;

    QString err;
    const auto parsed = loadLnmPerfFile(path, &err);
    if (!parsed) {
        QMessageBox::warning(this, "Import Failed", err);
        return;
    }

    Aircraft merged = *parsed;
    // .lnmperf files carry no weights, limits or maintenance: keep what is already entered.
    const Aircraft current = resultAircraft();
    merged.wb = current.wb;
    merged.limits = current.limits;
    merged.baseAirframeHours = current.baseAirframeHours;
    merged.baseCycles = current.baseCycles;
    merged.maintenance = current.maintenance;
    if (!m_tail->text().trimmed().isEmpty()) merged.tailNumber = m_tail->text().trimmed();
    if (!m_homeBase->text().trimmed().isEmpty()) merged.homeBaseIcao = m_homeBase->text().trimmed();
    applyAircraftToFields(merged);
}

void AircraftDialog::onAccept() {
    if (m_tail->text().trimmed().isEmpty() || m_model->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, "Validation Error", "Tail number and aircraft model are required.");
        return;
    }
    const WeightBalanceSpec w = weightSpecFromFields();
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
    ac.category = m_category->currentText();
    ac.homeBaseIcao = m_homeBase->text().trimmed().toUpper();
    ac.maxPassengers = m_maxPax->value();
    ac.maxPayloadKg = m_maxPayload->value();
    ac.cruiseSpeedKts = m_cruise->value();
    ac.maxRangeNm = m_range->value();
    ac.minRunwayFt = m_minRwy->value();
    ac.notes = m_notes->toPlainText().trimmed();

    ac.perf = m_perf;
    ac.perf.hasFuelProfile = m_hasFuelProfile->isChecked();
    ac.perf.usableFuelLbs = m_usableFuel->value();
    ac.perf.cruiseFuelFlowLph = m_cruiseFlow->value();
    ac.perf.taxiFuelLbs = m_taxiFuel->value();
    ac.perf.reserveFuelLbs = m_reserveFuel->value();
    ac.perf.contingencyPercent = m_contingencyPct->value();
    ac.perf.climbFuelFlowLph = m_climbFlow->value();
    ac.perf.descentFuelFlowLph = m_descentFlow->value();

    ac.wb = weightSpecFromFields();
    ac.limits.maxCrosswindKts = m_maxXwind->value();
    ac.limits.maxTailwindKts = m_maxTwind->value();
    ac.baseAirframeHours = m_baseHours->value();
    ac.baseCycles = m_baseCycles->value();
    ac.maintenance = maintenanceFromTable();
    return ac;
}

} // namespace apron
