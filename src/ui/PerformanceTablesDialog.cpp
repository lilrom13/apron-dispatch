#include "PerformanceTablesDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/RouteWeather.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

namespace apron {

namespace {

const QString kNavy = "#0a246a";
const QString kRed = "#900000";

QString signedNumber(int v) { return (v >= 0 ? "+" : "") + QString::number(v); }
QString windText(int kts) { return kts == 0 ? QString("-") : QString("%1 %2 KT").arg(kts < 0 ? tl("TW") : tl("HW")).arg(std::abs(kts)); }
QString onOff(bool on) { return on ? tl("ON") : tl("OFF"); }
QString numberOrDash(double v, int decimals = 0) { return v > 0 ? QString::number(v, 'f', decimals) : QString("-"); }
QString levelLabel(int altitudeFt) {
    return altitudeFt >= 10000 ? QString("FL%1 (%2 ft)").arg(altitudeFt / 100).arg(altitudeFt) : QString("%1 ft").arg(altitudeFt);
}

// Index of the row with the lowest score, -1 without rows.
template <typename Row, typename Score>
int nearestIndex(const QList<Row>& rows, Score score) {
    int best = -1;
    int bestScore = std::numeric_limits<int>::max();
    for (int i = 0; i < rows.size(); ++i) {
        const int s = score(rows[i]);
        if (s < bestScore) {
            bestScore = s;
            best = i;
        }
    }
    return best;
}

// The runways of an airport; only the longest one, without a direction, when its runways are not known.
QList<RunwayEnd> runwaysOf(const Airport& airport) {
    QList<RunwayEnd> ends = runwayEnds(airport);
    if (ends.isEmpty() && longestRunwayFt(airport).value_or(0) > 0) {
        RunwayEnd longest;
        longest.ident = tl("LONGEST");
        longest.lengthFt = longest.landingDistanceFt = *longestRunwayFt(airport);
        ends << longest;
    }
    return ends;
}

// Without a direction there is no wind along the runway.
RunwayState stateOn(const Airport& airport, const RunwayEnd& end, const StationWeather* weather, const QString& surface) {
    return runwayStateFor(airport, end, end.oppositeIdent.isEmpty() && end.ident == tl("LONGEST") ? nullptr : weather, surface);
}

struct TableLine {
    QStringList cells;
    bool noFigures = false; // shown in red
};

// Fills a table, with the figures to read first in bold and the line for the mission marked.
void showLines(QTableWidget* table, const QList<TableLine>& lines, const QList<int>& boldColumns, int marked) {
    const QFont mono = monoFont(10);
    const QFont monoBold = monoFont(10, true);
    table->setRowCount(lines.size());
    for (int r = 0; r < lines.size(); ++r) {
        for (int c = 0; c < lines[r].cells.size(); ++c) {
            auto* item = new QTableWidgetItem(lines[r].cells[c]);
            item->setFont(r == marked || boldColumns.contains(c) ? monoBold : mono);
            if (r == marked) item->setBackground(paper(QColor("#ffffcc")));
            if (lines[r].noFigures) item->setForeground(ink(QColor(kRed)));
            else if (r == marked) item->setForeground(ink(QColor(kNavy)));
            table->setItem(r, c, item);
        }
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);
    if (marked >= 0) table->scrollToItem(table->item(marked, 0));
}

} // namespace

PerformanceTablesDialog::PerformanceTablesDialog(
    const Mission& mission,
    const MissionInputs& inputs,
    const MissionMetrics& met,
    QWidget* parent
)
    : QDialog(parent), m_perf(*inputs.tables), m_aircraft(*inputs.ac),
      m_weights(effectiveWeightSpec(*inputs.ac, inputs.tables)), m_landingFactor(inputs.landingFactor),
      m_weather(mission.weather) {
    if (inputs.dep) m_dep = *inputs.dep;
    if (inputs.arr) m_arr = *inputs.arr;
    m_payloadLbs = met.wb.available ? met.wb.payloadLbs : kgToLbs(met.totalLoadKg);
    m_distanceNm = met.distanceNm;
    m_altDistanceNm = met.alternateDistanceNm;
    m_altFuelLbs = met.fuel.alternateFuelLbs;
    m_extraFuelLbs = met.fuel.extraFuelLbs;
    m_fromRoute = met.distanceFromRoute;
    m_depRunwayLabel = met.depRunway.end ? met.depRunway.end->ident : tl("LONGEST");
    m_arrRunwayLabel = met.arrRunway.end ? met.arrRunway.end->ident : tl("LONGEST");
    m_depIcao = inputs.dep ? inputs.dep->icao : QString("DEP");
    m_arrIcao = inputs.arr ? inputs.arr->icao : QString("ARR");
    m_altIcao = inputs.alt ? inputs.alt->icao : QString{};
    const QString route = QString("%1 -> %2 (%3 NM)%4")
                              .arg(inputs.dep ? inputs.dep->icao : "----", inputs.arr ? inputs.arr->icao : "----")
                              .arg(m_distanceNm)
                              .arg(m_altIcao.isEmpty() ? "" : QString(" | ALT %1 +%2 NM").arg(m_altIcao).arg(m_altDistanceNm));

    setWindowTitle(tl("Performance Tables - %1 - %2 [%3]")
                       .arg(m_perf.name, mission.missionCode.isEmpty() ? "MISSION" : mission.missionCode, route));
    resize(1250, 820);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    auto* banner = new QLabel(tl("%1  |  %2 (%3)  |  ROUTE: %4  |  EST LOAD: %5")
                                  .arg(m_perf.name.toUpper(), m_aircraft.tailNumber, m_aircraft.model, route)
                                  .arg(loadInBothUnits(met.totalLoadKg).toUpper()),
                              this);
    banner->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    banner->setStyleSheet(themed("background:#0a246a; color:#ffffff; font-family:'Courier New',monospace; "
                          "font-weight:bold; font-size:12px; padding:5px 8px;"));
    root->addWidget(banner);

    const TakeoffConditions& tc = met.takeoffConditions;
    auto* conditions = new QLabel(
        tl("TAKEOFF CONDITIONS ") +
            (tc.qnhHpa ? tl("%1: ELEV %2 ft, QNH %3 hPa -> PA %4 ft, OAT %5 C")
                             .arg(tc.sourceLabel()).arg(tc.elevationFt).arg(*tc.qnhHpa, 0, 'f', 0).arg(tc.pressureAltFt).arg(tc.oatC)
                       : tl("%1: ELEV %2 ft -> PA %3 ft, OAT %4 C (fetch weather for actual conditions)")
                             .arg(tc.sourceLabel()).arg(tc.elevationFt).arg(tc.pressureAltFt).arg(tc.oatC)),
        this);
    conditions->setStyleSheet(themed("font-family:'Courier New',monospace; font-size:11px; color:#0a246a; font-weight:bold;"));
    root->addWidget(conditions);

    root->addWidget(buildControls(mission, met));
    root->addWidget(buildSummary());
    buildTables();
    root->addWidget(m_tabs, 1);

    auto* footer = new QHBoxLayout();
    QStringList about;
    if (!m_perf.source.isEmpty()) about << tl("Source: ") + m_perf.source;
    if (!m_perf.author.isEmpty()) about << tl("File by ") + m_perf.author;
    about << shownAircraftFile(m_perf.identity());
    about << tl("For flight simulation only");
    auto* aboutLabel = new QLabel(about.join("  |  "), this);
    aboutLabel->setTextFormat(Qt::PlainText);
    aboutLabel->setWordWrap(true);
    auto* btnClose = new QPushButton(tl("Close"), this);
    btnClose->setStyleSheet(themed("font-weight:bold;"));
    connect(btnClose, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(aboutLabel, 1);
    footer->addWidget(btnClose);
    root->addLayout(footer);

    recalculate();
}

PerformanceTablesDialog::RunwayFields PerformanceTablesDialog::runwayFields(
    QGroupBox* box, QGridLayout* grid, int firstRow, const QString& phase, const RunwayPlan& plan,
    const std::optional<Airport>& airport, const QString& surface) {
    RunwayFields f;
    f.length = new QSpinBox(box);
    f.length->setRange(0, 30000);
    f.length->setSingleStep(100);
    f.length->setSuffix(" ft");
    f.length->setValue(plan.availableFt);
    f.wind = new QSpinBox(box);
    f.wind->setRange(-30, 60);
    f.wind->setSuffix(" kt");
    f.wind->setValue(std::min(0, countedHeadwind(plan.wind, plan.gustWind)));
    f.wind->setToolTip(tl("Headwind along the runway, negative = tailwind. A mission counts a tailwind but not a headwind."));
    f.slope = new QDoubleSpinBox(box);
    f.slope->setRange(-5.0, 5.0);
    f.slope->setDecimals(1);
    f.slope->setSingleStep(0.1);
    f.slope->setSuffix(" %");
    f.slope->setToolTip(tl("Positive = uphill in the direction of the takeoff or landing."));
    if (airport && plan.end) f.slope->setValue(runwaySlopePercent(*airport, *plan.end).value_or(0.0));
    f.surface = new QComboBox(box);
    for (const QString& name : m_perf.runwaySurfaces(phase)) f.surface->addItem(shownSurface(name), name);
    if (f.surface->findData(surface) < 0) f.surface->addItem(shownSurface(surface), surface);
    f.surface->setCurrentIndex(f.surface->findData(surface));

    const auto put = [&](int row, int col, const QString& label, QWidget* field) {
        grid->addWidget(new QLabel(label, box), firstRow + row, col * 2);
        grid->addWidget(field, firstRow + row, col * 2 + 1);
    };
    put(0, 0, tl("Runway:"), f.length);
    put(0, 1, tl("Surface:"), f.surface);
    put(1, 0, tl("Headwind:"), f.wind);
    put(1, 1, tl("Slope:"), f.slope);
    return f;
}

RunwayState PerformanceTablesDialog::stateOf(const RunwayFields& f) {
    return f.wind ? RunwayState{f.wind->value(), f.slope->value(), f.surface->currentData().toString()} : RunwayState{};
}

RunwayState PerformanceTablesDialog::takeoffState() const { return stateOf(m_depFields); }
RunwayState PerformanceTablesDialog::landingState() const { return stateOf(m_arrFields); }

QWidget* PerformanceTablesDialog::buildControls(const Mission& mission, const MissionMetrics& met) {
    auto* all = new QWidget(this);
    auto* row = new QHBoxLayout(all);
    row->setContentsMargins(0, 0, 0, 0);
    const auto group = [&](const QString& title) {
        auto* box = new QGroupBox(title, all);
        auto* grid = new QGridLayout(box);
        grid->setSpacing(5);
        row->addWidget(box, 1);
        return std::pair(box, grid);
    };
    const auto put = [](QGroupBox* box, QGridLayout* grid, int line, int col, const QString& label, QWidget* field) {
        grid->addWidget(new QLabel(label, box), line, col * 2);
        grid->addWidget(field, line, col * 2 + 1);
    };
    const auto spin = [](QWidget* box, int min, int max, int step, const QString& unit, int value) {
        auto* s = new QSpinBox(box);
        s->setRange(min, max);
        s->setSingleStep(step);
        s->setSuffix(" " + unit);
        s->setValue(value);
        return s;
    };
    const auto weightSpin = [&](QWidget* box, int weight) {
        return spin(box, std::min(m_perf.weights.bowLbs, weight), std::max(m_perf.weights.mtowLbs * 11 / 10, weight), 100, "lb", weight);
    };
    const int takeoffLbs = met.wb.available && met.wb.takeoff.weightLbs > 0 ? met.wb.takeoff.weightLbs
                           : met.fuel.estimatedTowLbs > 0                  ? met.fuel.estimatedTowLbs
                                                                           : m_perf.typicalTakeoffLbs;

    const auto [dep, depGrid] = group(tl("Takeoff at ") + m_depIcao);
    m_towSpin = weightSpin(dep, takeoffLbs);
    m_flapsCombo = new QComboBox(dep);
    m_flapsCombo->addItems(m_perf.flapSettings());
    m_flapsCombo->setCurrentIndex(std::max(0, static_cast<int>(m_perf.flapSettings().indexOf(mission.takeoffFlaps))));
    m_depPaSpin = spin(dep, -1000, 16000, 500, "ft", met.takeoffConditions.pressureAltFt);
    m_oatSpin = spin(dep, -60, 55, 5, "C", met.takeoffConditions.oatC);
    put(dep, depGrid, 0, 0, tl("Weight:"), m_towSpin);
    put(dep, depGrid, 0, 1, tl("Flaps:"), m_flapsCombo);
    put(dep, depGrid, 1, 0, tl("Pressure Alt:"), m_depPaSpin);
    put(dep, depGrid, 1, 1, tl("OAT:"), m_oatSpin);
    for (QSpinBox* s : {m_towSpin, m_depPaSpin, m_oatSpin}) s->setToolTip(tl("Values above the takeoff chart are reported as outside the chart."));
    if (m_perf.hasTakeoff()) m_depFields = runwayFields(dep, depGrid, 2, "takeoff", met.depRunway, m_dep, met.depSurface.surface);

    if (!m_perf.landing.isEmpty()) {
        const auto [arr, arrGrid] = group(tl("Landing at ") + m_arrIcao);
        m_ldwSpin = weightSpin(arr, met.landing ? met.landing->inputWeightLbs : takeoffLbs - met.fuel.tripFuelLbs);
        m_landingFlaps = new QComboBox(arr);
        m_landingFlaps->addItems(m_perf.landingFlapSettings());
        m_landingFlaps->setCurrentIndex(std::max(0, static_cast<int>(m_perf.landingFlapSettings().indexOf(mission.landingFlaps))));
        m_arrPaSpin = spin(arr, -1000, 16000, 500, "ft", met.landingConditions.pressureAltFt);
        m_arrOatSpin = spin(arr, -60, 55, 5, "C", met.landingConditions.oatC);
        put(arr, arrGrid, 0, 0, tl("Weight:"), m_ldwSpin);
        put(arr, arrGrid, 0, 1, tl("Flaps:"), m_landingFlaps);
        put(arr, arrGrid, 1, 0, tl("Pressure Alt:"), m_arrPaSpin);
        put(arr, arrGrid, 1, 1, tl("OAT:"), m_arrOatSpin);
        m_arrFields = runwayFields(arr, arrGrid, 2, "landing", met.arrRunway, m_arr, met.arrSurface.surface);
    }

    const auto [flight, flightGrid] = group(tl("Flight (ISA)"));
    m_altCombo = new QComboBox(flight);
    const bool planned = routeFitsAirports(mission.proposedRoute, m_dep ? &*m_dep : nullptr, m_arr ? &*m_arr : nullptr) && mission.proposedRoute.cruisingAltFt > 0;
    const int missionAlt = planned ? mission.proposedRoute.cruisingAltFt : m_perf.defaultCruiseAltitude(m_distanceNm);
    QList<int> altitudes = m_perf.cruiseAltitudes();
    if (!altitudes.isEmpty() && !altitudes.contains(missionAlt)) altitudes << missionAlt;
    std::sort(altitudes.begin(), altitudes.end());
    for (int alt : altitudes) {
        m_altCombo->addItem(levelLabel(alt) + (planned && alt == missionAlt ? tl(" [LNM Plan]") : ""), alt);
    }
    m_altCombo->setCurrentIndex(std::max(0, m_altCombo->findData(missionAlt)));
    m_cruiseMode = new QComboBox(flight);
    m_cruiseMode->addItems(m_perf.cruiseModes());
    m_descentMode = new QComboBox(flight);
    m_descentMode->addItems(m_perf.descentModes());
    m_forecast = met.cruiseWind ? mission.weather.route : RouteForecast{};
    m_enrouteWind = spin(flight, -200, 200, 10, "kt", met.cruiseWind ? met.cruiseWind->headwindKts : 0);
    m_enrouteWind->setToolTip(tl("Average headwind on the way, negative = tailwind. From the route forecast when the mission has one."));
    m_antiIce = new QCheckBox(tl("Anti-Ice ON"), flight);
    m_antiIce->setChecked(mission.antiIce);
    put(flight, flightGrid, 0, 0, tl("Cruise Level:"), m_altCombo);
    put(flight, flightGrid, 1, 0, tl("Cruise Power:"), m_cruiseMode);
    put(flight, flightGrid, 2, 0, tl("Descent:"), m_descentMode);
    put(flight, flightGrid, 3, 0, tl("Headwind:"), m_enrouteWind);
    flightGrid->addWidget(m_antiIce, 3, 2);

    for (QComboBox* c : {m_altCombo, m_cruiseMode, m_descentMode, m_flapsCombo}) c->setEnabled(c->count() > 0);
    connect(m_altCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (const auto wind = routeWindAt(m_forecast, m_altCombo->currentData().toInt())) m_enrouteWind->setValue(wind->headwindKts);
    });
    for (QComboBox* c : all->findChildren<QComboBox*>()) {
        connect(c, &QComboBox::currentIndexChanged, this, &PerformanceTablesDialog::recalculate);
    }
    for (QSpinBox* s : all->findChildren<QSpinBox*>()) {
        connect(s, &QSpinBox::valueChanged, this, &PerformanceTablesDialog::recalculate);
    }
    for (QDoubleSpinBox* s : all->findChildren<QDoubleSpinBox*>()) {
        connect(s, &QDoubleSpinBox::valueChanged, this, &PerformanceTablesDialog::recalculate);
    }
    connect(m_antiIce, &QCheckBox::toggled, this, &PerformanceTablesDialog::recalculate);
    return all;
}

QGroupBox* PerformanceTablesDialog::buildSummary() {
    auto* box = new QGroupBox(tl("Results"), this);
    auto* lay = new QVBoxLayout(box);
    lay->setSpacing(3);
    for (QLabel** label : {&m_summaryTakeoff, &m_summaryLimits, &m_summaryLanding, &m_summaryLine1, &m_summaryLine2,
                           &m_summaryLine3, &m_summaryPoints}) {
        *label = new QLabel(box);
        (*label)->setTextFormat(Qt::PlainText);
        (*label)->setWordWrap(true);
        (*label)->setFont(monoFont(10, label == &m_summaryTakeoff || label == &m_summaryLanding || label == &m_summaryLine3));
        lay->addWidget(*label);
    }
    m_summaryTakeoff->setVisible(m_perf.hasTakeoff());
    m_summaryLimits->setVisible(m_perf.hasTakeoff());
    m_summaryLanding->setVisible(!m_perf.landing.isEmpty());
    return box;
}

void PerformanceTablesDialog::buildTables() {
    m_tabs = new QTabWidget(this);
    const auto add = [this](const QString& title, const QStringList& headers) {
        QTableWidget* t = makeRecordTable(m_tabs, headers);
        t->horizontalHeader()->setStretchLastSection(true);
        m_tabs->addTab(t, title);
        return t;
    };
    if (m_perf.hasTakeoff()) {
        m_runwayTable = add(tl("Runway Analysis"), {tl("RUNWAY"), tl("FOR"), tl("LENGTH (FT)"), tl("WIND"), tl("SLOPE"), tl("FLAPS"), tl("SPEEDS (KIAS)"), tl("NEEDED (FT)"),
                                                tl("MARGIN (FT)"), tl("MAX WEIGHT (LB)"), tl("LIMITED BY")});
        m_runwayTable->setToolTip(tl("Every runway for the weather of the mission and the weight, temperature, surface and anti-ice chosen "
                                  "above. A headwind from the METAR is counted here."));
    }
    if (m_perf.hasProfile()) {
        m_levelTable = add(tl("Cruise Levels"), {tl("LEVEL"), tl("TIME"), tl("TRIP FUEL (LB)"), tl("CRUISE (NM)"), "KTAS", tl("WIND"), tl("GROUND SPEED (KT)"), tl("CLIMB AT TOP (FPM)"),
                                             tl("RANGE WITH THIS LOAD (NM)"), tl("BEST FOR")});
    }
    if (!m_perf.climbGradients.isEmpty()) {
        m_gradientTable = add(tl("One Engine"), {tl("CLIMB"), tl("FLAPS"), tl("ALTITUDE (FT)"), "OAT (C)", tl("WEIGHT (LB)"), tl("GRADIENT"), tl("FT PER NM")});
    }
    if (m_perf.hasTakeoff()) {
        m_takeoffTable = add(tl("Takeoff (V1 / VR / V2)"), {"PA (FT)", "OAT (C)", tl("WT (LB)"), "V1 (KIAS)", "VR (KIAS)", "V2 (KIAS)",
                                                        tl("T/O FIELD (FT)"), tl("TAILWIND 10"), tl("HEADWIND 10"), tl("HEADWIND 20"), tl("HEADWIND 30"), tl("FLAPS"), tl("ANTI-ICE"), tl("RUNWAY")});
    }
    if (!m_perf.landing.isEmpty()) {
        m_landingTable = add(tl("Landing (VAPP / VREF)"), {"PA (FT)", "OAT (C)", tl("WT (LB)"), "VAPP (KIAS)", "VREF (KIAS)", "DISTANCE (FT)",
                                                       tl("TAILWIND 10"), tl("HEADWIND 10"), tl("HEADWIND 20"), tl("HEADWIND 30"), tl("FLAPS")});
    }
    if (m_perf.hasProfile()) {
        m_climbTable = add(m_perf.climbSchedule.isEmpty() ? tl("Climb") : tl("Climb (") + m_perf.climbSchedule + ")",
                           {"ALT (FT)", tl("CLIMB KIAS"), tl("T.O. WT (LB)"), tl("TIME (MIN)"), "DIST (NM)", tl("FUEL (LB)"), tl("RATE (FPM)"), tl("ANTI-ICE")});
        m_cruiseTable = add(tl("Cruise"), {"ALT (FT)", tl("WT (LB)"), tl("POWER"), "% N1", tl("FUEL FLOW (LB/H)"), "KIAS", "MACH", "KTAS",
                                       tl("NM/100LB (-50KT)"), tl("NM/100LB (0 WIND)"), tl("NM/100LB (+50KT)")});
        m_descentTable = add(tl("Descent"), {"ALT (FT)", tl("START KIAS"), tl("DESCENT"), tl("WT (LB)"), tl("TIME (MIN)"), "DIST (NM)", tl("FUEL (LB)"), tl("ANTI-ICE")});
    }
    if (!m_perf.holding.isEmpty()) {
        m_holdingTable = add(tl("Holding"), {"ALT (FT)", tl("WT (LB)"), tl("HOLD KIAS"), tl("FUEL FLOW (LB/H)"), tl("ANTI-ICE")});
    }
}

void PerformanceTablesDialog::recalculate() {
    if (m_takeoffTable) {
        showTakeoff();
        fillRunwayTable();
        fillTakeoffTable();
    }
    if (m_landingTable) {
        showLanding();
        fillLandingTable();
    }
    if (m_gradientTable) fillGradientTable();
    showProfile();
    if (m_climbTable) {
        fillLevelTable();
        fillClimbTable();
        fillCruiseTable();
        fillDescentTable();
    }
    if (m_holdingTable) fillHoldingTable();
}

// ---- The two results ------------------------------------------------------------------------------

void PerformanceTablesDialog::showTakeoff() {
    const bool ice = m_antiIce->isChecked();
    const int runwayFt = m_depFields.length->value();
    const TakeoffResult to = computeTakeoff(m_perf, m_towSpin->value(), m_depPaSpin->value(), m_oatSpin->value(),
                                            m_flapsCombo->currentText(), ice, runwayFt, takeoffState());
    const FlightProfile trip = computeFlightProfile(m_perf, m_distanceNm, m_altCombo->currentData().toInt(), m_towSpin->value(),
                                                    m_cruiseMode->currentText(), m_descentMode->currentText(), ice, m_enrouteWind->value());
    const int landingLimit = m_ldwSpin ? landingWeightLimitLbs(m_perf, m_arrPaSpin->value(), m_arrOatSpin->value(),
                                                               m_landingFlaps->currentText(), landingState()).value_or(0) : 0;
    QStringList limits;
    for (const WeightLimit& l : takeoffWeightLimits(m_perf, m_weights, m_depPaSpin->value(), m_oatSpin->value(), runwayFt,
                                                    trip.tripFuelLbs + routingAllowance(trip, m_distanceNm, m_fromRoute, m_enrouteWind->value()).fuelLbs,
                                                    landingLimit, m_flapsCombo->currentText(), ice, takeoffState())) {
        limits << (limits.isEmpty() ? tl("MAX TAKEOFF WEIGHT: %1 lb (%2)") : QString("%2 %1")).arg(l.lbs).arg(l.reason);
    }
    const auto climb = climbGradientPercent(m_perf, "second", m_depPaSpin->value(), m_oatSpin->value(), m_towSpin->value(), ice, to.flaps);
    if (climb) limits << tl("CLIMB-OUT WITH ONE ENGINE %1 % = %2 ft/NM").arg(*climb, 0, 'f', 1).arg(gradientFtPerNm(*climb));
    if (!to.notCounted.isEmpty()) limits << tl("NOT COUNTED: ") + to.notCounted.join(", ").toUpper();
    m_summaryLimits->setText(limits.join("  |  "));
    const QString setting = tl("FLAPS %1 | A/I %2").arg(to.flaps.toUpper(), onOff(ice));
    if (!to.valid || to.exceedsLimit) {
        m_summaryTakeoff->setText(tl("TAKEOFF [%1]: %2").arg(
            setting, to.valid ? to.limitReason.toUpper() : tl("THE AIRCRAFT FILE HAS NO FIGURES FOR THIS")));
        m_summaryTakeoff->setStyleSheet(themed("color:" + kRed));
        return;
    }
    QString text = tl("TAKEOFF [%1]: V1 %2 | VR %3 | V2 %4").arg(setting).arg(to.v1Kias).arg(to.vrKias).arg(to.v2Kias);
    if (to.enrouteClimbKias > 0) text += QString(" | VENR %1").arg(to.enrouteClimbKias);
    text += tl(" KIAS  |  T/O FIELD: %1 ft").arg(to.fieldLengthFt);
    if (runwayFt > 0) {
        text += tl(" (%1 RWY %2 %3 ft, MGN %4 ft)")
                    .arg(m_depIcao, m_depRunwayLabel).arg(runwayFt).arg(signedNumber(to.runwayMarginFt));
    }
    if (to.returnVrefKias > 0) text += tl("  |  RET VAPP/VREF: %1/%2").arg(to.returnVappKias).arg(to.returnVrefKias);
    m_summaryTakeoff->setText(text);
    m_summaryTakeoff->setStyleSheet(themed("color:" + (to.runwayMarginFt < 0 ? kRed : kNavy)));
}

void PerformanceTablesDialog::showLanding() {
    const LandingResult ld = computeLanding(m_perf, m_ldwSpin->value(), m_arrPaSpin->value(), m_arrOatSpin->value(),
                                            m_landingFlaps->currentText(), landingState(), m_arrFields.length->value(), m_landingFactor);
    QString text = tl("LANDING [FLAPS %1]: ").arg(ld.flaps.toUpper());
    if (!ld.hasFigures()) {
        text += ld.valid ? ld.limitReason.toUpper() : tl("THE AIRCRAFT FILE HAS NO FIGURES FOR THIS");
    } else {
        text += tl("VAPP %1 | VREF %2 KIAS  |  DISTANCE: %3 ft | PLAN WITH: %4 ft")
                    .arg(ld.vappKias).arg(ld.vrefKias).arg(ld.distanceFt).arg(ld.planningDistanceFt);
        if (ld.runwayAvailableFt > 0) {
            text += tl(" (%1 RWY %2 %3 ft, MGN %4 ft)").arg(m_arrIcao, m_arrRunwayLabel).arg(ld.runwayAvailableFt)
                        .arg(signedNumber(ld.runwayAvailableFt - ld.planningDistanceFt));
        }
    }
    if (ld.weightLimitLbs) text += QString("  |  MAX LDW %1 lb").arg(*ld.weightLimitLbs);
    const auto climb = climbGradientPercent(m_perf, "approach", m_arrPaSpin->value(), m_arrOatSpin->value(), m_ldwSpin->value(), m_antiIce->isChecked());
    if (climb) text += tl("  |  GO-AROUND WITH ONE ENGINE %1 %").arg(*climb, 0, 'f', 1);
    if (!ld.notCounted.isEmpty()) text += tl("  |  NOT COUNTED: ") + ld.notCounted.join(", ").toUpper();
    m_summaryLanding->setText(text);
    const bool bad = !ld.hasFigures() || ld.overPlanning() || (ld.weightLimitLbs && ld.inputWeightLbs > *ld.weightLimitLbs);
    m_summaryLanding->setStyleSheet(themed("color:" + (bad ? kRed : kNavy)));
}

void PerformanceTablesDialog::showProfile() {
    const int altFt = m_altCombo->currentData().toInt();
    const FlightProfile p = computeFlightProfile(m_perf, m_distanceNm, altFt, m_towSpin->value(), m_cruiseMode->currentText(),
                                                 m_descentMode->currentText(), m_antiIce->isChecked(), m_enrouteWind->value());
    m_summaryPoints->setVisible(p.valid);
    m_summaryLine2->setVisible(p.valid);
    m_summaryLine3->setVisible(p.valid);
    if (!p.valid) {
        m_summaryLine1->setText(!m_perf.hasProfile()  ? tl("The aircraft file has no climb, cruise and descent tables.")
                                : m_distanceNm <= 0 ? tl("Choose a departure and an arrival to work out the flight profile.")
                                                    : tl("The aircraft file has no figures for these conditions."));
        return;
    }

    const int taxi = m_perf.taxiFuelLbs;
    const RoutingAllowance routing = routingAllowance(p, m_distanceNm, m_fromRoute, m_enrouteWind->value());
    const int trip = p.tripFuelLbs + routing.fuelLbs, minutes = p.totalFlightMin + routing.minutes;
    const int contingency = static_cast<int>(std::lround(trip * (m_perf.contingencyPercent / 100.0)));
    const int usable = m_perf.usableFuelLbs;
    const int required = taxi + trip + contingency + m_altFuelLbs + p.holdingReserveLbs + m_extraFuelLbs;
    const int margin = usable - required;

    m_summaryLine1->setText(
        tl("CLIMB TO FL%1: %2 min | %3 NM | %4 lb | TOC %5 fpm    "
                "CRUISE: %6 min | %7 NM | %8 lb (%9 KTAS / M%10 / %11 KIAS / %12% N1 / %13 lb/h)")
            .arg(altFt / 100).arg(p.climbMin).arg(p.climbNm).arg(p.climbFuelLbs).arg(p.climbTopFpm)
            .arg(p.cruiseMin).arg(p.cruiseNm).arg(p.cruiseFuelLbs)
            .arg(p.cruiseKtas).arg(p.cruiseMach, 0, 'f', 2).arg(p.cruiseKias)
            .arg(p.cruiseN1, 0, 'f', 1).arg(p.cruiseFuelFlowLph));
    m_summaryLine2->setText(
        tl("DESCENT (%1): %2 min | %3 NM | %4 lb (@ %5 KIAS)    HOLDING %6 FT: %7 lb/h (%8m = %9 lb)%10")
            .arg(p.descentMode.toUpper())
            .arg(p.descentMin, 0, 'f', 1).arg(p.descentNm).arg(p.descentFuelLbs).arg(p.descentStartKias)
            .arg(kHoldingReserveAltitudeFt).arg(p.holdingLph).arg(kHoldingReserveMinutes).arg(p.holdingReserveLbs)
            .arg(m_altIcao.isEmpty() ? "" : tl("    ALT %1 (+%2 NM): %3 lb").arg(m_altIcao).arg(m_altDistanceNm).arg(m_altFuelLbs)));
    m_summaryLine3->setText(
        tl("TOTAL ETE: %1 (%2 min)  |  TRIP %3 (ROUTING %12) + TAXI %4 + CONT %5%6 + RES %7 = REQ %8 lb (%9 kg)  |  USABLE %10 lb (MARGIN %11 lb)")
            .arg(formatDuration(minutes)).arg(minutes)
            .arg(trip).arg(taxi).arg(contingency)
            .arg((m_altFuelLbs > 0 ? tl(" + ALT %1").arg(m_altFuelLbs) : QString()) +
                 (m_extraFuelLbs > 0 ? tl(" + EXTRA %1").arg(m_extraFuelLbs) : QString()))
            .arg(p.holdingReserveLbs).arg(required).arg(lbsToKg(required)).arg(usable).arg(signedNumber(margin)).arg(routing.fuelLbs));
    const int wind = m_enrouteWind->value();
    const DecisionPoints points = decisionPoints(p, m_distanceNm, usable - taxi - p.holdingReserveLbs, wind);
    QStringList more;
    more << tl("EQUAL TIME POINT: %1 NM / %2").arg(points.equalTimeNm).arg(formatDuration(points.equalTimeMin));
    more << (points.safeReturnNm >= m_distanceNm
                 ? tl("SAFE RETURN WITH FULL TANKS: FROM ANYWHERE ON THE ROUTE")
                 : tl("SAFE RETURN WITH FULL TANKS: UP TO %1 NM / %2").arg(points.safeReturnNm).arg(formatDuration(points.safeReturnMin)));
    const int ceiling = oneEngineCeilingFt(m_perf, m_towSpin->value() - p.climbFuelLbs, 0, m_antiIce->isChecked());
    if (ceiling > 0) more << tl("CEILING WITH ONE ENGINE: %1 ft (ISA)").arg(ceiling);
    m_summaryPoints->setText(more.join("  |  "));
    m_summaryLine3->setStyleSheet(themed(margin < 0 ? "color:" + kRed : QString("color:#005c1c")));
}

// ---- The tables -------------------------------------------------------------------------------------

void PerformanceTablesDialog::fillRunwayTable() {
    QList<TableLine> lines;
    int marked = -1;
    const bool ice = m_antiIce->isChecked();
    const auto slopeText = [](double s) { return std::abs(s) < 0.05 ? QString("-") : QString("%1%2 %").arg(s > 0 ? "+" : "").arg(s, 0, 'f', 1); };

    if (m_dep) {
        const StationWeather* wx = m_weather.find(m_dep->icao);
        for (const RunwayEnd& end : runwaysOf(*m_dep)) {
            const RunwayState state = stateOn(*m_dep, end, wx, m_depFields.surface->currentData().toString());
            for (const QString& flaps : m_perf.flapSettings()) {
                const TakeoffResult to = computeTakeoff(m_perf, m_towSpin->value(), m_depPaSpin->value(), m_oatSpin->value(), flaps, ice, end.lengthFt, state);
                if (!to.valid) continue;
                const auto limits = takeoffWeightLimits(m_perf, m_weights, m_depPaSpin->value(), m_oatSpin->value(), end.lengthFt, 0, 0, flaps, ice, state);
                const bool ok = !to.exceedsLimit;
                if (end.ident == m_depRunwayLabel && flaps == m_flapsCombo->currentText()) marked = lines.size();
                lines << TableLine{{m_depIcao + " " + end.ident, tl("TAKEOFF"), QString::number(end.lengthFt), windText(state.headwindKts),
                                    slopeText(state.slopePercent), flaps,
                                    ok ? QString("V1 %1  VR %2  V2 %3").arg(to.v1Kias).arg(to.vrKias).arg(to.v2Kias) : QString("--"),
                                    ok ? QString::number(to.fieldLengthFt) : QString("--"), ok ? signedNumber(to.runwayMarginFt) : QString("--"),
                                    limits.isEmpty() || !limits.first().lbs ? QString("--") : QString::number(limits.first().lbs),
                                    limits.isEmpty() ? QString("--") : limits.first().reason},
                                   !ok || to.runwayMarginFt < 0};
            }
        }
    }
    if (m_arr && m_ldwSpin) {
        const StationWeather* wx = m_weather.find(m_arr->icao);
        for (const RunwayEnd& end : runwaysOf(*m_arr)) {
            const RunwayState state = stateOn(*m_arr, end, wx, m_arrFields.surface->currentData().toString());
            for (const QString& flaps : m_perf.landingFlapSettings()) {
                const int pa = m_arrPaSpin->value();
                const int oat = m_arrOatSpin->value();
                const LandingResult ld = computeLanding(m_perf, m_ldwSpin->value(), pa, oat, flaps, state, end.landingDistanceFt, m_landingFactor);
                if (!ld.valid) continue;
                QList<WeightLimit> limits;
                if (m_weights.mlwLbs > 0) limits << WeightLimit{tl("STRUCTURE"), m_weights.mlwLbs};
                if (ld.weightLimitLbs) limits << WeightLimit{tl("CLIMB / BRAKES"), *ld.weightLimitLbs};
                if (const auto lbs = landingRunwayLimitLbs(m_perf, pa, oat, end.landingDistanceFt, flaps, state, m_landingFactor)) limits << WeightLimit{tl("RUNWAY"), *lbs};
                const auto lowest = std::min_element(limits.begin(), limits.end(), [](const WeightLimit& a, const WeightLimit& b) { return a.lbs < b.lbs; });
                const bool ok = ld.hasFigures();
                lines << TableLine{{m_arrIcao + " " + end.ident, tl("LANDING"), QString::number(end.landingDistanceFt), windText(state.headwindKts),
                                    slopeText(state.slopePercent), flaps,
                                    ok ? QString("VAPP %1  VREF %2").arg(ld.vappKias).arg(ld.vrefKias) : QString("--"),
                                    ok ? tl("%1 (PLAN %2)").arg(ld.distanceFt).arg(ld.planningDistanceFt) : QString("--"),
                                    ok ? signedNumber(end.landingDistanceFt - ld.planningDistanceFt) : QString("--"),
                                    lowest == limits.end() || !lowest->lbs ? QString("--") : QString::number(lowest->lbs),
                                    lowest == limits.end() ? QString("--") : lowest->reason},
                                   !ok || ld.overPlanning()};
            }
        }
    }
    showLines(m_runwayTable, lines, {0, 7, 9}, marked);
}

void PerformanceTablesDialog::fillLevelTable() {
    QList<TableLine> lines;
    int marked = -1;
    const int wind = m_enrouteWind->value();
    // The forecast at each level, moved by what was changed in the field above.
    const int shown = routeWindAt(m_forecast, m_altCombo->currentData().toInt()).value_or(RouteWind{}).headwindKts;
    const auto windAt = [&](int altitude) {
        const auto forecast = routeWindAt(m_forecast, altitude);
        return forecast ? forecast->headwindKts + wind - shown : wind;
    };
    const int usable = m_perf.usableFuelLbs;
    const FlightProfile now = computeFlightProfile(m_perf, std::max(1, m_distanceNm), m_altCombo->currentData().toInt(), m_towSpin->value(),
                                                   m_cruiseMode->currentText(), m_descentMode->currentText(), m_antiIce->isChecked(), wind);
    // What the tanks and the takeoff weight allow with the load of this mission, less the reserves.
    const int roomLbs = m_weights.mtowLbs - m_weights.bowLbs - m_payloadLbs;
    const int tripFuel = static_cast<int>(std::max(0, std::min(usable - m_perf.taxiFuelLbs, roomLbs) - now.holdingReserveLbs - m_altFuelLbs - m_extraFuelLbs) /
                                          (1.0 + m_perf.contingencyPercent / 100.0)) -
                         routingAllowance(now, m_distanceNm, m_fromRoute, wind).fuelLbs;
    for (const CruiseLevelOption& o : compareCruiseLevels(m_perf, m_distanceNm, m_towSpin->value(), std::max(0, tripFuel), m_cruiseMode->currentText(),
                                                          m_descentMode->currentText(), m_antiIce->isChecked(), windAt)) {
        QStringList best;
        if (o.leastFuel) best << tl("FUEL");
        if (o.leastTime) best << tl("TIME");
        if (o.profile.cruiseNm <= 0) best << tl("TOO HIGH FOR THIS DISTANCE");
        if (o.altitudeFt == m_altCombo->currentData().toInt()) marked = lines.size();
        lines << TableLine{{levelLabel(o.altitudeFt), formatDuration(o.profile.totalFlightMin), QString::number(o.profile.tripFuelLbs),
                            QString::number(o.profile.cruiseNm), QString::number(o.profile.cruiseKtas), windText(o.headwindKts),
                            QString::number(o.profile.cruiseKtas - o.headwindKts),
                            QString::number(o.profile.climbTopFpm), QString::number(o.rangeNm), best.join(" + ")}, o.profile.cruiseNm <= 0};
    }
    showLines(m_levelTable, lines, {0, 2}, marked);
}

void PerformanceTablesDialog::fillGradientTable() {
    QList<TableLine> lines;
    const bool ice = m_antiIce->isChecked();
    const auto add = [&](const QString& name, const QString& segment, const QString& flaps, int altitudeFt, int oatC, int weightLbs) {
        const auto percent = climbGradientPercent(m_perf, segment, altitudeFt, oatC, weightLbs, ice, flaps);
        lines << TableLine{{name, flaps.isEmpty() ? QString("-") : flaps, QString::number(altitudeFt), QString::number(oatC), QString::number(weightLbs),
                            percent ? QString("%1 %").arg(*percent, 0, 'f', 1) : tl("no figure"),
                            percent ? QString::number(gradientFtPerNm(*percent)) : QString("--")}, !percent || *percent < 0.0};
    };
    for (const QString& flaps : m_perf.flapSettings()) {
        add(tl("AFTER TAKEOFF"), "second", flaps, m_depPaSpin->value(), m_oatSpin->value(), m_towSpin->value());
    }
    const FlightProfile p = computeFlightProfile(m_perf, std::max(1, m_distanceNm), m_altCombo->currentData().toInt(), m_towSpin->value(),
                                                 m_cruiseMode->currentText(), m_descentMode->currentText(), ice);
    const int enrouteLbs = m_towSpin->value() - p.climbFuelLbs;
    for (int altitude = 5000; altitude <= m_altCombo->currentData().toInt() + 4000; altitude += 5000) {
        if (climbGradientPercent(m_perf, "enroute", altitude, isaTemperatureC(altitude), enrouteLbs, ice)) {
            add(tl("ENROUTE (ISA)"), "enroute", {}, altitude, isaTemperatureC(altitude), enrouteLbs);
        }
    }
    if (m_ldwSpin) add(tl("GO-AROUND"), "approach", {}, m_arrPaSpin->value(), m_arrOatSpin->value(), m_ldwSpin->value());
    showLines(m_gradientTable, lines, {0, 5}, -1);
}

void PerformanceTablesDialog::fillTakeoffTable() {
    // The charts of one pressure altitude: the next higher one, as in the calculation.
    const QString surface = m_depFields.surface->currentData().toString();
    const bool wetChart = surface == kWetRunway && std::any_of(m_perf.takeoff.begin(), m_perf.takeoff.end(),
                                                               [](const TakeoffRow& r) { return r.runway == kWetRunway; });
    const auto shown = [&](const TakeoffRow& r) {
        return r.antiIce == m_antiIce->isChecked() && r.runway == (wetChart ? kWetRunway : kDryRunway) && r.flaps == m_flapsCombo->currentText();
    };
    int altitude = std::numeric_limits<int>::max();
    int highest = std::numeric_limits<int>::min();
    for (const TakeoffRow& r : m_perf.takeoff) {
        if (!shown(r)) continue;
        if (r.pressureAltFt >= m_depPaSpin->value()) altitude = std::min(altitude, r.pressureAltFt);
        highest = std::max(highest, r.pressureAltFt);
    }
    altitude = std::min(altitude, highest);
    QList<TakeoffRow> rows;
    QList<TableLine> lines;
    for (const TakeoffRow& r : m_perf.takeoff) {
        if (r.pressureAltFt != altitude || !shown(r)) continue;
        rows << r;
        const bool none = r.fieldLengthFt <= 0;
        const auto figure = [](int v) { return v <= 0 ? QString("--") : QString::number(v); };
        lines << TableLine{{r.pressureAltFt == 0 ? tl("SL (0)") : QString::number(r.pressureAltFt), QString("%1 C").arg(r.oatC),
                            QString::number(r.weightLbs), figure(r.v1Kias), figure(r.vrKias), figure(r.v2Kias),
                            figure(r.fieldLengthFt), figure(r.fieldTw10Ft), figure(r.fieldHw10Ft), figure(r.fieldHw20Ft), figure(r.fieldHw30Ft),
                            r.flaps, onOff(r.antiIce), r.runway.toUpper()}, none};
    }
    const int marked = nearestIndex(rows, [&](const TakeoffRow& r) {
        return std::abs(r.oatC - m_oatSpin->value()) * 1000 + std::abs(r.weightLbs - m_towSpin->value());
    });
    showLines(m_takeoffTable, lines, {0, 3, 4, 5, 6}, marked);
}

void PerformanceTablesDialog::fillLandingTable() {
    int altitude = std::numeric_limits<int>::max();
    int highest = std::numeric_limits<int>::min();
    for (const LandingRow& r : m_perf.landing) {
        if (r.pressureAltFt >= m_arrPaSpin->value()) altitude = std::min(altitude, r.pressureAltFt);
        highest = std::max(highest, r.pressureAltFt);
    }
    altitude = std::min(altitude, highest);
    QList<LandingRow> rows;
    QList<TableLine> lines;
    for (const LandingRow& r : m_perf.landing) {
        if (r.pressureAltFt != altitude || r.flaps != m_landingFlaps->currentText()) continue;
        rows << r;
        const auto figure = [](int v) { return v <= 0 ? QString("--") : QString::number(v); };
        lines << TableLine{{r.pressureAltFt == 0 ? tl("SL (0)") : QString::number(r.pressureAltFt), QString("%1 C").arg(r.oatC),
                            QString::number(r.weightLbs), figure(r.vappKias), figure(r.vrefKias), figure(r.distanceFt), figure(r.distanceTw10Ft),
                            figure(r.distanceHw10Ft), figure(r.distanceHw20Ft), figure(r.distanceHw30Ft), r.flaps}, r.distanceFt <= 0};
    }
    showLines(m_landingTable, lines, {0, 3, 4, 5}, nearestIndex(rows, [&](const LandingRow& r) {
        return std::abs(r.oatC - m_arrOatSpin->value()) * 1000 + std::abs(r.weightLbs - m_ldwSpin->value());
    }));
}

void PerformanceTablesDialog::fillClimbTable() {
    QList<ClimbRow> rows;
    QList<TableLine> lines;
    for (const ClimbRow& r : m_perf.climb) {
        if (r.antiIce != m_antiIce->isChecked()) continue;
        rows << r;
        lines << TableLine{{QString::number(r.altitudeFt), numberOrDash(r.kias), QString::number(r.weightLbs),
                            QString::number(r.minutes), QString::number(r.nm), QString::number(r.fuelLbs),
                            QString::number(r.fpm), onOff(r.antiIce)}};
    }
    const int altFt = m_altCombo->currentData().toInt();
    showLines(m_climbTable, lines, {0}, nearestIndex(rows, [&](const ClimbRow& r) {
        return std::abs(r.altitudeFt - altFt) * 10 + std::abs(r.weightLbs - m_towSpin->value());
    }));
}

void PerformanceTablesDialog::fillCruiseTable() {
    const double ice = m_antiIce->isChecked() ? m_perf.antiIceFuelFactor : 1.0;
    QList<TableLine> lines;
    for (const CruiseRow& r : m_perf.cruise) {
        lines << TableLine{{levelLabel(r.altitudeFt), QString::number(r.weightLbs), r.mode, numberOrDash(r.n1, 1),
                            QString::number(std::lround(r.fuelFlowLph * ice)), numberOrDash(r.kias), numberOrDash(r.mach, 2),
                            QString::number(r.ktas), QString::number(r.nmPer100LbHw50 / ice, 'f', 1),
                            QString::number(r.nmPer100Lb / ice, 'f', 1), QString::number(r.nmPer100LbTw50 / ice, 'f', 1)}};
    }
    const int altFt = m_altCombo->currentData().toInt();
    const int midCruiseLbs = m_towSpin->value() - m_perf.typicalLoadLbs / 4;
    showLines(m_cruiseTable, lines, {0, 4, 7}, nearestIndex(m_perf.cruise, [&](const CruiseRow& r) {
        return (r.mode == m_cruiseMode->currentText() ? 0 : 100'000'000) + std::abs(r.altitudeFt - altFt) * 10 +
               std::abs(r.weightLbs - midCruiseLbs);
    }));
}

void PerformanceTablesDialog::fillDescentTable() {
    QList<DescentRow> rows;
    QList<TableLine> lines;
    for (const DescentRow& r : m_perf.descent) {
        if (r.mode != m_descentMode->currentText() || r.antiIce != m_antiIce->isChecked()) continue;
        rows << r;
        lines << TableLine{{QString::number(r.altitudeFt), QString::number(r.kias), r.mode, QString::number(r.weightLbs),
                            QString::number(r.minutes, 'f', 1), QString::number(r.nm), QString::number(r.fuelLbs), onOff(r.antiIce)}};
    }
    const int altFt = m_altCombo->currentData().toInt();
    const int weight = m_towSpin->value() - m_perf.typicalLoadLbs / 2;
    showLines(m_descentTable, lines, {0}, nearestIndex(rows, [&](const DescentRow& r) {
        return std::abs(r.altitudeFt - altFt) * 10 + std::abs(r.weightLbs - weight);
    }));
}

void PerformanceTablesDialog::fillHoldingTable() {
    QList<HoldingRow> rows;
    QList<TableLine> lines;
    for (const HoldingRow& r : m_perf.holding) {
        if (r.antiIce != m_antiIce->isChecked()) continue;
        rows << r;
        lines << TableLine{{r.altitudeFt == 0 ? tl("SL (0)") : QString::number(r.altitudeFt), QString::number(r.weightLbs),
                            QString::number(r.kias), QString::number(r.fuelFlowLph), onOff(r.antiIce)}};
    }
    const int weight = m_towSpin->value() - m_perf.typicalLoadLbs / 2;
    showLines(m_holdingTable, lines, {0, 3}, nearestIndex(rows, [&](const HoldingRow& r) {
        return std::abs(r.altitudeFt - kHoldingReserveAltitudeFt) * 10 + std::abs(r.weightLbs - weight);
    }));
}

} // namespace apron
