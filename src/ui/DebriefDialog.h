#pragma once

#include "domain/Debrief.h"

#include <QDialog>
#include <QWidget>

namespace apron {

class DispatchController;

// Altitude and, below it, the fuel on board over the time of the flight, with its phases. The mouse shows the values.
class DebriefChart : public QWidget {
    Q_OBJECT
public:
    DebriefChart(const QList<TrackPoint>& track, const Debrief& debrief, QWidget* parent = nullptr);

    bool hasFuel() const { return m_topFuel > 0.0; }
    void showTime(qint64 epochSec); // 0 = no reading

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRectF plotArea(int index) const;
    qint64 startSec() const; // off block, where the time is counted from
    double xOf(qint64 epochSec) const;
    void drawPlot(QPainter& p, int index) const;

    QList<TrackPoint> m_track;
    QList<DebriefPhase> m_phases;
    int m_reserveLbs = 0;
    double m_topFt = 0.0;
    double m_topFuel = 0.0;
    qint64 m_readSec = 0;
};

// A completed flight against its plan: punctuality, fuel, landing, takeoff and phases.
class DebriefDialog : public QDialog {
    Q_OBJECT
public:
    DebriefDialog(DispatchController* controller, const QString& missionId, QWidget* parent = nullptr);
};

} // namespace apron
