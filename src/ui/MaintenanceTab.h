#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;

namespace apron {

class DispatchController;

// Airframe hours / cycles and maintenance due status for every aircraft.
class MaintenanceTab : public QWidget {
    Q_OBJECT
public:
    explicit MaintenanceTab(DispatchController* controller, QWidget* parent = nullptr);

signals:
    void editAircraftRequested(const QString& aircraftId);

private:
    void refresh();
    void refreshItems();
    QString selectedAircraftId() const;

    DispatchController* m_controller = nullptr;
    QTableWidget* m_fleet = nullptr;
    QTableWidget* m_items = nullptr;
    QLabel* m_itemsLabel = nullptr;
    QPushButton* m_btnDone = nullptr;
    QPushButton* m_btnEdit = nullptr;
};

} // namespace apron
