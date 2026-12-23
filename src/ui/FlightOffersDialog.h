#pragma once

#include "app/DispatchController.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace apron {

// Made-up customers to choose a flight from. The chosen one opens as a new mission.
class FlightOffersDialog : public QDialog {
    Q_OBJECT
public:
    explicit FlightOffersDialog(const DispatchController* controller, QWidget* parent = nullptr);

    std::optional<Mission> chosen() const;

private:
    void refresh();

    const DispatchController* m_controller;
    QComboBox* m_aircraft = nullptr;
    QComboBox* m_longest = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_note = nullptr;
    QPushButton* m_take = nullptr;
    quint32 m_seed = 0;
    QList<FlightOffer> m_offers;
};

} // namespace apron
