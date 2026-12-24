#include "BriefingTab.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/ChartLink.h"
#include "printing/BriefingDocument.h"
#include "printing/TripSheet.h"
#include "services/FmsPlanWriter.h"
#include "domain/Language.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPageSize>
#include <QPrintDialog>
#include <QPdfWriter>
#include <QPrinter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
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
    bar->addWidget(new QLabel(tl("Mission:"), this));

    m_missionPicker = new QComboBox(this);
    m_missionPicker->setMinimumWidth(260);
    bar->addWidget(m_missionPicker);

    bar->addStretch();

    m_btnStatus = new QToolButton(this);
    m_btnStatus->setText(tl("Flight Status"));
    m_btnStatus->setPopupMode(QToolButton::InstantPopup);
    m_btnStatus->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_btnStatus->setStyleSheet(themed("QToolButton { font-weight:bold; color:#005c1c; padding:3px 8px; }"));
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
    m_actEdit = addMissionAction(tl("Edit..."), &BriefingTab::editMissionRequested);
    m_actPrint = addAction(tl("Print..."), [this]() { triggerPrint(); });
    m_actPdf = addAction(tl("Export PDF..."), [this]() { triggerExportPdf(); });
    m_actPostFlight = addMissionAction(tl("Post-Flight..."), &BriefingTab::postFlightRequested);
    m_actDebrief = addMissionAction(tl("Flight Debrief..."), &BriefingTab::debriefRequested);
    m_actCharts = addMissionAction(tl("Weather Charts..."), &BriefingTab::openRouteWeatherRequested);
    m_actCharts->setToolTip(tl("Route map, significant weather, winds and the route from the side, to look at or to print.\n"
                            "They are apart from the briefing."));
    m_actTables = addMissionAction(tl("Performance Tables..."), &BriefingTab::openPerformanceTablesRequested);
    m_actCopy = addAction(tl("Copy as Text"), [this]() { copyPlainText(); });
    m_actToXPlane = addAction(tl("Send Route to X-Plane"), [this]() { sendRouteToXPlane(); });
    m_actToXPlane->setToolTip(tl("Writes the route as a flight plan that the FMC and the GPS units of X-Plane can load"));
    auto* teletype = new QAction(tl("Show as Teletype / ACARS Text"), this);
    teletype->setCheckable(true);
    connect(teletype, &QAction::toggled, this, [this](bool on) {
        m_rawTextMode = on;
        renderBriefing();
    });

    auto* more = new QMenu(this);
    more->addActions({m_actPostFlight, m_actDebrief, m_actTables});
    more->addSeparator();
    m_airportCharts = more->addMenu(tl("Airport Charts on the Web"));
    connect(m_airportCharts, &QMenu::aboutToShow, this, &BriefingTab::fillAirportCharts);
    more->addActions({addMissionAction(tl("Set Up in X-Plane..."), &BriefingTab::setUpInSimRequested), m_actToXPlane, addMissionAction(tl("ATC Flight Plan..."), &BriefingTab::atcPlanRequested), m_actCopy, teletype});
    more->addAction(tl("Trip Sheet for the Passengers (PDF)..."), this, &BriefingTab::exportTripSheet);
    more->addAction(tl("Airport Notices (NOTAM)..."), this, [this]() {
        const auto m = currentMission();
        if (m) emit noticesRequested({m->departureAirportId, m->arrivalAirportId, m->alternateAirportId});
    });
    more->addAction(tl("Change History..."), this, &BriefingTab::showHistory);
    more->addAction(tl("Larger Text"), this, [this]() { m_viewer->zoomIn(1); });
    more->addAction(tl("Smaller Text"), this, [this]() { m_viewer->zoomOut(1); });

    bar->addWidget(m_btnStatus);
    bar->addWidget(makeButton(m_actCharts, this));
    bar->addWidget(makeButton(m_actEdit, this));
    bar->addWidget(makeButton(m_actPrint, this));
    bar->addWidget(makeButton(m_actPdf, this));
    bar->addWidget(makeMenuButton(tl("More"), more, this));
    root->addLayout(bar);

    m_stateLine = new QLabel(this);
    m_stateLine->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_stateLine->setStyleSheet(themed("background:#ffffff; font-family:'Courier New',monospace; font-size:11px; padding:2px 6px;"));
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
    connect(m_controller, &DispatchController::weatherUpdated, m_refresh, &RefreshWhenShown::request);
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
                                       m.title.isEmpty() ? tl(m.flightType) : m.title,
                                       statusText(m.status).toUpper());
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
    m_btnStatus->setText(tl("Status: %1").arg(statusText(m->status)));
}

void BriefingTab::renderBriefing() {
    const auto m = currentMission();
    const bool has = m.has_value();
    m_actCharts->setEnabled(has);
    m_actEdit->setEnabled(has);
    m_actCopy->setEnabled(has);
    m_actToXPlane->setEnabled(has && routeFitsAirports(m->proposedRoute, m_controller->findAirport(m->departureAirportId), m_controller->findAirport(m->arrivalAirportId)));
    m_actPrint->setEnabled(has);
    m_actPdf->setEnabled(has);
    m_actPostFlight->setEnabled(has && (m->status == MissionStatus::Released || m->status == MissionStatus::InFlight ||
                                        m->status == MissionStatus::Completed));
    m_actPostFlight->setText(has && m->postFlight.recorded ? tl("Edit Post-Flight...") : tl("Post-Flight..."));
    m_actDebrief->setEnabled(has && m->postFlight.recorded);
    rebuildStatusMenu(m);

    if (!m) {
        m_actTables->setVisible(false);
        m_currentDoc.reset();
        m_stateLineBase.clear();
        m_shownWeather = {};
        m_stateLine->setText("-");
        m_viewer->setPlainText(tl("No missions available. Create a mission first to generate its briefing."));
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
    m_stateLineBase = tl("STATUS: %1  |  ALERTS: %2 DANGER / %3 WARN  |  DEP RWY: %4  |  ARR RWY: %5")
                          .arg(statusText(m->status).toUpper())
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
    m_stateLine->setText(tl("%1  |  WX: %2%3")
                             .arg(m_stateLineBase, weatherFetchShort(m_shownWeather, now), stale ? tl(" -- STALE") : ""));
    const auto age = weatherAgeMinutes(m_shownWeather, now);
    const QString fetchedText = age.has_value()
        ? tl("Weather fetched %1, %2.").arg(formatUtcDateTime(m_shownWeather.fetchedAtUtc), formatAgeAgo(*age).toLower()) +
              (m_shownWeather.source.isEmpty() ? QString() : tl("\nSource: ") + m_shownWeather.source + ".")
        : tl("Weather not fetched yet.");
    m_stateLine->setToolTip(fetchedText + (stale ? tl(" Older than 90 minutes: fetch it again from Edit before release.") : ""));
    const bool warnColour = m_stateWarnings > 0 || stale;
    m_stateLine->setStyleSheet(themed(QString("background:#ffffff; font-family:'Courier New',monospace; font-size:11px; "
                                       "padding:2px 6px; color:%1;")
                                   .arg(m_stateDangers > 0 ? "#a80000" : (warnColour ? "#8a5a00" : "#0a246a"))));
}

void BriefingTab::copyPlainText() {
    const auto m = currentMission();
    if (!m) return;
    const MissionInputs inputs = m_controller->inputsFor(*m);
    const MissionMetrics metrics = m_controller->computeMetrics(*m);
    QApplication::clipboard()->setText(buildPlainTextBriefing(*m, inputs, metrics));
    emit statusNotification(tl("DISPATCH BRIEFING %1 COPIED TO CLIPBOARD.").arg(m->missionCode));
}

void BriefingTab::showHistory() {
    const auto m = currentMission();
    if (!m) return;
    QDialog dlg(this);
    dlg.setWindowTitle(tl("Change History - ") + m->missionCode);
    dlg.resize(720, 360);
    auto* lay = new QVBoxLayout(&dlg);
    QTableWidget* table = makeRecordTable(&dlg, {tl("When (UTC)"), tl("By"), tl("What")});
    table->setWordWrap(true);
    for (auto it = m->history.crbegin(); it != m->history.crend(); ++it) { // the newest first
        const int row = table->rowCount();
        table->insertRow(row);
        const QStringList cells{formatUtcDateTime(it->atUtc), it->by, it->what};
        for (int c = 0; c < cells.size(); ++c) table->setItem(row, c, new QTableWidgetItem(cells[c]));
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);
    table->resizeRowsToContents();
    lay->addWidget(table, 1);
    if (m->history.isEmpty()) lay->addWidget(new QLabel(tl("Nothing yet: changes are kept from this version on."), &dlg));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);
    dlg.exec();
}

void BriefingTab::fillAirportCharts() {
    m_airportCharts->clear();
    if (const auto m = currentMission()) {
        for (const QString& id : {m->departureAirportId, m->arrivalAirportId, m->alternateAirportId}) {
            const Airport* a = m_controller->findAirport(id);
            const QUrl page = a ? chartLink(m_controller->data().settings.chartWebsite, a->icao) : QUrl();
            if (page.isValid()) m_airportCharts->addAction(QString("%1  %2").arg(a->icao, a->name), this, [page]() { QDesktopServices::openUrl(page); });
        }
    }
    if (m_airportCharts->isEmpty()) m_airportCharts->addAction(tl("No chart website: enter one in File > Settings"))->setEnabled(false);
}

void BriefingTab::sendRouteToXPlane() {
    const auto m = currentMission();
    if (!m) return;
    QString error;
    const auto file = writeFmsPlan(*m, m_controller->data().settings.xplaneFolder, &error);
    if (!file) {
        QMessageBox::warning(this, tl("Route Not Sent"), error);
        return;
    }
    QString text = tl("The route is in X-Plane as \"%1\". Load it in the cockpit: in the FMC as a company route (CO ROUTE), in a GPS "
                           "from its flight plan catalog.").arg(file->name);
    if (!file->leftOutProcedures.isEmpty()) {
        text += tl("\n\nNot in X-Plane's navigation data, choose it in the cockpit: %1.").arg(file->leftOutProcedures.join(", "));
    }
    QMessageBox::information(this, tl("Route Sent to X-Plane"), text);
}

void BriefingTab::triggerPrint() {
    m_refresh->flush();
    const auto m = currentMission();
    if (!m || !m_currentDoc) return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageSize(QPageSize(QPageSize::A4));
    QPrintDialog dlg(&printer, this);
    dlg.setWindowTitle(tl("Print Mission Briefing"));
    if (dlg.exec() == QDialog::Accepted) {
        const bool sent = printBriefing(*m_currentDoc, m->missionCode, printer);
        emit statusNotification(QString(sent ? tl("SENT BRIEFING %1 TO PRINTER.") : tl("BRIEFING %1 NOT PRINTED: NO ANSWER FROM THE PRINTER.")).arg(m->missionCode));
    }
}

void BriefingTab::triggerExportPdf() {
    const auto m = currentMission();
    if (!m) return;
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString defaultFile = docsDir + "/Briefing-" + m->missionCode + ".pdf";
    const QString path = QFileDialog::getSaveFileName(
        this, tl("Export Mission Briefing PDF"), defaultFile, tl("PDF Files (*.pdf)"));
    if (path.isEmpty()) return;

    const auto doc = createBriefingDocument(*m, m_controller->inputsFor(*m), m_controller->computeMetrics(*m), m_rawTextMode);
    if (writePdf(*doc, "Briefing " + m->missionCode, m->missionCode, path)) emit statusNotification(tl("EXPORTED PDF BRIEFING: ") + path);
}

bool BriefingTab::writePdf(const QTextDocument& doc, const QString& title, const QString& footer, const QString& path) {
    // Not a QPrinter: that asks Windows about its printers first, which can take most of a minute
    QPdfWriter writer(path);
    writer.setTitle(title);
    writer.setPageSize(QPageSize(QPageSize::A4));
    if (printBriefing(doc, footer, writer)) return true;
    QMessageBox::warning(this, tl("Not Exported"), tl("The file could not be written:\n") + path);
    return false;
}

std::unique_ptr<QTextDocument> BriefingTab::tripSheet() const {
    const auto m = currentMission();
    if (!m) return nullptr;
    const auto leg = [this](const Mission& of) { return TripSheetLeg{of, m_controller->inputsFor(of), m_controller->computeMetrics(of)}; };
    QList<TripSheetLeg> legs;
    for (const TripLeg& t : m_controller->inputsFor(*m).trip) {
        if (const auto of = m_controller->findMission(t.missionId)) legs << leg(*of);
    }
    if (legs.isEmpty()) legs << leg(*m);
    return createTripSheet(legs);
}

void BriefingTab::exportTripSheet() {
    const auto doc = tripSheet();
    if (!doc) return;
    const QString code = currentMission()->missionCode;
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, tl("Trip Sheet for the Passengers"), docs + "/Trip-" + code + ".pdf", tl("PDF Files (*.pdf)"));
    if (!path.isEmpty() && writePdf(*doc, tl("Trip ") + code, code, path)) emit statusNotification(tl("TRIP SHEET SAVED: ") + path);
}

} // namespace apron
