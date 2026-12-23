#pragma once

#include <QWidget>

class QCheckBox;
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
    void refreshDefects();
    void editDefect(bool isNew);
    QWidget* buildTechnicalLog();
    QString selectedAircraftId() const;

    DispatchController* m_controller = nullptr;
    QTableWidget* m_fleet = nullptr;
    QTableWidget* m_items = nullptr;
    QLabel* m_itemsLabel = nullptr;
    QPushButton* m_btnDone = nullptr;
    QPushButton* m_btnEdit = nullptr;
    QTableWidget* m_defects = nullptr;
    QCheckBox* m_showFixed = nullptr;
    QPushButton* m_btnReport = nullptr;
    QPushButton* m_btnDefect = nullptr;
};

} // namespace apron
