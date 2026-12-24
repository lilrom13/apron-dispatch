#include "SimFlightDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/RunwayPlanning.h"
#include "services/FmsPlanWriter.h"
#include "services/XPlaneWeatherReader.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cstdlib>

namespace apron {

namespace {
constexpr int kMinutesAtStand = 30;       // for the cockpit work before the departure
constexpr int kNowIsTheMissionMin = 120;  // the departure is so near that the real time fits
const char* const kStand = "stand:";
const char* const kRunway = "runway:";
}

SimFlightDialog::SimFlightDialog(DispatchController* controller, const QString& missionId, QWidget* parent, quint16 xplanePort)
    : QDialog(parent), m_controller(controller), m_missionId(missionId),
      m_folder(XPlaneWeatherReader::detectXPlaneFolder(controller->data().settings.xplaneFolder)), m_starter(new SimFlightStarter(this, xplanePort)) {
    const auto mission = controller->findMission(missionId);
    setWindowTitle(tl("Set Up in X-Plane") + (mission ? " - " + mission->missionCode : QString()));
    resize(640, 0);
    m_aircraft = new QComboBox(this);
    m_aircraft->setObjectName("aircraft");
    m_place = new QComboBox(this);
    m_place->setObjectName("place");
    m_missionTime = new QRadioButton(this);
    m_realTime = new QRadioButton(tl("The real time of now"), this);
    m_route = new QCheckBox(tl("Send the route to X-Plane too, to load it in the FMC or GPS"), this);
    m_state = new QLabel(this);
    m_state->setWordWrap(true);
    m_start = new QPushButton(this);
    m_start->setDefault(true);
    auto* close = new QPushButton(tl("Close"), this);
    if (mission) {
        fillAircraft(controller->findAircraft(mission->aircraftId));
        if (const Airport* from = controller->findAirport(mission->departureAirportId)) {
            m_from = *from;
            fillPlaces(*mission, m_from);
        }
        if (const QDateTime etd = parseUtcDateTime(mission->departureDateTimeUtc); etd.isValid()) {
            m_atStand = etd.addSecs(-kMinutesAtStand * 60);
            m_missionTime->setText(tl("%1 local, %2 minutes before the departure")
                                       .arg(textLocale().toString(airportClock(m_from, m_atStand), "d MMM HH:mm")).arg(kMinutesAtStand));
            const bool now = std::abs(QDateTime::currentDateTimeUtc().secsTo(etd)) < kNowIsTheMissionMin * 60;
            (now ? m_realTime : m_missionTime)->setChecked(true);
        } else {
            m_missionTime->setText(tl("The mission has no departure time"));
            m_missionTime->setEnabled(false);
            m_realTime->setChecked(true);
        }
        m_route->setEnabled(mission->proposedRoute.hasRoute);
        m_route->setChecked(mission->proposedRoute.hasRoute);
    }

    auto* times = new QVBoxLayout;
    times->addWidget(m_missionTime);
    times->addWidget(m_realTime);
    auto* form = new QFormLayout;
    form->addRow(tl("Aircraft:"), m_aircraft);
    form->addRow(tl("From:"), m_place);
    form->addRow(tl("Time:"), times);
    form->addRow("", m_route);
    auto* note = new QLabel(tl("X-Plane chooses the fuel and the load. When the flight is ready, <b>APPLY LOAD</b> in the cockpit window of Apron Dispatch loads those of the mission."), this);
    note->setWordWrap(true);
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(m_start);
    bottom->addWidget(close);
    auto* root = new QVBoxLayout(this);
    root->addLayout(form);
    root->addWidget(note);
    root->addWidget(m_state);
    root->addLayout(bottom);

    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_start, &QPushButton::clicked, this, &SimFlightDialog::begin);
    connect(m_starter, &SimFlightStarter::ready, this, [this](const QString& version) { showSim(Sim::Ready, version); });
    connect(m_starter, &SimFlightStarter::tooOld, this, [this](const QString& version) { showSim(Sim::TooOld, version); });
    connect(m_starter, &SimFlightStarter::notRunning, this, [this]() { showSim(Sim::NotRunning); });
    connect(m_starter, &SimFlightStarter::started, this, &QDialog::accept);
    connect(m_starter, &SimFlightStarter::failed, this, [this](const QString& error) {
        QMessageBox::warning(this, tl("Flight Not Started"), error);
        showSim(Sim::Asking);
        m_starter->look();
    });
    showSim(Sim::Asking);
    m_starter->look();
}

void SimFlightDialog::fillAircraft(const Aircraft* own) {
    const QString type = own ? own->icaoType.trimmed().toUpper() : QString();
    QList<XPlaneAircraftFile> all = findXPlaneAircraft(m_folder);
    std::stable_partition(all.begin(), all.end(), [&](const XPlaneAircraftFile& a) { return !type.isEmpty() && a.icaoType == type; });
    int chosen = -1;
    for (const XPlaneAircraftFile& a : all) {
        m_aircraft->addItem(a.icaoType.isEmpty() ? a.name : QString("%1 (%2)").arg(a.name, a.icaoType), a.path);
        m_aircraft->setItemData(m_aircraft->count() - 1, a.path, Qt::ToolTipRole);
        if (own && a.path == own->xplaneFile) chosen = m_aircraft->count() - 1;
        else if (chosen < 0 && !type.isEmpty() && a.icaoType == type) chosen = 0;
    }
    m_aircraft->setCurrentIndex(chosen);
    m_aircraft->setPlaceholderText(all.isEmpty() ? tl("No aircraft found: choose the X-Plane folder in File > Settings") : tl("Choose the aircraft to fly"));
}

void SimFlightDialog::fillPlaces(const Mission& mission, const Airport& from) {
    for (const ParkingSpot& p : from.parkingSpots) m_place->addItem(tl("%1, stand %2").arg(from.icao, p.name), kStand + p.name);
    for (const Runway& r : from.runways) {
        if (r.closed) continue;
        for (const QString& end : {r.leIdent, r.heIdent}) {
            if (const QString ident = normalizeRunwayIdent(end); !ident.isEmpty()) m_place->addItem(tl("%1, runway %2").arg(from.icao, ident), kRunway + ident);
        }
    }
    int at = -1;
    if (const ParkingSpot* planned = from.findParkingSpot(mission.departureParking)) at = m_place->findData(kStand + planned->name);
    const auto& best = m_controller->computeMetrics(mission).depRunway.end; // the planned runway, else the one into the wind
    if (at < 0 && best) at = m_place->findData(kRunway + best->ident);
    m_place->setCurrentIndex(at);
    m_place->setPlaceholderText(m_place->count() == 0 ? tl("No stand or runway is known at ") + from.icao : tl("Choose where to start"));
}

void SimFlightDialog::showSim(Sim sim, const QString& version) {
    m_sim = sim;
    const QString name = version.isEmpty() ? QString("X-Plane") : "X-Plane " + version;
    const bool program = !SimFlightStarter::programIn(m_folder).isEmpty();
    switch (sim) {
    case Sim::Asking: m_state->setText(tl("Looking for X-Plane on this computer ...")); break;
    case Sim::Ready: m_state->setText(name + tl(" is running. <b>This ends the flight that is loaded there.</b>")); break;
    case Sim::TooOld: m_state->setText(name + tl(" is running, but this needs X-Plane 12.4 or newer. Choose the aircraft and the stand there by hand.")); break;
    case Sim::NotRunning:
        m_state->setText(program ? tl("X-Plane is not running on this computer: it will be started with this flight. This needs X-Plane 12.4 or newer.")
                                 : tl("X-Plane is not running, and it was not found on this computer. Choose its folder in File > Settings."));
        break;
    case Sim::Busy: m_state->setText(tl("X-Plane is loading the flight. This takes a minute or more; you can close this window.")); break;
    }
    m_state->setStyleSheet(themed(sim == Sim::TooOld || (sim == Sim::NotRunning && !program) ? "color:#900000;" : "color:#444444;"));
    m_start->setText(sim == Sim::NotRunning ? tl("Start X-Plane") : tl("Start This Flight"));
    m_start->setEnabled(sim == Sim::Ready || (sim == Sim::NotRunning && program));
}

SimFlight SimFlightDialog::flight() const {
    SimFlight f;
    f.aircraftFile = m_aircraft->currentData().toString();
    f.airport = m_from.icao.trimmed().toUpper();
    const QString place = m_place->currentData().toString();
    if (place.startsWith(kStand)) f.stand = place.mid(static_cast<int>(qstrlen(kStand)));
    else if (place.startsWith(kRunway)) f.runway = place.mid(static_cast<int>(qstrlen(kRunway)));
    if (m_missionTime->isChecked() && m_atStand.isValid()) f.localTime = airportClock(m_from, m_atStand);
    return f;
}

void SimFlightDialog::keepAircraftFile() {
    const auto mission = m_controller->findMission(m_missionId);
    const Aircraft* own = mission ? m_controller->findAircraft(mission->aircraftId) : nullptr;
    const QString file = m_aircraft->currentData().toString();
    if (!own || own->xplaneFile == file) return;
    Aircraft changed = *own;
    changed.xplaneFile = file;
    m_controller->saveAircraft(changed);
}

void SimFlightDialog::begin() {
    const SimFlight f = flight();
    if (f.aircraftFile.isEmpty() || (f.stand.isEmpty() && f.runway.isEmpty())) {
        QMessageBox::information(this, tl("Set Up in X-Plane"), f.aircraftFile.isEmpty() ? tl("Choose the aircraft first.") : tl("Choose a stand or a runway first."));
        return;
    }
    keepAircraftFile();
    if (const auto mission = m_controller->findMission(m_missionId); mission && m_route->isChecked()) {
        QString error;
        if (!writeFmsPlan(*mission, m_controller->data().settings.xplaneFolder, &error)) QMessageBox::warning(this, tl("Route Not Sent"), error);
    }
    if (m_sim == Sim::NotRunning) {
        QString error;
        if (SimFlightStarter::startProgram(m_folder, simFlightJson(f), &error)) accept();
        else QMessageBox::warning(this, tl("X-Plane Not Started"), error);
        return;
    }
    showSim(Sim::Busy);
    m_starter->start(simFlightJson(f));
}

} // namespace apron
