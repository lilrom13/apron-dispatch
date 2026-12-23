#pragma once

#include "app/DispatchController.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

// Airports on the way with both legs worked out. The chosen one makes two legs of the mission.
class FuelStopDialog : public QDialog {
    Q_OBJECT
public:
    FuelStopDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

    void accept() override;

private:
    void refresh();

    DispatchController* m_controller;
    const QString m_missionId;
    QList<FuelStop> m_stops;
    QLabel* m_flight = nullptr;
    QSpinBox* m_ground = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_note = nullptr;
    QPushButton* m_use = nullptr;
};

} // namespace apron
