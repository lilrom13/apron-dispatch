#pragma once

#include "domain/NearbyAirports.h"

#include <QDialog>

class QLabel;
class QTableWidget;

namespace apron {

class DispatchController;

// The nearest airports around the aircraft in X-Plane, kept up to date while it is open.
class NearbyAirportsDialog : public QDialog {
    Q_OBJECT
public:
    explicit NearbyAirportsDialog(DispatchController* controller, QWidget* parent = nullptr);

private:
    void refresh();
    void showReport();

    DispatchController* m_controller;
    QTableWidget* m_table = nullptr;
    QLabel* m_note = nullptr;
    QLabel* m_report = nullptr;
    QList<NearbyAirport> m_shown;
};

} // namespace apron
