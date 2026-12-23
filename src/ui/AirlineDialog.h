#pragma once

#include "domain/Models.h"
#include <QDialog>

class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QImage;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

// The airline the user flies for: its name, code and callsign, and its crew.
class AirlineDialog : public QDialog {
    Q_OBJECT
public:
    explicit AirlineDialog(const AppData& data, QWidget* parent = nullptr);

    DispatchSettings settings() const; // with the airline fields changed
    QString defaultCaptain() const;
    QList<CrewMember> crew() const;

    void setLogo(const QString& base64);
    void setColour(const QString& name); // "#0a246a", empty = none
    static QString logoFromPicture(const QImage& picture); // as kept in the settings

private:
    void chooseLogo();
    void chooseColour();
    void onAccept();
    void addCrewRow(const CrewMember& member);
    void fillCaptains(); // offers the crew's captains as default captain

    DispatchSettings m_initial;
    QLineEdit* m_name = nullptr;
    QLineEdit* m_code = nullptr;
    QLineEdit* m_callsign = nullptr;
    QLabel* m_logoPicture = nullptr;
    QPushButton* m_removeLogo = nullptr;
    QPushButton* m_colour = nullptr;
    QPushButton* m_removeColour = nullptr;
    QComboBox* m_defaultCaptain = nullptr;
    QTableWidget* m_crew = nullptr;
    QGroupBox* m_money = nullptr;
    QLineEdit* m_currency = nullptr;
    QDoubleSpinBox* m_fuelPrice = nullptr;
    QSpinBox* m_crewCost = nullptr;
    QSpinBox* m_airportFee = nullptr;
    QSpinBox* m_maxDuty = nullptr;
    QSpinBox* m_minRest = nullptr;
    QSpinBox* m_maxHours = nullptr;
    QSpinBox* m_turnaround = nullptr;
    QSpinBox* m_minCeiling = nullptr;
    QDoubleSpinBox* m_minVisibility = nullptr;
    QSpinBox* m_maxWind = nullptr;
};

} // namespace apron
