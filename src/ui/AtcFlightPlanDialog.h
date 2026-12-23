#pragma once

#include "domain/AtcFlightPlan.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace apron {

class DispatchController;

// The ICAO flight plan of a mission, to copy or to file with VATSIM or IVAO. Callsign and equipment stay with the aircraft.
class AtcFlightPlanDialog : public QDialog {
    Q_OBJECT
public:
    AtcFlightPlanDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

    const AtcFlightPlan& plan() const { return m_plan; }

private:
    void refresh();
    void keepSettings(); // with the aircraft, when they were changed
    void copy();
    void open(const QUrl& url);

    DispatchController* m_controller;
    const QString m_missionId;
    AtcFlightPlan m_plan;
    QLineEdit* m_callsign = nullptr;
    QLineEdit* m_equipment = nullptr;
    QLineEdit* m_pbn = nullptr;
    QLineEdit* m_remarks = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QLabel* m_facts = nullptr;
    QLabel* m_problems = nullptr;
};

} // namespace apron
