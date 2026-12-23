#pragma once

#include "app/DispatchController.h"
#include "domain/SimFlight.h"
#include "services/SimFlightStarter.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QRadioButton;

namespace apron {

// Puts the aircraft of a mission on its stand in X-Plane, at the time of the mission
class SimFlightDialog : public QDialog {
    Q_OBJECT
public:
    SimFlightDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr, quint16 xplanePort = 8086);

    SimFlight flight() const; // as chosen now

private:
    enum class Sim { Asking, Ready, TooOld, NotRunning, Busy };
    void fillAircraft(const Aircraft* own);
    void fillPlaces(const Mission& mission, const Airport& from);
    void showSim(Sim sim, const QString& version = {});
    void begin();
    void keepAircraftFile();

    DispatchController* m_controller;
    const QString m_missionId;
    const QString m_folder;
    SimFlightStarter* m_starter;
    Airport m_from;
    QDateTime m_atStand; // UTC: some time before the departure
    Sim m_sim = Sim::Asking;
    QComboBox* m_aircraft = nullptr;
    QComboBox* m_place = nullptr;
    QRadioButton* m_missionTime = nullptr;
    QRadioButton* m_realTime = nullptr;
    QCheckBox* m_route = nullptr;
    QLabel* m_state = nullptr;
    QPushButton* m_start = nullptr;
};

} // namespace apron
