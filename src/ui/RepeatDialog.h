#pragma once

#include "app/DispatchController.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QDateEdit;
class QLabel;
class QPushButton;

namespace apron {

// Flies a mission, or its whole trip, again on certain days of the week.
class RepeatDialog : public QDialog {
    Q_OBJECT
public:
    RepeatDialog(const DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);

    RepeatRequest request() const;

private:
    void refresh();

    const DispatchController* m_controller = nullptr;
    QString m_missionId;
    QList<QCheckBox*> m_weekdays; // Monday first
    QDateEdit* m_from = nullptr;
    QDateEdit* m_to = nullptr;
    QCheckBox* m_wholeTrip = nullptr;
    QCheckBox* m_passengers = nullptr;
    QLabel* m_summary = nullptr;
    QPushButton* m_create = nullptr;
};

} // namespace apron
