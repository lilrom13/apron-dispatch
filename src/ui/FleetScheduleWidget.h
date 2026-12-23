#pragma once

#include <QColor>
#include <QDate>
#include <QDateTime>
#include <QList>
#include <QRectF>
#include <QWidget>

namespace apron {

class DispatchController;

// One week of missions, a row for each aircraft or for each pilot, times in UTC: shows gaps and overlaps at a glance.
// A mission that is not briefed yet can be dragged to another time, and to another aircraft.
class FleetScheduleWidget : public QWidget {
    Q_OBJECT
public:
    explicit FleetScheduleWidget(DispatchController* controller, QWidget* parent = nullptr);

    QDate firstDay() const { return m_firstDay; }
    void setFirstDay(const QDate& day);
    void showThisWeek();
    void setByPilot(bool byPilot);
    void setSelected(const QString& missionId);
    void refresh();

    // Where a mission is drawn, empty when it is not in this week.
    QRectF barOf(const QString& missionId) const;

signals:
    void missionSelected(const QString& missionId);
    void missionOpened(const QString& missionId); // double click
    void missionMoved(const QString& missionId, const QString& aircraftId, const QDateTime& departureUtc);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override; // Escape lets go of a dragged mission
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Row {
        QString aircraftId; // or the pilot in lower case; empty for the last row
        QString name;
        QString model;
        int lanes = 1; // overlapping missions are drawn under each other
        double height() const;
    };
    struct Bar {
        QString missionId;
        QString text;
        QString tooltip;
        QRectF rect;
        QColor color;
        bool danger = false;
        bool draft = false;
        bool movable = false;
        QString aircraftId;
        QDateTime from, to;
    };
    struct Drag {
        QString missionId; // empty = nothing is dragged
        QPointF start, now;
        bool moved = false; // far enough to be meant
    };

    void layoutBars();
    void paintGrid(QPainter& p) const;
    void paintBar(QPainter& p, const Bar& bar) const;
    void paintDrag(QPainter& p) const;
    const Bar* barAt(const QPointF& pos) const;
    const Bar* draggedBar() const;
    QDateTime droppedDeparture(const Bar& bar) const;
    const Row* droppedRow() const; // null when it stays in its row
    double secondsPerPixel() const;
    double bottom() const;

    DispatchController* m_controller;
    QDate m_firstDay;
    QString m_selectedId;
    bool m_byPilot = false;
    Drag m_drag;
    QList<Row> m_rows;
    QList<Bar> m_bars;
};

} // namespace apron
