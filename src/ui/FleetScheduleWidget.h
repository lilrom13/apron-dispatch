#pragma once

#include <QColor>
#include <QDate>
#include <QList>
#include <QRectF>
#include <QWidget>

namespace apron {

class DispatchController;

// One week of missions, a row for each aircraft, times in UTC: shows gaps and overlaps at a glance.
class FleetScheduleWidget : public QWidget {
    Q_OBJECT
public:
    explicit FleetScheduleWidget(DispatchController* controller, QWidget* parent = nullptr);

    QDate firstDay() const { return m_firstDay; }
    void setFirstDay(const QDate& day);
    void showThisWeek();
    void setSelected(const QString& missionId);
    void refresh();

    // Where a mission is drawn, empty when it is not in this week.
    QRectF barOf(const QString& missionId) const;

signals:
    void missionSelected(const QString& missionId);
    void missionOpened(const QString& missionId); // double click

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Row {
        QString aircraftId;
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
    };

    void layoutBars();
    void paintGrid(QPainter& p) const;
    void paintBar(QPainter& p, const Bar& bar) const;
    const Bar* barAt(const QPointF& pos) const;
    double bottom() const;

    DispatchController* m_controller;
    QDate m_firstDay;
    QString m_selectedId;
    QList<Row> m_rows;
    QList<Bar> m_bars;
};

} // namespace apron
