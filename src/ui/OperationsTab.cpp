#include "OperationsTab.h"
#include "FleetScheduleWidget.h"
#include "MissionActions.h"
#include "RecordTable.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/MissionFilterProxyModel.h"
#include "app/MissionTableModel.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/NextStep.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace apron {

OperationsTab::OperationsTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Compact sunken counter strip
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);

    auto addStat = [&](const QString& label, QLabel** valPtr) {
        auto* frame = new QFrame(this);
        frame->setFrameStyle(QFrame::Panel | QFrame::Sunken);
        frame->setStyleSheet(themed("QFrame { background:#ffffff; }"));
        auto* lay = new QHBoxLayout(frame);
        lay->setContentsMargins(8, 3, 8, 3);
        lay->setSpacing(6);
        auto* k = new QLabel(label, frame);
        k->setStyleSheet(themed("color:#222222; font-weight:bold; font-size:11px;"));
        auto* v = new QLabel("0", frame);
        v->setStyleSheet(themed("color:#0a246a; font-family:'Courier New',monospace; font-weight:bold; font-size:14px;"));
        lay->addWidget(k);
        lay->addWidget(v);
        *valPtr = v;
        topBar->addWidget(frame);
    };

    addStat(tl("ACTIVE MISSIONS:"), &m_statActive);
    addStat(tl("SCHEDULED PAX:"), &m_statPax);
    addStat(tl("PAYLOAD FLIGHTS:"), &m_statPayload);
    addStat(tl("AIRPORTS:"), &m_statAirports);
    addStat(tl("FLEET:"), &m_statFleet);
    addStat(tl("ALERTS:"), &m_statAlerts);
    addStat(tl("MX DUE:"), &m_statMaint);
    m_statAlerts->setToolTip(tl("Danger / warning alerts on active missions"));
    m_statMaint->setToolTip(tl("Maintenance items overdue or due soon across the fleet"));
    topBar->addStretch();
    auto* weekMode = new QPushButton(tl("Week View"), this);
    weekMode->setCheckable(true);
    weekMode->setToolTip(tl("Shows a week of the fleet instead of the list."));
    topBar->addWidget(weekMode);

    root->addLayout(topBar);

    // Operations Board Data Grid (QTableView + MissionFilterProxyModel)
    m_proxy = new MissionFilterProxyModel(this);
    m_proxy->setSourceModel(m_controller->missionModel());

    m_table = new RecordTable(m_proxy, MissionTableModel::MissionIdRole, MissionTableModel::ColEtd, this);
    m_actions = new MissionActions(m_table);
    auto* views = new QStackedWidget(this);
    views->addWidget(m_table);
    views->addWidget(buildWeekView());
    root->addWidget(views, 1);
    connect(weekMode, &QPushButton::toggled, views, [views](bool on) { views->setCurrentIndex(on ? 1 : 0); });

    connect(m_table, &RecordTable::selectedRecordChanged, this, &OperationsTab::updateInspector);
    connect(m_table, &RecordTable::recordOpened, m_actions, &MissionActions::openBriefingRequested);

    // Selected Mission Inspector Pane (pure Qt widgets, zero HTML)
    auto* inspBox = new QGroupBox(tl("Selected Mission Summary"), this);
    auto* inspLay = new QVBoxLayout(inspBox);
    inspLay->setContentsMargins(8, 6, 8, 6);
    inspLay->setSpacing(6);

    auto* inspTop = new QHBoxLayout();
    m_inspHeader = new QLabel(tl("No mission selected."), inspBox);
    m_inspHeader->setStyleSheet(themed("color:#0a246a; font-family:'Courier New',monospace; font-weight:bold;"));
    auto* more = new QMenu(inspBox);
    more->addActions({m_actions->nextLeg, m_actions->duplicate, m_actions->repeat, m_actions->departureTimes, m_actions->fuelStop, m_actions->atcPlan, m_actions->setUpInSim, m_actions->routeWeather, m_actions->performanceTables});
    more->addSeparator();
    more->addAction(m_actions->remove);

    inspTop->addWidget(m_inspHeader);
    inspTop->addStretch();
    inspTop->addWidget(makeButton(m_actions->briefing, inspBox, "font-weight:bold;"));
    inspTop->addWidget(makeButton(m_actions->edit, inspBox));
    inspTop->addWidget(makeMenuButton(tl("More"), more, inspBox));
    inspLay->addLayout(inspTop);

    auto* next = new QHBoxLayout();
    m_nextStep = new QLabel(inspBox);
    m_nextStep->setTextFormat(Qt::PlainText);
    m_nextStep->setWordWrap(true);
    m_nextStep->setStyleSheet(themed("font-weight:bold;"));
    m_btnNextStep = new QPushButton(inspBox);
    connect(m_btnNextStep, &QPushButton::clicked, this, &OperationsTab::doNextStep);
    next->addWidget(m_btnNextStep);
    next->addWidget(m_nextStep, 1);
    inspLay->addLayout(next);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(18);

    auto makeColForm = [&](QFormLayout** outForm) {
        auto* f = new QFormLayout();
        f->setContentsMargins(0, 0, 0, 0);
        f->setVerticalSpacing(3);
        f->setHorizontalSpacing(8);
        cols->addLayout(f, 1);
        *outForm = f;
    };

    auto addField = [&](QFormLayout* form, const QString& key, QLabel** valOut) {
        auto* k = new QLabel(key, inspBox);
        k->setStyleSheet(themed("font-weight:bold; color:#333333;"));
        auto* v = new QLabel("-", inspBox);
        v->setTextFormat(Qt::PlainText);
        v->setWordWrap(true);
        form->addRow(k, v);
        *valOut = v;
    };

    QFormLayout* f1 = nullptr;
    QFormLayout* f2 = nullptr;
    QFormLayout* f3 = nullptr;
    makeColForm(&f1);
    makeColForm(&f2);
    makeColForm(&f3);

    addField(f1, tl("Departure:"), &m_inspDep);
    addField(f1, tl("Arrival:"), &m_inspArr);
    addField(f1, tl("Crew:"), &m_inspCrew);

    addField(f2, tl("Aircraft:"), &m_inspAircraft);
    addField(f2, tl("Passengers:"), &m_inspPax);
    addField(f2, tl("Payload:"), &m_inspPayload);

    addField(f3, tl("Dep FBO:"), &m_inspDepFbo);
    addField(f3, tl("Arr FBO:"), &m_inspArrFbo);
    addField(f3, tl("Ops Notes:"), &m_inspNotes);
    addField(f1, tl("Weather:"), &m_inspWeather);
    addField(f2, tl("Alerts:"), &m_inspAlerts);

    inspLay->addLayout(cols);
    root->addWidget(inspBox);

    auto* refresh = new RefreshWhenShown(this, [this]() { onDataChanged(); });
    connect(m_controller, &DispatchController::dataChanged, refresh, &RefreshWhenShown::request);
    refresh->request();
}

QWidget* OperationsTab::buildWeekView() {
    auto* week = new QWidget(this);
    auto* lay = new QVBoxLayout(week);
    lay->setContentsMargins(0, 0, 0, 0);
    m_schedule = new FleetScheduleWidget(m_controller);

    auto* bar = new QHBoxLayout();
    auto* earlier = new QPushButton(tl("< Earlier"), week);
    auto* now = new QPushButton(tl("This Week"), week);
    auto* later = new QPushButton(tl("Later >"), week);
    connect(earlier, &QPushButton::clicked, m_schedule, [this]() { m_schedule->setFirstDay(m_schedule->firstDay().addDays(-7)); });
    connect(now, &QPushButton::clicked, m_schedule, &FleetScheduleWidget::showThisWeek);
    connect(later, &QPushButton::clicked, m_schedule, [this]() { m_schedule->setFirstDay(m_schedule->firstDay().addDays(7)); });
    for (QPushButton* b : {earlier, now, later}) bar->addWidget(b);
    bar->addSpacing(12);
    auto* rows = new QComboBox(week);
    rows->addItems({tl("By Aircraft"), tl("By Pilot")});
    connect(rows, &QComboBox::currentIndexChanged, m_schedule, [this](int i) { m_schedule->setByPilot(i == 1); });
    bar->addWidget(rows);
    bar->addSpacing(12);
    auto* help = new QLabel(tl("Drag a draft or a scheduled mission to another time or aircraft. Red frame: danger alert. Dashed frame: draft."), week);
    help->setMinimumWidth(80); // may be cut on a narrow window
    bar->addWidget(help);
    bar->addStretch();
    lay->addLayout(bar);

    auto* scroll = new QScrollArea(week);
    scroll->setWidget(m_schedule);
    scroll->setWidgetResizable(true);
    lay->addWidget(scroll, 1);

    connect(m_schedule, &FleetScheduleWidget::missionSelected, m_table, &RecordTable::selectId);
    connect(m_schedule, &FleetScheduleWidget::missionMoved, this, &OperationsTab::moveMission);
    connect(m_schedule, &FleetScheduleWidget::missionOpened, m_actions, &MissionActions::openBriefingRequested);
    m_schedule->addActions(m_table->actions());
    m_schedule->setContextMenuPolicy(Qt::ActionsContextMenu);
    return week;
}

void OperationsTab::moveMission(const QString& missionId, const QString& aircraftId, const QDateTime& departureUtc) {
    auto m = m_controller->findMission(missionId);
    if (!m) return;
    const Mission before = *m; // the legs after it are found by the time it left before
    m->aircraftId = aircraftId;
    m->departureDateTimeUtc = departureUtc.toString("yyyy-MM-ddTHH:mm");
    QString error;
    if (!m_controller->saveMission(*m, &error)) {
        QMessageBox::warning(this, tl("Mission Not Moved"), error);
        return;
    }
    const Aircraft* ac = m_controller->findAircraft(aircraftId);
    emit m_controller->statusMessage(tl("MISSION %1 MOVED: %2, %3. CTRL+Z BRINGS IT BACK.")
                                         .arg(m->missionCode, formatUtcDateTime(m->departureDateTimeUtc), ac ? ac->tailNumber : tl("no aircraft")));
    emit missionRescheduled(before, *m);
}

void OperationsTab::onDataChanged() {
    const AppData& data = m_controller->data();
    const OpsStats stats = m_controller->computeOpsStats();

    m_statActive->setText(QString::number(stats.activeMissions));
    m_statPax->setText(QString::number(stats.totalPax));
    m_statPayload->setText(QString("%1 (%2)").arg(stats.withPayload).arg(loadText(stats.activeCargoKg)));
    m_statAirports->setText(QString::number(data.airports.size()));
    m_statFleet->setText(QString::number(data.aircraft.size()));
    m_statAlerts->setText(stats.dangerCount > 0
                              ? QString("%1 DANGER / %2").arg(stats.dangerCount).arg(stats.alertCount)
                              : QString::number(stats.alertCount));
    m_statAlerts->setStyleSheet(themed(QString("color:%1; font-family:'Courier New',monospace; font-weight:bold; font-size:14px;")
                                    .arg(stats.dangerCount > 0 ? "#a80000" : (stats.alertCount > 0 ? "#8a5a00" : "#0a246a"))));
    m_statMaint->setText(QString::number(stats.maintenanceDue));
    m_statMaint->setStyleSheet(themed(QString("color:%1; font-family:'Courier New',monospace; font-weight:bold; font-size:14px;")
                                   .arg(stats.maintenanceDue > 0 ? "#8a5a00" : "#0a246a")));

    m_table->fitColumns();
    m_schedule->refresh();
    updateInspector();
}

void OperationsTab::doNextStep() {
    const auto m = m_controller->findMission(m_table->selectedId());
    if (!m) return;
    const NextStep step = nextStepOf(*m, m_controller->inputsFor(*m), m_controller->computeMetrics(*m), QDateTime::currentDateTimeUtc());
    switch (step.action) {
        case NextStep::Edit: m_actions->edit->trigger(); break;
        case NextStep::FetchWeather: m_controller->fetchWeather(m->id); break;
        case NextStep::ChangeStatus: emit statusChangeRequested(m->id, step.status); break;
        case NextStep::PostFlight: emit postFlightRequested(m->id); break;
        case NextStep::Debrief: emit debriefRequested(m->id); break;
        case NextStep::Nothing: break;
    }
}

void OperationsTab::updateInspector() {
    m_schedule->setSelected(m_table->selectedId());
    const auto sel = m_controller->findMission(m_table->selectedId());
    if (!sel) {
        m_inspHeader->setText(tl("No mission selected."));
        for (auto* lbl : {m_inspDep, m_inspArr, m_inspCrew, m_inspAircraft, m_inspPax, m_inspPayload,
                          m_inspDepFbo, m_inspArrFbo, m_inspNotes, m_inspAlerts, m_inspWeather}) {
            lbl->setText("-");
        }
        m_nextStep->clear();
        m_btnNextStep->hide();
        return;
    }

    const Airport* dep = m_controller->findAirport(sel->departureAirportId);
    const Airport* arr = m_controller->findAirport(sel->arrivalAirportId);
    const Airport* alt = m_controller->findAirport(sel->alternateAirportId);
    const Aircraft* ac = m_controller->findAircraft(sel->aircraftId);
    const MissionMetrics* cached = m_controller->metricsFor(sel->id);
    const MissionMetrics met = cached ? *cached : m_controller->computeMetrics(*sel);

    const NextStep step = nextStepOf(*sel, m_controller->inputsFor(*sel), met, QDateTime::currentDateTimeUtc());
    m_nextStep->setText(tl("Next: ") + step.text);
    m_btnNextStep->setText(step.button);
    m_btnNextStep->setVisible(step.action != NextStep::Nothing);

    m_inspHeader->setText(
        tl("MISSION %1  (%2 -> %3%4)  |  %5 NM  |  ETE %6  |  FUEL: %7")
            .arg(sel->missionCode, dep ? dep->icao : "----", arr ? arr->icao : "----",
                 alt ? tl(" / ALT %1").arg(alt->icao) : "")
            .arg(met.distanceNm)
            .arg(formatDuration(met.estimatedMinutes))
            .arg(met.fuel.available ? weightText(met.fuel.totalRequiredLbs) : tl("TBD")));

    m_inspDep->setText(dep ? QString("%1 - %2 (%3)").arg(dep->icao, dep->name, dep->city) : tl("Unassigned"));
    m_inspArr->setText(
        arr ? QString("%1 - %2 (%3)%4")
                  .arg(arr->icao, arr->name, arr->city,
                       alt ? tl(" | ALT: %1 (+%2 NM)").arg(alt->icao).arg(met.alternateDistanceNm) : "")
            : tl("Unassigned"));
    m_inspCrew->setText(sel->firstOfficerName.isEmpty()
                            ? tl("PIC %1 (Single-Pilot)")
                                  .arg(sel->captainName.isEmpty() ? tl("TBD") : sel->captainName)
                            : tl("PIC %1 / SIC %2")
                                  .arg(sel->captainName.isEmpty() ? tl("TBD") : sel->captainName,
                                       sel->firstOfficerName));

    m_inspAircraft->setText(ac ? QString("%1 (%2)").arg(ac->tailNumber, ac->model) : tl("Unassigned"));

    QStringList paxNames;
    for (const auto& p : sel->passengers) paxNames << p.fullName;
    m_inspPax->setText(paxNames.isEmpty()
                           ? tl("0 PAX (Ferry / Cargo)")
                           : QString("%1 PAX (%2)").arg(paxNames.size()).arg(paxNames.join(", ")));

    m_inspPayload->setText(sel->payload.hasPayload
                               ? QString("%1 (%2)")
                                     .arg(sel->payload.description.isEmpty() ? tl("Cargo") : sel->payload.description)
                                     .arg(loadText(met.cargoWeightKg))
                               : tl("None (Baggage: %1)").arg(loadText(met.baggageWeightKg)));

    const QString depFbo = !sel->departureFbo.isEmpty() ? sel->departureFbo : (dep ? dep->fboName : "");
    const QString arrFbo = !sel->arrivalFbo.isEmpty() ? sel->arrivalFbo : (arr ? arr->fboName : "");
    m_inspDepFbo->setText(depFbo.isEmpty() ? tl("TBD") : depFbo);
    m_inspArrFbo->setText(arrFbo.isEmpty() ? tl("TBD") : arrFbo);
    const QString routePrefix = routeFitsAirports(sel->proposedRoute, dep, arr) && !sel->proposedRoute.routeString.trimmed().isEmpty()
        ? tl("[ROUTE: %1] ").arg(sel->proposedRoute.routeString)
        : "";
    m_inspNotes->setText(routePrefix + (sel->operationalNotes.isEmpty() ? "-" : sel->operationalNotes));

    QStringList alertLines;
    for (const auto& a : met.alerts) {
        if (a.level == AlertLevel::Info) continue;
        alertLines << QString("%1 %2").arg(a.level == AlertLevel::Danger ? "[DANGER]" : tl("[WARN]"), a.title);
    }
    m_inspAlerts->setText(alertLines.isEmpty() ? tl("None") : alertLines.join("\n"));
    m_inspAlerts->setStyleSheet(themed(met.countAlerts(AlertLevel::Danger) > 0 ? "color:#a80000; font-weight:bold;"
                                : (alertLines.isEmpty() ? "color:#005c1c;" : "color:#8a5a00;")));

    if (sel->weather.stations.isEmpty()) {
        m_inspWeather->setText(tl("Not fetched (Edit > Weather)"));
    } else {
        QStringList wx;
        for (const auto& st : sel->weather.stations) {
            wx << QString("%1 %2 %3").arg(st.icao, st.flightCategory.isEmpty() ? "---" : st.flightCategory, formatWind(st));
        }
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto age = weatherAgeMinutes(sel->weather, now);
        m_inspWeather->setText(wx.join(" | ") +
                               (age.has_value()
                                    ? tl("  --  fetched %1, %2%3%4")
                                          .arg(formatUtcDateTime(sel->weather.fetchedAtUtc),
                                               formatAgeAgo(*age).toLower(),
                                               isWeatherStale(sel->weather, now) ? tl(" (stale)") : "",
                                               sel->weather.source.isEmpty() ? QString() : ", " + sel->weather.source)
                                    : QString()));
    }
}

} // namespace apron
