#pragma once

#include "app/DispatchController.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

// Several legs with the same aircraft and crew in one go. The table shows what they would be as it is typed.
class TripDialog : public QDialog {
    Q_OBJECT
public:
    explicit TripDialog(const DispatchController* controller, QWidget* parent = nullptr);

    TripRequest request() const;

private:
    void refresh();

    const DispatchController* m_controller;
    QLineEdit* m_airports = nullptr;
    QLineEdit* m_title = nullptr;
    QDateTimeEdit* m_departure = nullptr;
    QSpinBox* m_turnaround = nullptr;
    QComboBox* m_aircraft = nullptr;
    QComboBox* m_captain = nullptr;
    QComboBox* m_firstOfficer = nullptr;
    QComboBox* m_type = nullptr;
    QTableWidget* m_legs = nullptr;
    QLabel* m_summary = nullptr;
    QPushButton* m_create = nullptr;
    QCheckBox* m_routes = nullptr;
};

} // namespace apron
