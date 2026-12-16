#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QSortFilterProxyModel;

namespace apron {

class DispatchController;
class RecordTable;

class FleetTab : public QWidget {
    Q_OBJECT
public:
    explicit FleetTab(DispatchController* controller, QWidget* parent = nullptr);

signals:
    void addAircraftRequested();
    void importLnmPerfRequested();
    void editAircraftRequested(const QString& aircraftId);
    void deleteAircraftRequested(const QString& aircraftId);

private:
    void updateButtons();

    DispatchController* m_controller = nullptr;
    QSortFilterProxyModel* m_proxy = nullptr;

    QLabel* m_countLabel = nullptr;
    RecordTable* m_table = nullptr;
    QPushButton* m_btnEdit = nullptr;
    QPushButton* m_btnDel = nullptr;
};

} // namespace apron
