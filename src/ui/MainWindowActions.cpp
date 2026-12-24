#include "MainWindow.h"
#include "AircraftDialog.h"
#include "AircraftFileDialog.h"
#include "AirlineDialog.h"
#include "AirportDialog.h"
#include "AirportLookupDialog.h"
#include "AirportsTab.h"
#include "BriefingTab.h"
#include "DebriefDialog.h"
#include "FleetTab.h"
#include "MissionDialog.h"
#include "MissionsTab.h"
#include "NoticesDialog.h"
#include "PerformanceTablesDialog.h"
#include "WeatherChartsDialog.h"
#include "PostFlightDialog.h"
#include "RepeatDialog.h"
#include "SettingsDialog.h"
#include "TripDialog.h"
#include "FlightOffersDialog.h"
#include "AtcFlightPlanDialog.h"
#include "CrewDialog.h"
#include "DepartureTimesDialog.h"
#include "FuelStopDialog.h"
#include "SimFlightDialog.h"
#include "QuickFindDialog.h"
#include "WebViewDialog.h"
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "domain/AppInfo.h"
#include "services/UpdateChecker.h"
#include "domain/Language.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QFileInfo>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QUrl>

#include <algorithm>
#include <cstdlib>

// What the menus, buttons and tabs of the main window do.

namespace apron {

void MainWindow::runMissionDialog(const std::optional<Mission>& initial, const QList<Airport>& pendingAirports,
                                  bool showBriefing) {
    const auto before = initial ? m_controller->findMission(initial->id) : std::nullopt;
    MissionDialog dlg(initial, m_controller, pendingAirports, this);
    connect(&dlg, &MissionDialog::defaultCaptainSaved, m_controller, &DispatchController::setDefaultCaptain);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        const auto saved = m_controller->saveMissionWithAirports(dlg.resultMission(), dlg.resultPendingAirports(), &err);
        if (!saved) {
            QMessageBox::warning(this, tl("Mission Not Saved"), err);
            continue; // reopen with the dispatcher's edits intact
        }
        if (before) offerToMoveLaterLegs(*before, *saved);
        m_briefingTab->selectMission(saved->id);
        if (showBriefing) m_tabs->setCurrentWidget(m_briefingTab);
        return;
    }
}

void MainWindow::onNewMission() {
    runMissionDialog(std::nullopt, {}, false);
}

void MainWindow::onFindFlight() {
    FlightOffersDialog dlg(m_controller, this);
    if (dlg.exec() == QDialog::Accepted) {
        if (const auto mission = dlg.chosen()) runMissionDialog(mission, {}, false);
    }
}

void MainWindow::onGoTo() {
    QList<FindItem> items;
    const AppData& data = m_controller->data();
    QList<const Mission*> missions;
    for (const Mission& m : data.missions) missions << &m;
    std::sort(missions.begin(), missions.end(), [](const Mission* a, const Mission* b) { return a->departureDateTimeUtc > b->departureDateTimeUtc; });
    const auto place = [this](const QString& id) {
        const Airport* a = m_controller->findAirport(id);
        return a ? a->icao + (a->city.isEmpty() ? "" : " " + a->city) : QString("----");
    };
    for (const Mission* m : missions) {
        const Aircraft* ac = m_controller->findAircraft(m->aircraftId);
        QStringList detail{place(m->departureAirportId) + tl(" to ", "route") + place(m->arrivalAirportId), formatUtcDateTime(m->departureDateTimeUtc), statusText(m->status)};
        for (const QString& text : {m->title, ac ? ac->tailNumber : QString(), m->captainName}) if (!text.trimmed().isEmpty()) detail << text.trimmed();
        items.append({tl("Mission"), m->id, m->missionCode, detail.join(", ")});
    }
    for (const Airport& a : data.airports) items.append({tl("Airport"), a.id, a.iata.isEmpty() ? a.icao : a.icao + " / " + a.iata, a.name + ", " + a.city + ", " + a.country});
    for (const Aircraft& ac : data.aircraft) items.append({tl("Aircraft"), ac.id, ac.tailNumber, ac.model + (ac.icaoType.isEmpty() ? "" : ", " + ac.icaoType)});
    QList<QAction*> commands;
    const auto addMenu = [&](const auto& self, const QMenu* menu, const QString& path) -> void {
        for (QAction* action : menu->actions()) {
            const QString name = QString(action->text()).remove('&').remove("...");
            if (action->isSeparator() || !action->isEnabled() || !action->isVisible()) continue;
            if (action->menu()) {
                self(self, action->menu(), path + " > " + name);
            } else {
                items.append({tl("Command"), QString::number(commands.size()), name, tl("Menu ") + path});
                commands << action;
            }
        }
    };
    for (const QAction* top : menuBar()->actions()) if (top->menu()) addMenu(addMenu, top->menu(), QString(top->text()).remove('&'));

    std::optional<TypedFlight> flight; // the one of the last text
    QuickFindDialog dlg(items, this, [&](const QString& text) -> std::optional<FindItem> {
        flight = readTypedFlight(text, data.airports, data.aircraft, QDateTime::currentDateTimeUtc());
        if (!flight) return std::nullopt;
        const Aircraft* ac = m_controller->findAircraft(flight->aircraftId);
        return FindItem{tl("New flight"), {}, place(flight->departureAirportId) + tl(" to ", "route") + place(flight->arrivalAirportId),
                        formatUtcDateTime(flight->departureUtc.toString("yyyy-MM-ddTHH:mm")) + (ac ? ", " + ac->tailNumber : QString())};
    });
    if (dlg.exec() != QDialog::Accepted || !dlg.chosen()) return;
    const FindItem item = *dlg.chosen();
    if (item.kind == tl("New flight") && flight) {
        Mission m;
        m.departureAirportId = flight->departureAirportId;
        m.arrivalAirportId = flight->arrivalAirportId;
        m.aircraftId = flight->aircraftId;
        m.departureDateTimeUtc = flight->departureUtc.toString("yyyy-MM-ddTHH:mm");
        runMissionDialog(m, {}, false);
        return;
    }
    if (item.kind == tl("Mission")) onOpenBriefing(item.id);
    else if (item.kind == tl("Airport")) onEditAirport(item.id);
    else if (item.kind == tl("Aircraft")) onEditAircraft(item.id);
    else commands[item.id.toInt()]->trigger();
}

void MainWindow::onNewTrip() {
    TripDialog dlg(m_controller, this);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        if (const auto first = m_controller->createTrip(dlg.request(), &err)) {
            m_briefingTab->selectMission(first->id);
            m_tabs->setCurrentWidget(m_missionsTab);
            return;
        }
        QMessageBox::warning(this, tl("Trip Not Saved"), err);
    }
}

void MainWindow::offerToMoveLaterLegs(const Mission& before, const Mission& after) {
    const QDateTime was = parseUtcDateTime(before.departureDateTimeUtc), is = parseUtcDateTime(after.departureDateTimeUtc);
    if (!was.isValid() || !is.isValid() || was == is) return;
    const QList<Mission> legs = m_controller->laterLegs(before);
    if (legs.isEmpty()) return;
    const int minutes = static_cast<int>(was.secsTo(is) / 60);
    QStringList codes;
    bool anySigned = false;
    for (const Mission& m : legs) {
        codes << m.missionCode;
        anySigned |= isSignedStatus(m.status);
    }
    const QString by = formatDuration(std::abs(minutes)) + (minutes > 0 ? tl(" later") : tl(" earlier"));
    if (!confirm(tl("Move the Trip"), tl("%1 leaves %2. Move the later legs of the trip too?\n\n%3%4")
                                      .arg(after.missionCode, by, codes.join(", "),
                                           anySigned ? tl("\n\nBriefed or released legs have to be signed again.") : ""))) return;
    QString err;
    if (m_controller->moveMissions(legs, minutes, &err) < legs.size()) QMessageBox::warning(this, tl("Not All Legs Moved"), err);
}

void MainWindow::onNewMissionFromLnmPlan() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        tl("Open Little Navmap Flight Plan (.lnmpln)"),
        QString{},
        tl("Little Navmap Flight Plan (*.lnmpln *.xml);;All Files (*)"));
    if (!path.isEmpty()) newMissionFromLnmPlan(path);
}

void MainWindow::newMissionFromLnmPlan(const QString& path) {
    QString err;
    const auto draft = m_controller->buildDraftMissionFromLnmPlan(path, &err);
    if (!draft) {
        QMessageBox::warning(this, tl("Flight Plan Load Failed"), err);
        return;
    }
    runMissionDialog(draft->mission, draft->pendingAirports, true);
}

void MainWindow::onNewMissionFromSimBrief() {
    QString pilot = m_controller->defaultSimBriefPilot();
    bool ok = false;
    pilot = QInputDialog::getText(this, tl("Import from SimBrief"),
                                  tl("SimBrief Pilot ID or user name.\nThe latest flight plan of this pilot starts a new mission."),
                                  QLineEdit::Normal, pilot, &ok).trimmed();
    if (ok && !pilot.isEmpty()) m_controller->fetchSimBriefPlan(pilot);
}

void MainWindow::onEditMission(const QString& missionId) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;
    if (isSignedStatus(found->status) && found->status != MissionStatus::Completed) {
        setStatusMsg(tl("%1 IS %2: SAVING PLANNING CHANGES WITHDRAWS THE SIGN-OFF.")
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

void MainWindow::onRepeatMission(const QString& missionId) {
    RepeatDialog dlg(m_controller, missionId, this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    m_controller->createRepeats(dlg.request(), &err);
    if (!err.isEmpty()) QMessageBox::warning(this, tl("Not All Missions Added"), err);
}

void MainWindow::onCompareDepartures(const QString& missionId) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;
    if (!parseUtcDateTime(found->departureDateTimeUtc).isValid() || !isActiveStatus(found->status) || found->status == MissionStatus::InFlight) {
        QMessageBox::information(this, tl("Compare Departure Times"), tl("This is for missions that have a departure time and have not left yet."));
        return;
    }
    DepartureTimesDialog dlg(*found, m_controller->findAirport(found->departureAirportId), m_controller->findAirport(found->arrivalAirportId),
                             [this](const Mission& m) { return m_controller->computeMetrics(m); }, this);
    if (dlg.exec() != QDialog::Accepted || !dlg.chosenTime().isValid()) return;
    Mission later = *found;
    later.departureDateTimeUtc = dlg.chosenTime().toString("yyyy-MM-ddTHH:mm");
    if (later.departureDateTimeUtc == found->departureDateTimeUtc) return;
    if (isSignedStatus(found->status) && !confirm(tl("Move the Departure"), found->missionCode + tl(" is briefed or released. With another departure time it has to be signed again. Move it?"))) return;
    QString err;
    if (!m_controller->saveMission(later, &err)) {
        QMessageBox::warning(this, tl("Mission Not Moved"), err);
        return;
    }
    if (const auto moved = m_controller->findMission(missionId)) offerToMoveLaterLegs(*found, *moved);
}

void MainWindow::onFuelStop(const QString& missionId) {
    FuelStopDialog dlg(m_controller, missionId, this);
    if (dlg.exec() == QDialog::Accepted) m_briefingTab->selectMission(missionId);
}

void MainWindow::onAtcPlan(const QString& missionId) { AtcFlightPlanDialog(m_controller, missionId, this).exec(); }

void MainWindow::onSetUpInSim(const QString& missionId) {
    if (SimFlightDialog(m_controller, missionId, this).exec() == QDialog::Accepted) setStatusMsg(tl("X-PLANE LOADS THE FLIGHT."));
}

void MainWindow::onDeleteMission(const QString& missionId) {
    const auto found = m_controller->findMission(missionId);
    if (!found) return;

    if (confirm(tl("Confirm Delete"), tl("Delete mission %1? Edit > Undo brings it back until the program is closed.").arg(found->missionCode))) {
        m_controller->deleteMission(missionId);
    }
}

bool MainWindow::confirmDespiteConcerns(const Mission& m, MissionStatus to) {
    const bool release = to == MissionStatus::Released;
    const MissionMetrics metrics = m_controller->computeMetrics(m);
    QStringList dangers, concerns;
    for (const auto& a : metrics.alerts) {
        if (a.level == AlertLevel::Danger) dangers << tl("- %1: %2").arg(a.title, a.detail);
    }
    if (release) {
        for (const QString& c : releaseConcerns(m, m_controller->inputsFor(m), metrics, QDateTime::currentDateTimeUtc())) concerns << "- " + c;
    }
    if (dangers.isEmpty() && concerns.isEmpty()) return true;
    QStringList parts;
    if (!dangers.isEmpty()) parts << tl("%1 has %2 DANGER alert(s):\n\n%3").arg(m.missionCode).arg(dangers.size()).arg(dangers.join("\n"));
    if (!concerns.isEmpty()) parts << tl("Check before the release of %1:\n\n%2").arg(m.missionCode, concerns.join("\n"));
    parts << (release ? tl("Release anyway?") : tl("Sign the briefing anyway?"));
    return QMessageBox::warning(this, dangers.isEmpty() ? tl("Check Before Release") : tl("Danger Alerts"), parts.join("\n\n"),
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

void MainWindow::onStatusChange(const QString& missionId, MissionStatus to) {
    const auto m = m_controller->findMission(missionId);
    if (!m) return;

    if ((to == MissionStatus::Released || to == MissionStatus::Briefed) && !confirmDespiteConcerns(*m, to)) return;
    if (to == MissionStatus::Cancelled && !confirm(tl("Cancel Mission"), tl("Cancel mission %1?").arg(m->missionCode))) return;

    QString err;
    auto updated = m_controller->transitionMissionStatus(missionId, to, &err);
    if (!updated && err.contains("dispatcher", Qt::CaseInsensitive)) {
        const auto ans = QMessageBox::question(this, tl("No Dispatcher"),
                                               err + tl("\n\nOpen the settings now?"),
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
        QMessageBox::warning(this, tl("Status Not Changed"), err);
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
    PostFlightDialog dlg(m, m_controller->data().airports, ramp, trip, this);
    if (const auto rate = m_controller->hardLandingFpm(missionId); rate && !found->postFlight.recorded) {
        dlg.suggestDefect(tl("Hard landing, %1 ft/min: inspection needed").arg(qRound(*rate)));
    }
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->recordPostFlight(missionId, dlg.record(), &err)) {
        QMessageBox::warning(this, tl("Post-Flight Not Saved"), err);
        return;
    }
    for (const QString& text : dlg.defects()) {
        Defect d;
        d.text = text;
        d.missionCode = m.missionCode;
        if (!m_controller->saveDefect(m.aircraftId, d, &err)) QMessageBox::warning(this, tl("Defect Not Saved"), err);
    }
    m_briefingTab->selectMission(missionId);
}

void MainWindow::onOpenBriefing(const QString& missionId) {
    m_briefingTab->selectMission(missionId);
    m_tabs->setCurrentWidget(m_briefingTab);
}

void MainWindow::onOpenDebrief(const QString& missionId) {
    DebriefDialog dlg(m_controller, missionId, this);
    dlg.exec();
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
        QMessageBox::warning(this, tl("Airport Not Saved"), err);
    }
    return false;
}

bool MainWindow::editAircraft(const std::optional<Aircraft>& initial) {
    AircraftDialog dlg(initial, m_controller->aircraftFiles().types, this, initial ? m_controller->burnHistoryOf(initial->id) : BurnHistory{});
    if (m_controller->xplaneClient()->isActive()) dlg.setSimAircraft(m_controller->xplaneClient()->aircraftState().simAircraft);
    while (dlg.exec() == QDialog::Accepted) {
        QString err;
        if (m_controller->saveAircraft(dlg.resultAircraft(), &err)) return true;
        QMessageBox::warning(this, tl("Aircraft Not Saved"), err);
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

void MainWindow::onAirportNotices(const QStringList& airportIds) {
    QList<Airport> airports;
    for (const QString& id : airportIds) {
        const Airport* a = m_controller->findAirport(id);
        if (a && std::none_of(airports.cbegin(), airports.cend(), [&](const Airport& b) { return b.id == a->id; })) airports << *a;
    }
    if (airports.isEmpty()) return;
    NoticesDialog dlg(airports, this);
    if (dlg.exec() == QDialog::Accepted) m_controller->saveNotices(dlg.notices());
}

void MainWindow::onDownloadRunways() {
    if (m_runwayProgress) return;
    const auto ans = QMessageBox::question(
        this, tl("Download Runway Data"),
        tl("Download the OurAirports runway list (about 4 MB) from davidmegginson.github.io and add runways "
        "to every airport in the directory?\n\nA copy is kept next to the data file for airports added later."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (ans != QMessageBox::Yes) return;
    m_runwayProgress = new QProgressDialog(tl("Downloading OurAirports runways.csv..."), QString(), 0, 0, this);
    m_runwayProgress->setWindowTitle(tl("Runway Data"));
    m_runwayProgress->setWindowModality(Qt::WindowModal);
    m_runwayProgress->setMinimumDuration(0);
    m_runwayProgress->show();
    m_controller->downloadRunwayDatabase();
}

void MainWindow::onImportRunwaysFile() {
    const QString path = QFileDialog::getOpenFileName(this, tl("Load OurAirports runways.csv"), QString{},
                                                      tl("CSV Files (*.csv);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tl("Runway Import Failed"), f.errorString());
        return;
    }
    showRunwayImportResult(m_controller->importRunwayDatabase(f.readAll(), true));
}

void MainWindow::onImportXPlaneParking() {
    const ParkingImportResult res = m_controller->importXPlaneParkingSpots();
    if (!res.ok) {
        QMessageBox::warning(this, tl("X-Plane Parking Import Failed"), res.error);
        return;
    }
    QString msg = tl("Imported %1 parking stand(s) across %2 airport(s) from X-Plane apt.dat.")
                      .arg(res.spots)
                      .arg(res.airportsUpdated);
    if (!res.notFound.isEmpty()) {
        msg += tl("\n\nNo parking stands found in X-Plane for: %1").arg(res.notFound.join(", "));
    }
    QMessageBox::information(this, tl("X-Plane Parking Import"), msg);
}

void MainWindow::showRunwayImportResult(const RunwayImportResult& res) {
    if (!res.ok) {
        QMessageBox::warning(this, tl("Runway Import Failed"), res.error);
        return;
    }
    QString msg = tl("Runways added to %1 airport(s) (%2 runways).").arg(res.airportsUpdated).arg(res.runways);
    if (!res.notFound.isEmpty()) {
        msg += tl("\n\nNot in the runway list: %1").arg(res.notFound.join(", "));
    }
    QMessageBox::information(this, tl("Runway Import"), msg);
}

void MainWindow::onDeleteAirport(const QString& airportId) {
    const Airport* found = m_controller->findAirport(airportId);
    if (!found) return;
    const QString label = found->icao + " (" + found->name + ")";

    if (!confirm(tl("Confirm Delete"), tl("Delete airport ") + label + "?")) return;

    const DeleteResult res = m_controller->deleteAirport(airportId);
    if (!res.ok) {
        QMessageBox::warning(this, tl("Cannot Delete Airport"), res.error);
    }
}

void MainWindow::onAddAircraft() {
    editAircraft(std::nullopt);
}

void MainWindow::onImportAircraftFile() {
    const QString path = QFileDialog::getOpenFileName(this, tl("Add Aircraft File"), QString{},
                                                      tl("Aircraft File (*.json);;All Files (*)"));
    if (!path.isEmpty()) addAircraftFile(path);
}

void MainWindow::addAircraftFile(const QString& path) {
    const QString target = m_controller->aircraftFileTarget(path);
    if (QFileInfo::exists(target) && QFileInfo(target) != QFileInfo(path) &&
        QMessageBox::question(this, tl("Add Aircraft File"),
                              tl("There is already an aircraft file named %1. Replace it?")
                                  .arg(QFileInfo(target).fileName())) != QMessageBox::Yes) {
        return;
    }

    QString err;
    const auto added = m_controller->importAircraftFile(path, &err);
    if (!added) {
        QMessageBox::warning(this, tl("Aircraft File Not Added"), err);
        return;
    }
    QStringList tails;
    for (const Aircraft& ac : m_controller->data().aircraft) {
        const PerformanceTables* used = m_controller->performanceTablesFor(&ac);
        if (used && used->fileName == added->fileName) tails << ac.tailNumber;
    }
    QMessageBox::information(
        this, tl("Aircraft File Added"),
        tl("%1 (%2) was added.\n\n%3")
            .arg(added->name, added->icaoTypes.join(", "),
                 tails.isEmpty() ? tl("No aircraft in your fleet uses it yet. It is used for aircraft with one of these ICAO types.")
                                 : tl("Used for: ") + tails.join(", ") + "."));
    showAircraftFileProblems();
}

void MainWindow::onEditAircraftFile() {
    const QString path = QFileDialog::getOpenFileName(this, tl("Edit Aircraft File"), m_controller->prepareAircraftFilesFolder(), tl("Aircraft File (*.json)"));
    if (path.isEmpty()) return;
    QString error;
    if (!AircraftFileDialog::readFile(path, &error)) {
        QMessageBox::warning(this, tl("Edit Aircraft File"), QFileInfo(path).fileName() + tl(" cannot be edited here.\n\n") + error);
        return;
    }
    editAircraftFile(path);
}

void MainWindow::editAircraftFile(const QString& path) {
    AircraftFileDialog dlg(m_controller, path, this);
    if (dlg.exec() == QDialog::Accepted) showAircraftFileProblems();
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
        m_fileProblems = new QMessageBox(QMessageBox::Warning, tl("Aircraft Files"), {}, QMessageBox::Ok, dialog ? dialog : this);
        m_fileProblems->setAttribute(Qt::WA_DeleteOnClose);
        m_fileProblems->setModal(false);
        m_fileProblems->setTextFormat(Qt::PlainText);
    }
    m_fileProblems->setText(tl("Some aircraft files are not used:\n\n") + problems.join("\n") +
                            tl("\n\nCorrect them in Airline > Open Aircraft Files Folder. They are read again as soon as you save."));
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

    if (!confirm(tl("Confirm Delete"), tl("Delete aircraft ") + label + "?")) return;

    const DeleteResult res = m_controller->deleteAircraft(aircraftId);
    if (!res.ok) {
        QMessageBox::warning(this, tl("Cannot Delete Aircraft"), res.error);
    }
}

void MainWindow::onExportBackup() {
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString defName = docsDir + "/apron-dispatch-backup-" +
                            QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd") + ".json";
    const QString path = QFileDialog::getSaveFileName(
        this, tl("Back Up Data"), defName, tl("JSON Files (*.json)"));
    if (path.isEmpty()) return;

    QString err;
    if (!m_controller->exportBackup(path, &err)) {
        QMessageBox::critical(this, tl("Backup Failed"), err);
    }
}

void MainWindow::onExportCalendar() {
    int count = 0;
    const QByteArray calendar = m_controller->calendarOfPlannedFlights(QDateTime::currentDateTimeUtc(), &count);
    if (count == 0) {
        QMessageBox::information(this, tl("Export Calendar"), tl("There is no planned flight to come."));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(this, tl("Export Calendar"),
                                                      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/apron-schedule.ics",
                                                      tl("Calendar Files (*.ics)"));
    if (path.isEmpty()) return;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(calendar) != calendar.size() || !file.commit()) {
        QMessageBox::critical(this, tl("Export Calendar"), tl("The file could not be written: %1").arg(file.errorString()));
        return;
    }
    setStatusMsg(tl("%1 FLIGHT(S) WRITTEN TO %2.").arg(count).arg(QDir::toNativeSeparators(path)));
}

void MainWindow::onImportBackup() {
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getOpenFileName(
        this, tl("Restore Backup"), docsDir, tl("JSON Files (*.json)"));
    if (path.isEmpty()) return;

    const auto ans = QMessageBox::warning(
        this, tl("Restore Backup"),
        tl("Replace ALL current missions, airports, aircraft and settings with the contents of\n") + path +
            tl("\n\nA safety copy of the current data is saved first next to the data file."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) return;

    QString err;
    if (!m_controller->importBackup(path, &err)) {
        QMessageBox::critical(this, tl("Import Failed"), err);
    }
}

void MainWindow::onSettings() {
    SettingsDialog dlg(m_controller->data().settings, this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->saveSettings(m_controller->data().defaultCaptain, dlg.settings(), &err)) {
        QMessageBox::warning(this, tl("Settings Not Saved"), err);
    }
}

void MainWindow::onCrewOverview() {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    CrewDialog(m_controller->crewStatus(now), m_controller->data().settings.crewLimits, now, this).exec();
}

void MainWindow::onAirlineProfile() {
    AirlineDialog dlg(m_controller->data(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    QString err;
    if (!m_controller->saveAirline(dlg.defaultCaptain(), dlg.settings(), dlg.crew(), &err)) {
        QMessageBox::warning(this, tl("Airline Not Saved"), err);
    }
}

void MainWindow::onWebView() {
    WebViewDialog(m_controller, m_webServer, this).exec();
}

namespace {
enum class DroppedFile { None, Plan, Aircraft };
DroppedFile droppedFile(const QString& path) {
    if (path.endsWith(".lnmpln", Qt::CaseInsensitive)) return DroppedFile::Plan;
    return path.endsWith(".json", Qt::CaseInsensitive) ? DroppedFile::Aircraft : DroppedFile::None;
}
QString onlyFileOf(const QMimeData* data) {
    const QList<QUrl> urls = data->urls();
    return urls.size() == 1 && urls.first().isLocalFile() ? urls.first().toLocalFile() : QString();
}
} // namespace

bool MainWindow::openFile(const QString& path) {
    switch (droppedFile(path)) {
        case DroppedFile::Plan: newMissionFromLnmPlan(path); return true;
        case DroppedFile::Aircraft: addAircraftFile(path); return true;
        case DroppedFile::None: break;
    }
    return false;
}

void MainWindow::openFromSecondStart(const QString& file) {
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
    if (file.isEmpty()) return;
    // The form that is being filled in comes first
    if (QApplication::activeModalWidget()) setStatusMsg(tl("CLOSE THE OPEN WINDOW FIRST, THEN OPEN THE FILE AGAIN."));
    else if (!openFile(file)) setStatusMsg(tl("CANNOT OPEN ") + QFileInfo(file).fileName().toUpper() + ".");
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!m_controller->isReadOnly() && droppedFile(onlyFileOf(event->mimeData())) != DroppedFile::None) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QString path = onlyFileOf(event->mimeData());
    event->acceptProposedAction();
    // Not from within the drop: the window that the file came from would wait for the dialog
    QMetaObject::invokeMethod(this, [this, path]() { openFile(path); }, Qt::QueuedConnection);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    const LiveFlightMilestones& ms = m_controller->flightMilestones();
    const bool flying = m_controller->isXPlaneConnected() && ms.airborneSeen && ms.onBlockUtc.isEmpty();
    if (flying && !m_controller->isReadOnly() &&
        QMessageBox::question(this, tl("Flight in Progress"),
                              tl("A flight is being recorded. What was recorded so far is kept, and goes on when you open the "
                              "program again. The landing is missed if the program is closed at that moment.\n\nClose now?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::startWebViewIfWanted() {
    if (!m_controller->data().settings.webServerAutoStart) return;
    QString error;
    if (!m_webServer->start(&error)) setStatusMsg(tl("WEB VIEW NOT STARTED: ") + error);
}

void MainWindow::checkForUpdatesIfWanted() {
    if (QSettings().value("updates/atStartup", false).toBool()) onCheckForUpdates(true);
}

// At startup only a new version is worth a message: no internet, or nothing new, goes to the status bar.
void MainWindow::onCheckForUpdates(bool atStartup) {
    if (m_updates) return; // still asking
    m_updates = new UpdateChecker(this);
    const auto show = [this, atStartup](const QString& status, const QString& text, const QUrl& page) {
        m_updates->deleteLater();
        m_updates = nullptr;
        setStatusMsg(status);
        if (atStartup && page.isEmpty()) return;
        auto* box = new QMessageBox(QMessageBox::Information, tl("New Version"), text, QMessageBox::Close, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setModal(false);
        box->setTextFormat(Qt::PlainText);
        auto* always = new QCheckBox(tl("Check every time the program starts"), box);
        always->setChecked(QSettings().value("updates/atStartup", false).toBool());
        connect(always, &QCheckBox::toggled, box, [](bool on) { QSettings().setValue("updates/atStartup", on); });
        box->setCheckBox(always);
        if (!page.isEmpty()) {
            connect(box->addButton(tl("Open Download Page"), QMessageBox::ActionRole), &QPushButton::clicked, box,
                    [page]() { QDesktopServices::openUrl(page); });
        }
        box->show();
    };
    const QString running = QApplication::applicationVersion();
    connect(m_updates, &UpdateChecker::finished, this, [show, running](const std::optional<ReleaseInfo>& newer) {
        if (!newer) show(tl("NO NEWER VERSION THAN ") + running + ".", tl("%1 %2 is the newest version.").arg(kAppName, running), {});
        else show(tl("NEW VERSION: ") + newer->version, tl("%1 %2 is there. You have %3.\n\nThe download page says what is new. Your data stays.")
                                                        .arg(kAppName, newer->version, running), newer->page);
    });
    connect(m_updates, &UpdateChecker::failed, this, [show](const QString& error) {
        show(tl("NO ANSWER ABOUT NEW VERSIONS."), tl("GitHub could not be asked for new versions:\n") + error, {});
    });
    m_updates->check(running);
}

void MainWindow::showCrashReport(const QString& reportFile) {
    auto* box = new QMessageBox(QMessageBox::Warning, tl("Crash Report"),
                                tl("%1 stopped unexpectedly the last time. Your saved data is not affected.\n\n"
                                        "A report was written on this PC. It was not sent to anyone. To have the problem "
                                        "corrected, copy it into a bug report on the page where you downloaded the program, "
                                        "and say what you were doing.").arg(kAppName),
                                QMessageBox::Close, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(false); // the program can be used meanwhile
    QPushButton* copy = box->addButton(tl("Copy Report"), QMessageBox::ActionRole);
    QPushButton* folder = box->addButton(tl("Open Folder"), QMessageBox::ActionRole);
    copy->disconnect(); // these two leave the message open
    folder->disconnect();
    QFile file(reportFile);
    const QString text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
    box->setDetailedText(text); // to read it before passing it on
    connect(copy, &QPushButton::clicked, this, [this, text]() {
        QApplication::clipboard()->setText(text);
        setStatusMsg(tl("CRASH REPORT COPIED."));
    });
    connect(folder, &QPushButton::clicked, this, [reportFile]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(reportFile).absolutePath()));
    });
    box->show();
}

void MainWindow::onAbout() {
    QMessageBox::about(
        this,
        tl("About ", "program") + kAppName,
        QString("%1 %2\n").arg(kAppName, QApplication::applicationVersion()) +
        tl("Flight dispatch and mission briefing for flight simulators\n\n"
        "Copyright (C) 2026 Apron Dispatch. Free software under the GNU General Public License, version 3, "
        "WITHOUT ANY WARRANTY. You may share and change it under the terms in the LICENSE file. "
        "The source code is on the page where you downloaded it.\n\n"
        "Built with C++20 & Qt6 Widgets (Classic Windows Style).\n"
        "4-Layer Architecture: Domain | Services | App Controller & Models | Printing & UI\n"
        "Weather: aviationweather.gov (NOAA), X-Plane. Runways: OurAirports (public domain).\n"
        "Map data: \u00A9 OpenStreetMap contributors (ODbL), openstreetmap.org/copyright\n"
        "Not for real-world flight operations.\n\n"
        "Data File: ") + m_controller->storageLocation());
}

} // namespace apron
