#pragma once

#include "domain/Models.h"
#include <QDialog>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace apron {

// Records actual block/flight times, fuel and crew after a flight; completes the mission.
class PostFlightDialog : public QDialog {
    Q_OBJECT
public:
    PostFlightDialog(const Mission& mission, const QList<Airport>& airports, int plannedRampFuelLbs, int plannedTripFuelLbs,
                     QWidget* parent = nullptr);

    PostFlightRecord record() const;
    QStringList defects() const; // new ones for the technical log
    void suggestDefect(const QString& text);

private:
    void updateSummary();
    void onAccept();

    Mission m_mission;
    int m_plannedTripFuelLbs = 0;
    std::pair<int, int> m_fuelBefore; // out and in, in pounds, as the form opened

    QDateTimeEdit* m_offBlock = nullptr;
    QDateTimeEdit* m_takeoff = nullptr;
    QDateTimeEdit* m_landing = nullptr;
    QDateTimeEdit* m_onBlock = nullptr;
    QCheckBox* m_hasAirborne = nullptr;
    QSpinBox* m_fuelOut = nullptr;
    QSpinBox* m_fuelIn = nullptr;
    QSpinBox* m_landings = nullptr;
    QComboBox* m_landedAt = nullptr;
    QLineEdit* m_pic = nullptr;
    QLineEdit* m_sic = nullptr;
    QPlainTextEdit* m_remarks = nullptr;
    QPlainTextEdit* m_defects = nullptr;
    QLabel* m_summary = nullptr;
};

} // namespace apron
