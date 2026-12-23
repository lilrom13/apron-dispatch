#pragma once

#include "domain/DepartureTimes.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace apron {

// One mission at many times of departure, with the alerts of each. The caller uses the chosen time.
class DepartureTimesDialog : public QDialog {
    Q_OBJECT
public:
    using WorkOut = std::function<MissionMetrics(const Mission&)>;
    DepartureTimesDialog(const Mission& mission, const Airport* dep, const Airport* arr, WorkOut workOut, QWidget* parent = nullptr);

    QDateTime chosenTime() const; // UTC, invalid without one

private:
    void refresh();

    const Mission m_mission;
    const std::optional<Airport> m_dep;
    const std::optional<Airport> m_arr;
    const WorkOut m_workOut;
    DepartureComparison m_result;
    QComboBox* m_range = nullptr;
    QComboBox* m_step = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_always = nullptr;
    QPushButton* m_use = nullptr;
};

} // namespace apron
