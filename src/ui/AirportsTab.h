#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QSortFilterProxyModel;

namespace apron {

class DispatchController;
class RecordTable;
class RefreshWhenShown;

class AirportsTab : public QWidget {
    Q_OBJECT
public:
    explicit AirportsTab(DispatchController* controller, QWidget* parent = nullptr);

signals:
    void addAirportRequested();
    void lookupOnlineRequested();
    void downloadRunwaysRequested();
    void importRunwaysFileRequested();
    void importXPlaneParkingRequested();
    void editAirportRequested(const QString& airportId);
    void noticesRequested(const QString& airportId);
    void deleteAirportRequested(const QString& airportId);

private:
    void updateButtons();

    DispatchController* m_controller = nullptr;
    QSortFilterProxyModel* m_proxy = nullptr;

    QLineEdit* m_search = nullptr;
    QLabel* m_countLabel = nullptr;
    RecordTable* m_table = nullptr;
    RefreshWhenShown* m_refresh = nullptr;
    QPushButton* m_btnEdit = nullptr;
    QPushButton* m_btnDel = nullptr;
    QPushButton* m_btnNotices = nullptr;
};

} // namespace apron
