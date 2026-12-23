#pragma once

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace apron {

class DispatchController;

// Pilot logbook built from completed missions with post-flight actuals.
class LogbookTab : public QWidget {
    Q_OBJECT
public:
    explicit LogbookTab(DispatchController* controller, QWidget* parent = nullptr);

signals:
    void openBriefingRequested(const QString& missionId);
    void debriefRequested(const QString& missionId);
    void statusNotification(const QString& message);

private:
    void refresh();
    void exportCsv();
    QString selectedMissionId() const;
    void updateFlightButtons();

    DispatchController* m_controller = nullptr;
    QComboBox* m_pilotFilter = nullptr;
    QTableWidget* m_totals = nullptr;
    QTableWidget* m_entries = nullptr;
    QLabel* m_summary = nullptr;
    QPushButton* m_debrief = nullptr;
    QPushButton* m_replay = nullptr;
};

} // namespace apron
