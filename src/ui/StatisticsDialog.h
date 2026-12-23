#pragma once

#include "domain/FlightStatistics.h"

#include <QDialog>
#include <QWidget>

class QComboBox;
class QLabel;

class QPushButton;

namespace apron {

class DispatchController;

struct StatMark {
    double value = 0.0;
    QString below;     // under the axis
    QString reading;   // when the mouse is on it
    QString missionId; // opens its debrief with a double-click
};

struct StatLimit {
    double value = 0.0;
    QString text;
};

// One figure for each flight or month, as thin bars from zero or as dots.
class StatChart : public QWidget {
    Q_OBJECT
public:
    StatChart(const QString& title, bool dots, const QString& whenEmpty, QWidget* parent = nullptr);

    void setMarks(const QList<StatMark>& marks, const QList<StatLimit>& limits = {});
    const QList<StatMark>& marks() const { return m_marks; }
    void setReading(int mark); // -1 = none

signals:
    void missionActivated(const QString& missionId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    QRectF plotArea() const;
    int markAt(const QPointF& position) const;

    const QString m_title;
    const bool m_dots;
    const QString m_whenEmpty;
    QList<StatMark> m_marks;
    QList<StatLimit> m_limits;
    int m_reading = -1;
};

// All completed flights together, or those of one pilot, one aircraft or the last months.
class StatisticsDialog : public QDialog {
    Q_OBJECT
public:
    explicit StatisticsDialog(DispatchController* controller, QWidget* parent = nullptr);

private:
    void refresh();
    void showMap();

    DispatchController* m_controller;
    QList<FlownFlight> m_flights; // oldest first
    QList<FlownFlight> m_shown;   // those that pass the filters
    QPushButton* m_map = nullptr;
    QComboBox* m_pilot = nullptr;
    QComboBox* m_aircraft = nullptr;
    QComboBox* m_period = nullptr;
    QLabel* m_totals = nullptr;
    StatChart* m_hours = nullptr;
    StatChart* m_landings = nullptr;
    StatChart* m_delays = nullptr;
    StatChart* m_fuel = nullptr;
    StatChart* m_results = nullptr;     // these two only when the airline counts its money
    StatChart* m_byAircraft = nullptr;
};

} // namespace apron
