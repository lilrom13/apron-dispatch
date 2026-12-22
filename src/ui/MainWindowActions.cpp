#include "MainWindow.h"
#include "AircraftDialog.h"
#include "AirlineDialog.h"
#include "AirportDialog.h"
#include "AirportLookupDialog.h"
#include "AirportsTab.h"
#include "BriefingTab.h"
#include "FleetTab.h"
#include "MissionDialog.h"
#include "PerformanceTablesDialog.h"
#include "WeatherChartsDialog.h"
#include "PostFlightDialog.h"
#include "SettingsDialog.h"
#include "WebViewDialog.h"
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "domain/AppInfo.h"
#include "domain/LittleNavmapLink.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QUrl>

// What the menus, buttons and tabs of the main window do.

namespace apron {

void MainWindow::runMissionDialog(const std::optional<Mission>& initial, const QList<Airport>& pendingAirports,
                                  bool showBriefing) {
    MissionDialog dlg(initial, m_controller, pendingAirports, this);
    connect(&dlg, &MissionDialog::defaultCaptainSaved, m_controller, &DispatchController::setDefaultCaptain);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        const auto saved = m_controller->saveMissionWithAirports(dlg.resultMission(), dlg.resultPendingAirports(), &err);
        if (!saved) {
            QMessageBox::warning(this, "Mission Not Saved", err);
            continue; // reopen with the dispatcher's edits intact
        }
        m_briefingTab->selectMission(saved->id);
        if (showBriefing) m_tabs->setCurrentWidget(m_briefingTab);
        return;
    }
}

void MainWindow::onNewMission() {
    runMissionDialog(std::nullopt, {}, false);
}

void MainWindow::onNewMissionFromLnmPlan() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Open Little Navmap Flight Plan (.lnmpln)",
        QString{},
        "Little Navmap Flight Plan (*.lnmpln *.xml);;All Files (*)");
    if (path.isEmpty()) return;

    QString err;
    const auto draft = m_controller->buildDraftMissionFromLnmPlan(path, &err);
    if (!draft) {
        QMessageBox::warning(this, "Flight Plan Load Failed", err);
        return;
    }
    runMissionDialog(draft->mission, draft->pendingAirports, true);
}

void MainWindow::onNewMissionFromSimBrief() {
    QString pilot = m_controller->defaultSimBriefPilot();
    bool ok = false;
    pilot = QInputDialog::getText(this, "Import from SimBrief",
                                  "SimBrief Pilot ID or user name.\nThe latest flight plan of this pilot starts a new mission.",
                                  QLineEdit::Normal, pilot, &ok).trimmed();
    if (ok && !pilot.isEmpty()) m_controller->fetchSimBriefPlan(pilot);
}

void MainWindow::onPlanInSimBrief(const QString& missionId) {
    QString error;
    const QUrl url = m_controller->simBriefDispatchUrlFor(missionId, &error);
    if (url.isEmpty()) {
        QMessageBox::information(this, "Plan in SimBrief", error);
        return;
    }
    if (!QDesktopServices::openUrl(url)) {
        QMessageBox::warning(this, "Plan in SimBrief", "The browser could not be opened. The address is:\n\n" + url.toString());
    }
}

void MainWindow::onGetSimBriefPlan(const QString& missionId) {
    QString pilot = m_controller->defaultSimBriefPilot();
    if (pilot.isEmpty()) {
        bool ok = false;
        pilot = QInputDialog::getText(this, "Get the SimBrief Plan",
                                      "SimBrief Pilot ID or user name.\nAdd it to the crew list (Airline...) to skip this question.",
                                      QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || pilot.isEmpty()) return;
    }
    m_controller->fetchSimBriefPlanForMission(missionId, pilot);
}

void MainWindow::onPlanInLittleNavmap(const QString& missionId) {
    QString error;
    const QString route = m_controller->littleNavmapRouteFor(missionId, &error);
    if (route.isEmpty()) {
        QMessageBox::information(this, "Plan in Little Navmap", error);
        return;
    }
    QString exe = m_controller->littleNavmapPath();
    if (exe.isEmpty()) {
        exe = QFileDialog::getOpenFileName(this, "Where is Little Navmap? (littlenavmap.exe)", QString(),
                                           "Little Navmap (littlenavmap.exe littlenavmap);;All Files (*)");
        if (exe.isEmpty()) return;
        DispatchSettings settings = m_controller->data().settings;
        settings.littleNavmapPath = QDir::toNativeSeparators(exe);
        m_controller->saveSettings(m_controller->data().defaultCaptain, settings);
    }
    if (!QProcess::startDetached(exe, littleNavmapArguments(route), QFileInfo(exe).absolutePath())) {
        QMessageBox::warning(this, "Plan in Little Navmap", QString("Little Navmap could not be started:\n%1").arg(exe));
        return;
    }
    setStatusMsg(QString("LITTLE NAVMAP: %1").arg(route));
}

void MainWindow::onLoadLnmRouteForMission(const QString& missionId) {
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Attach Little Navmap Flight Plan (.lnmpln)",
        QString{},
        "Little Navmap Flight Plan (*.lnmpln *.xml);;All Files (*)");
    if (path.isEmpty()) return;

    QString err;
    const auto updated = m_controller->attachLnmPlanToMission(missionId, path, &err);
    if (!updated) {
        QMessageBox::warning(this, "Flight Plan Load Failed", err);
        return;
    }
    m_briefingTab->selectMission(updated->id);
}

void MainWindow::onEditMission(const QString& missionId) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;
    if (isSignedStatus(found->status) && found->status != MissionStatus::Completed) {
        setStatusMsg(QString("%1 IS %2: SAVING PLANNING CHANGES WITHDRAWS THE SIGN-OFF.")
                         .arg(found->missionCode, toString(found->status).toUpper()));
    }
    runMissionDialog(found, {}, false);
}

void MainWindow::onNextLeg(const QString& missionId) {
    if (const auto next = m_controller->buildNextLeg(missionId)) runMissionDialog(next, {}, false);
}

void MainWindow::onDuplicateMission(const QString& missionId) {
    if (const auto copy = m_controller->duplicateMission(missionId)) {
        m_briefingTab->selectMission(copy->id);
    }
}

void MainWindow::onDeleteMission(const QString& missionId) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;

    if (confirm("Confirm Delete", QString("Delete mission %1? Edit > Undo brings it back until the program is closed.").arg(found->missionCode))) {
        m_controller->deleteMission(missionId);
    }
}

bool MainWindow::confirmDespiteConcerns(const Mission& m, MissionStatus to) {
    const bool release = to == MissionStatus::Released;
    const MissionMetrics metrics = m_controller->computeMetrics(m);
    QStringList dangers, concerns;
    for (const auto& a : metrics.alerts) {
        if (a.level == AlertLevel::Danger) dangers << QString("- %1: %2").arg(a.title, a.detail);
    }
    if (release) {
        for (const QString& c : releaseConcerns(m, m_controller->inputsFor(m), metrics, QDateTime::currentDateTimeUtc())) concerns << "- " + c;
    }
    if (dangers.isEmpty() && concerns.isEmpty()) return true;
    QStringList parts;
    if (!dangers.isEmpty()) parts << QString("%1 has %2 DANGER alert(s):\n\n%3").arg(m.missionCode).arg(dangers.size()).arg(dangers.join("\n"));
    if (!concerns.isEmpty()) parts << QString("Check before the release of %1:\n\n%2").arg(m.missionCode, concerns.join("\n"));
    parts << (release ? "Release anyway?" : "Sign the briefing anyway?");
    return QMessageBox::warning(this, dangers.isEmpty() ? "Check Before Release" : "Danger Alerts", parts.join("\n\n"),
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

void MainWindow::onStatusChange(const QString& missionId, MissionStatus to) {
    const auto m = m_controller->findMission(missionId);
    if (!m) return;

    if ((to == MissionStatus::Released || to == MissionStatus::Briefed) && !confirmDespiteConcerns(*m, to)) return;
    if (to == MissionStatus::Cancelled && !confirm("Cancel Mission", QString("Cancel mission %1?").arg(m->missionCode))) return;

    QString err;
    auto updated = m_controller->transitionMissionStatus(missionId, to, &err);
    if (!updated && err.contains("dispatcher", Qt::CaseInsensitive)) {
        const auto ans = QMessageBox::question(this, "No Dispatcher",
                                               err + "\n\nOpen the settings now?",
                                               QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (ans == QMessageBox::Yes) {
            onSettings();
            err.clear();
            updated = m_controller->transitionMissionStatus(missionId, to, &err);
        } else {
            return;
        }
    }
    if (!updated) {
        QMessageBox::warning(this, "Status Not Changed", err);
        return;
    }
    m_briefingTab->selectMission(updated->id);
}

void MainWindow::onPostFlight(const QString& missionId) {
    const auto m = m_controller->findMission(missionId);
    if (!m) return;
    onPostFlightWithActuals(missionId, m->postFlight);
}

void MainWindow::onPostFlightWithActuals(const QString& missionId, const PostFlightRecord& prefilled) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;
    Mission m = *found;
    if (prefilled.recorded) {
        m.postFlight = prefilled;
    }
    const MissionMetrics* met = m_controller->metricsFor(missionId);
    const int ramp = met && met->fuel.available ? met->fuel.totalRequiredLbs : 0;
    const int trip = met && met->fuel.available ? met->fuel.tripFuelLbs + met->fuel.taxiFuelLbs : 0;
    PostFlightDialog dlg(m, ramp, trip, this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->recordPostFlight(missionId, dlg.record(), &err)) {
        QMessageBox::warning(this, "Post-Flight Not Saved", err);
        return;
    }
    m_briefingTab->selectMission(missionId);
}

void MainWindow::onOpenBriefing(const QString& missionId) {
    m_briefingTab->selectMission(missionId);
    m_tabs->setCurrentWidget(m_briefingTab);
}

void MainWindow::onOpenRouteWeather(const QString& missionId) {
    WeatherChartsDialog dlg(m_controller, missionId, this);
    dlg.exec();
}

void MainWindow::onOpenPerformanceTables(const QString& missionId) {
    const auto msn = m_controller->findMission(missionId);
    if (!msn) return;

    const MissionInputs inputs = m_controller->inputsFor(*msn);
    if (!inputs.tables) return;

    PerformanceTablesDialog dlg(*msn, inputs, m_controller->computeMetrics(*msn), this);
    dlg.exec();
}

bool MainWindow::editAirport(const std::optional<Airport>& initial) {
    AirportDialog dlg(initial, this, m_controller->data().settings.xplaneFolder);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        if (m_controller->saveAirport(dlg.resultAirport(), &err)) return true;
        QMessageBox::warning(this, "Airport Not Saved", err);
    }
    return false;
}

bool MainWindow::editAircraft(const std::optional<Aircraft>& initial) {
    AircraftDialog dlg(initial, m_controller->aircraftFiles().types, this);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        if (m_controller->saveAircraft(dlg.resultAircraft(), &err)) return true;
        QMessageBox::warning(this, "Aircraft Not Saved", err);
    }
    return false;
}

bool MainWindow::confirm(const QString& title, const QString& question) {
    return QMessageBox::question(this, title, question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
           QMessageBox::Yes;
}

void MainWindow::onAddAirport() {
    editAirport(std::nullopt);
}

void MainWindow::onLookupOnlineAirports() {
    AirportLookupDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted) return;

    const QList<Airport> picked = dlg.selectedAirports();
    if (picked.isEmpty()) return;

    m_controller->importAirportsFromApi(picked);
    m_tabs->setCurrentWidget(m_airportsTab);
}

void MainWindow::onEditAirport(const QString& airportId) {
    const Airport* found = m_controller->findAirport(airportId);
    if (!found) return;
    editAirport(*found);
}

void MainWindow::onDownloadRunways() {
    if (m_runwayProgress) return;
    const auto ans = QMessageBox::question(
        this, "Download Runway Data",
        "Download the OurAirports runway list (about 4 MB) from davidmegginson.github.io and add runways "
        "to every airport in the directory?\n\nA copy is kept next to the data file for airports added later.",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (ans != QMessageBox::Yes) return;
    m_runwayProgress = new QProgressDialog("Downloading OurAirports runways.csv...", QString(), 0, 0, this);
    m_runwayProgress->setWindowTitle("Runway Data");
    m_runwayProgress->setWindowModality(Qt::WindowModal);
    m_runwayProgress->setMinimumDuration(0);
    m_runwayProgress->show();
    m_controller->downloadRunwayDatabase();
}

void MainWindow::onImportRunwaysFile() {
    const QString path = QFileDialog::getOpenFileName(this, "Load OurAirports runways.csv", QString{},
                                                      "CSV Files (*.csv);;All Files (*)");
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Runway Import Failed", f.errorString());
        return;
    }
    showRunwayImportResult(m_controller->importRunwayDatabase(f.readAll(), true));
}

void MainWindow::onImportXPlaneParking() {
    const ParkingImportResult res = m_controller->importXPlaneParkingSpots();
    if (!res.ok) {
        QMessageBox::warning(this, "X-Plane Parking Import Failed", res.error);
        return;
    }
    QString msg = QString("Imported %1 parking stand(s) across %2 airport(s) from X-Plane apt.dat.")
                      .arg(res.spots)
                      .arg(res.airportsUpdated);
    if (!res.notFound.isEmpty()) {
        msg += QString("\n\nNo parking stands found in X-Plane for: %1").arg(res.notFound.join(", "));
    }
    QMessageBox::information(this, "X-Plane Parking Import", msg);
}

void MainWindow::showRunwayImportResult(const RunwayImportResult& res) {
    if (!res.ok) {
        QMessageBox::warning(this, "Runway Import Failed", res.error);
        return;
    }
    QString msg = QString("Runways added to %1 airport(s) (%2 runways).").arg(res.airportsUpdated).arg(res.runways);
    if (!res.notFound.isEmpty()) {
        msg += QString("\n\nNot in the runway list: %1").arg(res.notFound.join(", "));
    }
    QMessageBox::information(this, "Runway Import", msg);
}

void MainWindow::onDeleteAirport(const QString& airportId) {
    const Airport* found = m_controller->findAirport(airportId);
    if (!found) return;
    const QString label = found->icao + " (" + found->name + ")";

    if (!confirm("Confirm Delete", "Delete airport " + label + "?")) return;

    const DeleteResult res = m_controller->deleteAirport(airportId);
    if (!res.ok) {
        QMessageBox::warning(this, "Cannot Delete Airport", res.error);
    }
}

void MainWindow::onAddAircraft() {
    editAircraft(std::nullopt);
}

void MainWindow::onImportAircraftFile() {
    const QString path = QFileDialog::getOpenFileName(this, "Add Aircraft File", QString{},
                                                      "Aircraft File (*.json);;All Files (*)");
    if (path.isEmpty()) return;

    const QString target = m_controller->aircraftFileTarget(path);
    if (QFileInfo::exists(target) && QFileInfo(target) != QFileInfo(path) &&
        QMessageBox::question(this, "Add Aircraft File",
                              QString("There is already an aircraft file named %1. Replace it?")
                                  .arg(QFileInfo(target).fileName())) != QMessageBox::Yes) {
        return;
    }

    QString err;
    const auto added = m_controller->importAircraftFile(path, &err);
    if (!added) {
        QMessageBox::warning(this, "Aircraft File Not Added", err);
        return;
    }
    QStringList tails;
    for (const Aircraft& ac : m_controller->data().aircraft) {
        const PerformanceTables* used = m_controller->performanceTablesFor(&ac);
        if (used && used->fileName == added->fileName) tails << ac.tailNumber;
    }
    QMessageBox::information(
        this, "Aircraft File Added",
        QString("%1 (%2) was added.\n\n%3")
            .arg(added->name, added->icaoTypes.join(", "),
                 tails.isEmpty() ? QString("No aircraft in your fleet uses it yet. It is used for aircraft with one of these ICAO types.")
                                 : "Used for: " + tails.join(", ") + "."));
    showAircraftFileProblems();
}

void MainWindow::onOpenAircraftFilesFolder() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_controller->prepareAircraftFilesFolder()));
}

void MainWindow::showAircraftFileProblems() {
    const QStringList& problems = m_controller->aircraftFiles().problems;
    if (problems.isEmpty()) {
        if (m_fileProblems) m_fileProblems->close();
        return;
    }
    // Not modal: it stays open next to the editor and follows the file. Over an open dialog it belongs to that one,
    // otherwise it could not be closed.
    if (!m_fileProblems) {
        QWidget* dialog = QApplication::activeModalWidget();
        m_fileProblems = new QMessageBox(QMessageBox::Warning, "Aircraft Files", {}, QMessageBox::Ok, dialog ? dialog : this);
        m_fileProblems->setAttribute(Qt::WA_DeleteOnClose);
        m_fileProblems->setModal(false);
        m_fileProblems->setTextFormat(Qt::PlainText);
    }
    m_fileProblems->setText("Some aircraft files are not used:\n\n" + problems.join("\n") +
                            "\n\nCorrect them in Airline > Open Aircraft Files Folder. They are read again as soon as you save.");
    m_fileProblems->show();
}

void MainWindow::onEditAircraft(const QString& aircraftId) {
    const Aircraft* found = m_controller->findAircraft(aircraftId);
    if (!found) return;
    editAircraft(*found);
}

void MainWindow::onDeleteAircraft(const QString& aircraftId) {
    const Aircraft* found = m_controller->findAircraft(aircraftId);
    if (!found) return;
    const QString label = found->tailNumber + " (" + found->model + ")";

    if (!confirm("Confirm Delete", "Delete aircraft " + label + "?")) return;

    const DeleteResult res = m_controller->deleteAircraft(aircraftId);
    if (!res.ok) {
        QMessageBox::warning(this, "Cannot Delete Aircraft", res.error);
    }
}

void MainWindow::onExportBackup() {
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString defName = docsDir + "/apron-dispatch-backup-" +
                            QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd") + ".json";
    const QString path = QFileDialog::getSaveFileName(
        this, "Back Up Data", defName, "JSON Files (*.json)");
    if (path.isEmpty()) return;

    QString err;
    if (!m_controller->exportBackup(path, &err)) {
        QMessageBox::critical(this, "Backup Failed", err);
    }
}

void MainWindow::onImportBackup() {
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getOpenFileName(
        this, "Restore Backup", docsDir, "JSON Files (*.json)");
    if (path.isEmpty()) return;

    const auto ans = QMessageBox::warning(
        this, "Restore Backup",
        "Replace ALL current missions, airports, aircraft and settings with the contents of\n" + path +
            "\n\nA safety copy of the current data is saved first next to the data file.",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) return;

    QString err;
    if (!m_controller->importBackup(path, &err)) {
        QMessageBox::critical(this, "Import Failed", err);
    }
}

void MainWindow::onSettings() {
    SettingsDialog dlg(m_controller->data().settings, this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->saveSettings(m_controller->data().defaultCaptain, dlg.settings(), &err)) {
        QMessageBox::warning(this, "Settings Not Saved", err);
    }
}

void MainWindow::onAirlineProfile() {
    AirlineDialog dlg(m_controller->data(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->saveAirline(dlg.defaultCaptain(), dlg.settings(), dlg.crew(), &err)) {
        QMessageBox::warning(this, "Airline Not Saved", err);
    }
}

void MainWindow::onWebView() {
    WebViewDialog(m_controller, m_webServer, this).exec();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    const LiveFlightMilestones& ms = m_controller->flightMilestones();
    const bool flying = m_controller->isXPlaneConnected() && ms.airborneSeen && ms.onBlockUtc.isEmpty();
    if (flying && !m_controller->isReadOnly() &&
        QMessageBox::question(this, "Flight in Progress",
                              "A flight is being recorded. What was recorded so far is kept, and goes on when you open the "
                              "program again. The landing is missed if the program is closed at that moment.\n\nClose now?",
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::startWebViewIfWanted() {
    if (!m_controller->data().settings.webServerAutoStart) return;
    QString error;
    if (!m_webServer->start(&error)) setStatusMsg("WEB VIEW NOT STARTED: " + error);
}

void MainWindow::showCrashReport(const QString& reportFile) {
    auto* box = new QMessageBox(QMessageBox::Warning, "Crash Report",
                                QString("%1 stopped unexpectedly the last time. Your saved data is not affected.\n\n"
                                        "A report was written on this PC. It was not sent to anyone. To have the problem "
                                        "corrected, copy it into a bug report on the page where you downloaded the program, "
                                        "and say what you were doing.").arg(kAppName),
                                QMessageBox::Close, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(false); // the program can be used meanwhile
    QPushButton* copy = box->addButton("Copy Report", QMessageBox::ActionRole);
    QPushButton* folder = box->addButton("Open Folder", QMessageBox::ActionRole);
    copy->disconnect(); // these two leave the message open
    folder->disconnect();
    QFile file(reportFile);
    const QString text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
    box->setDetailedText(text); // to read it before passing it on
    connect(copy, &QPushButton::clicked, this, [this, text]() {
        QApplication::clipboard()->setText(text);
        setStatusMsg("CRASH REPORT COPIED.");
    });
    connect(folder, &QPushButton::clicked, this, [reportFile]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(reportFile).absolutePath()));
    });
    box->show();
}

void MainWindow::onAbout() {
    QMessageBox::about(
        this,
        QString("About ") + kAppName,
        QString("%1 %2\n").arg(kAppName, QApplication::applicationVersion()) +
        "Flight dispatch and mission briefing for flight simulators\n\n"
        "Copyright (C) 2026 Apron Dispatch. Free software under the GNU General Public License, version 3, "
        "WITHOUT ANY WARRANTY. You may share and change it under the terms in the LICENSE file. "
        "The source code is on the page where you downloaded it.\n\n"
        "Built with C++20 & Qt6 Widgets (Classic Windows Style).\n"
        "4-Layer Architecture: Domain | Services | App Controller & Models | Printing & UI\n"
        "Weather: aviationweather.gov (NOAA), X-Plane. Runways: OurAirports (public domain).\n"
        "Map data: \u00A9 OpenStreetMap contributors (ODbL), openstreetmap.org/copyright\n"
        "Not for real-world flight operations.\n\n"
        "Data File: " + m_controller->storageLocation());
}

} // namespace apron
