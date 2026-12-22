#include "BriefingTab.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "domain/AviationCalc.h"
#include "printing/BriefingDocument.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPageSize>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace apron {

BriefingTab::BriefingTab(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    bar->addWidget(new QLabel("Mission:", this));

    m_missionPicker = new QComboBox(this);
    m_missionPicker->setMinimumWidth(260);
    bar->addWidget(m_missionPicker);

    bar->addStretch();

    m_btnStatus = new QToolButton(this);
    m_btnStatus->setText("Flight Status");
    m_btnStatus->setPopupMode(QToolButton::InstantPopup);
    m_btnStatus->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_btnStatus->setStyleSheet("QToolButton { font-weight:bold; color:#005c1c; padding:3px 8px; }");
    m_statusMenu = new QMenu(m_btnStatus);
    m_btnStatus->setMenu(m_statusMenu);

    const auto addAction = [this](const QString& text, auto run) {
        auto* action = new QAction(text, this);
        connect(action, &QAction::triggered, this, run);
        return action;
    };
    const auto addMissionAction = [this, addAction](const QString& text, void (BriefingTab::*signal)(const QString&)) {
        return addAction(text, [this, signal]() {
            if (const auto m = currentMission()) emit (this->*signal)(m->id);
        });
    };
    m_actWeather = addAction("Fetch Weather", [this]() { fetchWeather(); });
    m_actEdit = addMissionAction("Edit...", &BriefingTab::editMissionRequested);
    m_actPrint = addAction("Print...", [this]() { triggerPrint(); });
    m_actPdf = addAction("Export PDF...", [this]() { triggerExportPdf(); });
    m_actPostFlight = addMissionAction("Post-Flight...", &BriefingTab::postFlightRequested);
    m_actCharts = addMissionAction("Weather Charts...", &BriefingTab::openRouteWeatherRequested);
    m_actCharts->setToolTip("Route map, significant weather, winds and the route from the side, to look at or to print.\n"
                            "They are apart from the briefing.");
    m_actTables = addMissionAction("Performance Tables...", &BriefingTab::openPerformanceTablesRequested);
    m_actLittleNavmap = addMissionAction("Plan in Little Navmap", &BriefingTab::planInLittleNavmapRequested);
    m_actLittleNavmap->setToolTip("Opens Little Navmap with this mission's airports, the briefing's runways (planned, else for\n"
                                  "the wind) and its route. Calculate the route there, save it, then attach it here.");
    m_actLoadLnm = addMissionAction("Attach Little Navmap Route (.lnmpln)...", &BriefingTab::loadLnmRouteRequested);
    m_actSimBrief = addMissionAction("Plan in SimBrief...", &BriefingTab::planInSimBriefRequested);
    m_actSimBrief->setToolTip("Opens SimBrief in your browser, filled in from this mission: airports, aircraft, time,\n"
                              "route, level, runways, passengers and zero-fuel weight. Check it and generate the plan there.");
    m_actGetSimBrief = addMissionAction("Get the SimBrief Plan", &BriefingTab::getSimBriefPlanRequested);
    m_actGetSimBrief->setToolTip("Takes your latest SimBrief plan into this mission: route, level, runways, alternate and\n"
                                 "departure time, with SimBrief's figures in the notes. Refused when it is for other airports.");
    m_actCopy = addAction("Copy as Text", [this]() { copyPlainText(); });
    auto* teletype = new QAction("Show as Teletype / ACARS Text", this);
    teletype->setCheckable(true);
    connect(teletype, &QAction::toggled, this, [this](bool on) {
        m_rawTextMode = on;
        renderBriefing();
    });

    auto* more = new QMenu(this);
    more->addActions({m_actPostFlight, m_actTables, m_actSimBrief, m_actGetSimBrief, m_actLittleNavmap, m_actLoadLnm});
    more->addSeparator();
    more->addActions({m_actCopy, teletype});
    more->addAction("Larger Text", this, [this]() { m_viewer->zoomIn(1); });
    more->addAction("Smaller Text", this, [this]() { m_viewer->zoomOut(1); });

    bar->addWidget(m_btnStatus);
    bar->addWidget(makeButton(m_actWeather, this));
    bar->addWidget(makeButton(m_actCharts, this));
    bar->addWidget(makeButton(m_actEdit, this));
    bar->addWidget(makeButton(m_actPrint, this));
    bar->addWidget(makeButton(m_actPdf, this));
    bar->addWidget(makeMenuButton("More", more, this));
    root->addLayout(bar);

    m_stateLine = new QLabel(this);
    m_stateLine->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_stateLine->setStyleSheet("background:#ffffff; font-family:'Courier New',monospace; font-size:11px; padding:2px 6px;");
    root->addWidget(m_stateLine);

    m_viewer = new QTextEdit(this);
    m_viewer->setReadOnly(true);
    m_viewer->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the sheet always wraps to the width
    m_viewer->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_viewer->setStyleSheet("QTextEdit { background: #ffffff; color: #000000; }");
    root->addWidget(m_viewer, 1);

    connect(m_missionPicker, &QComboBox::currentIndexChanged, this, [this]() {
        m_selectedMissionId = m_missionPicker->currentData().toString();
        renderBriefing();
    });

    m_wxAgeTimer = new QTimer(this);
    m_wxAgeTimer->setInterval(60 * 1000);
    connect(m_wxAgeTimer, &QTimer::timeout, this, &BriefingTab::updateStateLine);
    m_wxAgeTimer->start();

    m_refresh = new RefreshWhenShown(this, [this]() { onDataChanged(); });
    connect(m_controller, &DispatchController::dataChanged, m_refresh, &RefreshWhenShown::request);
    connect(m_controller, &DispatchController::weatherUpdated, this, [this](const QString& id, const QString&) {
        if (id == m_weatherPendingId) m_weatherPendingId.clear();
        m_refresh->request();
    });
    connect(m_controller, &DispatchController::weatherFailed, this, [this](const QString& id, const QString&) {
        if (id == m_weatherPendingId) m_weatherPendingId.clear();
        m_refresh->request();
    });
    m_refresh->request();
}

BriefingTab::~BriefingTab() {
    if (m_viewer) {
        m_viewer->setDocument(nullptr);
    }
}

void BriefingTab::onDataChanged() {
    const auto& missions = m_controller->data().missions;
    m_missionPicker->blockSignals(true);
    m_missionPicker->clear();
    int targetIdx = 0;
    for (int i = 0; i < missions.size(); ++i) {
        const auto& m = missions[i];
        const QString label = QString("%1 - %2 [%3]")
                                  .arg(m.missionCode,
                                       m.title.isEmpty() ? m.flightType : m.title,
                                       toString(m.status).toUpper());
        m_missionPicker->addItem(label, m.id);
        if (m.id == m_selectedMissionId) targetIdx = i;
    }
    if (!missions.isEmpty()) {
        m_missionPicker->setCurrentIndex(targetIdx);
        m_selectedMissionId = m_missionPicker->currentData().toString();
    } else {
        m_selectedMissionId.clear();
    }
    m_missionPicker->blockSignals(false);
    renderBriefing();
}

void BriefingTab::selectMission(const QString& missionId) {
    if (m_selectedMissionId == missionId) return; // a saved change refreshes the tab by itself
    m_selectedMissionId = missionId;
    m_refresh->request();
}

std::optional<Mission> BriefingTab::currentMission() const {
    if (auto found = m_controller->findMission(m_selectedMissionId)) {
        return found;
    }
    const auto& missions = m_controller->data().missions;
    if (!missions.isEmpty()) return missions.first();
    return std::nullopt;
}

void BriefingTab::rebuildStatusMenu(const std::optional<Mission>& m) {
    m_statusMenu->clear();
    if (!m) {
        m_btnStatus->setEnabled(false);
        return;
    }
    const QList<MissionStatus> next = m_controller->allowedTransitionsFor(m->id);
    for (MissionStatus to : next) {
        if (to == MissionStatus::Completed) {
            QAction* act = m_statusMenu->addAction(transitionActionLabel(m->status, to));
            const QString id = m->id;
            connect(act, &QAction::triggered, this, [this, id]() { emit postFlightRequested(id); });
            continue;
        }
        QAction* act = m_statusMenu->addAction(transitionActionLabel(m->status, to));
        const QString id = m->id;
        connect(act, &QAction::triggered, this, [this, id, to]() { emit statusChangeRequested(id, to); });
    }
    m_btnStatus->setEnabled(!next.isEmpty());
    m_btnStatus->setText(QString("Status: %1").arg(toString(m->status)));
}

void BriefingTab::fetchWeather() {
    const auto m = currentMission();
    if (!m) return;
    m_weatherPendingId = m->id;
    m_actWeather->setEnabled(false);
    m_actWeather->setText("Fetching...");
    m_controller->fetchWeather(m->id);
}

void BriefingTab::renderBriefing() {
    const auto m = currentMission();
    const bool has = m.has_value();
    m_actLoadLnm->setEnabled(has);
    m_actSimBrief->setEnabled(has);
    m_actGetSimBrief->setEnabled(has);
    m_actLittleNavmap->setEnabled(has);
    m_actCharts->setEnabled(has);
    m_actEdit->setEnabled(has);
    m_actCopy->setEnabled(has);
    m_actPrint->setEnabled(has);
    m_actPdf->setEnabled(has);
    const bool fetching = has && m_weatherPendingId == m->id;
    m_actWeather->setEnabled(has && !fetching);
    m_actWeather->setText(fetching ? "Fetching..." : "Fetch Weather");
    m_actPostFlight->setEnabled(has && (m->status == MissionStatus::Released || m->status == MissionStatus::InFlight ||
                                        m->status == MissionStatus::Completed));
    m_actPostFlight->setText(has && m->postFlight.recorded ? "Edit Post-Flight..." : "Post-Flight...");
    rebuildStatusMenu(m);

    if (!m) {
        m_actTables->setVisible(false);
        m_currentDoc.reset();
        m_stateLineBase.clear();
        m_shownWeather = {};
        m_stateLine->setText("-");
        m_actWeather->setToolTip("Download METAR and TAF for departure, arrival and alternate.");
        m_viewer->setPlainText("No missions available. Create a mission first to generate its briefing.");
        return;
    }

    const MissionInputs inputs = m_controller->inputsFor(*m);
    const MissionMetrics* cached = m_controller->metricsFor(m->id);
    const MissionMetrics metrics = cached ? *cached : m_controller->computeMetrics(*m);
    m_actTables->setVisible(inputs.tables != nullptr);

    const int dangers = metrics.countAlerts(AlertLevel::Danger);
    const int warns = metrics.countAlerts(AlertLevel::Warning);
    m_stateDangers = dangers;
    m_stateWarnings = warns;
    m_shownWeather = m->weather;
    m_stateLineBase = QString("STATUS: %1  |  ALERTS: %2 DANGER / %3 WARN  |  DEP RWY: %4  |  ARR RWY: %5")
                          .arg(toString(m->status).toUpper())
                          .arg(dangers)
                          .arg(warns)
                          .arg(metrics.depRunway.label(), metrics.arrRunway.label());
    updateStateLine();

    auto newDoc = createBriefingDocument(*m, inputs, metrics, m_rawTextMode);
    m_viewer->setDocument(newDoc.get());
    m_currentDoc = std::move(newDoc);
}

void BriefingTab::updateStateLine() {
    if (!m_stateLine || m_stateLineBase.isEmpty()) return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool stale = isWeatherStale(m_shownWeather, now);
    m_stateLine->setText(QString("%1  |  WX: %2%3")
                             .arg(m_stateLineBase, weatherFetchShort(m_shownWeather, now), stale ? " -- STALE" : ""));
    const auto age = weatherAgeMinutes(m_shownWeather, now);
    const QString fetchedText = age.has_value()
        ? QString("Weather fetched %1, %2.").arg(formatUtcDateTime(m_shownWeather.fetchedAtUtc), formatAgeAgo(*age).toLower()) +
              (m_shownWeather.source.isEmpty() ? QString() : "\nSource: " + m_shownWeather.source + ".")
        : QString("Weather not fetched yet.");
    m_stateLine->setToolTip(fetchedText + (stale ? " Older than 90 minutes: fetch again before release." : ""));
    const bool warnColour = m_stateWarnings > 0 || stale;
    m_stateLine->setStyleSheet(QString("background:#ffffff; font-family:'Courier New',monospace; font-size:11px; "
                                       "padding:2px 6px; color:%1;")
                                   .arg(m_stateDangers > 0 ? "#a80000" : (warnColour ? "#8a5a00" : "#0a246a")));
    if (m_weatherPendingId.isEmpty()) {
        m_actWeather->setToolTip(fetchedText + "\nClick to get the weather for departure, arrival and alternate:\n"
                                               "from X-Plane while it is connected, otherwise from aviationweather.gov.");
    }
}

void BriefingTab::copyPlainText() {
    const auto m = currentMission();
    if (!m) return;
    const MissionInputs inputs = m_controller->inputsFor(*m);
    const MissionMetrics metrics = m_controller->computeMetrics(*m);
    QApplication::clipboard()->setText(buildPlainTextBriefing(*m, inputs, metrics));
    emit statusNotification(QString("DISPATCH BRIEFING %1 COPIED TO CLIPBOARD.").arg(m->missionCode));
}

void BriefingTab::triggerPrint() {
    m_refresh->flush();
    const auto m = currentMission();
    if (!m || !m_currentDoc) return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageSize(QPageSize(QPageSize::A4));
    QPrintDialog dlg(&printer, this);
    dlg.setWindowTitle("Print Mission Briefing");
    if (dlg.exec() == QDialog::Accepted) {
        printBriefing(*m_currentDoc, m->missionCode, printer);
        emit statusNotification(QString("SENT BRIEFING %1 TO PRINTER.").arg(m->missionCode));
    }
}

void BriefingTab::triggerExportPdf() {
    const auto m = currentMission();
    if (!m) return;
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString defaultFile = docsDir + "/Briefing-" + m->missionCode + ".pdf";
    const QString path = QFileDialog::getSaveFileName(
        this, "Export Mission Briefing PDF", defaultFile, "PDF Files (*.pdf)");
    if (path.isEmpty()) return;

    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setOutputFileName(path);

    auto doc = createBriefingDocument(*m, m_controller->inputsFor(*m), m_controller->computeMetrics(*m), m_rawTextMode);
    printBriefing(*doc, m->missionCode, printer);
    emit statusNotification("EXPORTED PDF BRIEFING: " + path);
}

} // namespace apron
