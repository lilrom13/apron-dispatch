#pragma once

#include "domain/Models.h"

#include <QDialog>

class QCheckBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace apron {

// One entry of the technical log: the defect, until when the aircraft may be flown with it, and its repair.
class DefectDialog : public QDialog {
    Q_OBJECT
public:
    DefectDialog(const Defect& defect, const QString& tailNumber, const QDate& today, QWidget* parent = nullptr);

    Defect defect() const;

private:
    void showState();

    Defect m_defect;
    QDate m_today;
    QPlainTextEdit* m_text = nullptr;
    QCheckBox* m_deferred = nullptr;
    QDateEdit* m_deferredTo = nullptr;
    QSpinBox* m_maxFlightLevel = nullptr;
    QLineEdit* m_restriction = nullptr;
    QCheckBox* m_fixed = nullptr;
    QDateEdit* m_fixedOn = nullptr;
    QLineEdit* m_work = nullptr;
    QLabel* m_state = nullptr;
};

} // namespace apron
