#include "FleetScheduleWidget.h"
#include "app/DispatchController.h"

#include <QDateTime>
#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QTimeZone>
#include <QToolTip>
#include <algorithm>

namespace apron {

namespace {

constexpr int kDays = 7;
constexpr double kNameWidth = 190.0;
constexpr double kHeaderHeight = 26.0;
constexpr double kLaneHeight = 24.0;
constexpr double kRowPadding = 5.0;

QColor colorOf(MissionStatus status) {
    switch (status) {
        case MissionStatus::Draft:     return QColor("#e7e9ee");
        case MissionStatus::Scheduled: return QColor("#bcd3f5");
        case MissionStatus::Briefed:   return QColor("#f5e3a1");
        case MissionStatus::Released:  return QColor("#b4e0b4");
        case MissionStatus::InFlight:  return QColor("#f7c38b");
        case MissionStatus::Completed: return QColor("#c9cfc9");
        case MissionStatus::Cancelled: break;
    }
    return Qt::white;
}

} // namespace

double FleetScheduleWidget::Row::height() const { return lanes * kLaneHeight + 2 * kRowPadding; }

FleetScheduleWidget::FleetScheduleWidget(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    showThisWeek();
}

void FleetScheduleWidget::setFirstDay(const QDate& day) {
    m_firstDay = day;
    refresh();
}

void FleetScheduleWidget::showThisWeek() {
    const QDate today = QDateTime::currentDateTimeUtc().date();
    setFirstDay(today.addDays(1 - today.dayOfWeek())); // Monday
}

void FleetScheduleWidget::setSelected(const QString& missionId) {
    m_selectedId = missionId;
    update();
}

void FleetScheduleWidget::refresh() {
    layoutBars();
    setMinimumSize(760, static_cast<int>(bottom()) + 2);
    update();
}

double FleetScheduleWidget::bottom() const {
    double y = kHeaderHeight;
    for (const Row& r : m_rows) y += r.height();
    return y;
}

QRectF FleetScheduleWidget::barOf(const QString& missionId) const {
    const auto it = std::find_if(m_bars.begin(), m_bars.end(), [&](const Bar& b) { return b.missionId == missionId; });
    return it == m_bars.end() ? QRectF() : it->rect;
}

void FleetScheduleWidget::layoutBars() {
    m_rows.clear();
    m_bars.clear();
    for (const Aircraft& ac : m_controller->data().aircraft) m_rows.append({ac.id, ac.tailNumber, ac.model});
    std::sort(m_rows.begin(), m_rows.end(), [](const Row& a, const Row& b) { return a.name < b.name; });
    m_rows.append({QString(), "No aircraft", QString()});

    const QDateTime start(m_firstDay, QTime(0, 0), QTimeZone::utc());
    const QDateTime end = start.addDays(kDays);
    const double perSecond = std::max(1.0, width() - kNameWidth) / static_cast<double>(start.secsTo(end));
    const auto icao = [this](const QString& id) {
        const Airport* a = m_controller->findAirport(id);
        return a ? a->icao : QString("----");
    };

    double top = kHeaderHeight;
    for (Row& row : m_rows) {
        QList<double> laneEnds;
        for (const ScheduledFlight& f : m_controller->schedule().flights()) { // by departure time
            const bool here = row.aircraftId.isEmpty() ? !m_controller->findAircraft(f.aircraftId) : f.aircraftId == row.aircraftId;
            if (!here || f.to <= start || f.from >= end) continue;
            const double left = kNameWidth + std::max<qint64>(0, start.secsTo(f.from)) * perSecond;
            const double right = std::max(left + 6.0, kNameWidth + std::min(start.secsTo(end), start.secsTo(f.to)) * perSecond);
            qsizetype lane = 0;
            while (lane < laneEnds.size() && laneEnds[lane] > left + 0.5) ++lane;
            if (lane == laneEnds.size()) laneEnds << 0.0;
            laneEnds[lane] = right;

            Bar b;
            b.missionId = f.missionId;
            b.text = QString("%1 - %2").arg(icao(f.departureAirportId), icao(f.arrivalAirportId));
            b.rect = QRectF(left, top + kRowPadding + lane * kLaneHeight + 1, right - left, kLaneHeight - 2);
            b.color = colorOf(f.status);
            b.draft = f.status == MissionStatus::Draft;
            b.tooltip = QString("%1  %2\n%3Z to %4\n%5")
                            .arg(f.missionCode, b.text, f.from.toString("yyyy-MM-dd HH:mm"), formatUtcTimeOnly(f.to), toString(f.status));
            if (!f.captain.isEmpty()) b.tooltip += "\n" + f.captain + (f.firstOfficer.isEmpty() ? QString() : ", " + f.firstOfficer);
            const MissionMetrics* metrics = m_controller->metricsFor(f.missionId);
            if (metrics && isActiveStatus(f.status)) {
                b.danger = metrics->countAlerts(AlertLevel::Danger) > 0;
                for (const MissionAlert& a : metrics->alerts) {
                    if (a.level != AlertLevel::Info) b.tooltip += "\n" + a.title;
                }
            }
            m_bars.append(b);
        }
        row.lanes = std::max(1, static_cast<int>(laneEnds.size()));
        top += row.height();
    }
}

const FleetScheduleWidget::Bar* FleetScheduleWidget::barAt(const QPointF& pos) const {
    for (const Bar& b : m_bars) {
        if (b.rect.adjusted(-3, 0, 3, 0).contains(pos)) return &b;
    }
    return nullptr;
}

void FleetScheduleWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    paintGrid(p);
    for (const Bar& b : m_bars) paintBar(p, b);
}

void FleetScheduleWidget::paintGrid(QPainter& p) const {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const double dayWidth = (width() - kNameWidth) / kDays;
    const double end = bottom();
    const QColor line("#b5bac3");
    QFont bold = font();
    bold.setBold(true);

    p.fillRect(rect(), Qt::white);
    p.fillRect(QRectF(0, 0, width(), kHeaderHeight), QColor("#e3e6eb"));
    p.setFont(bold);
    p.drawText(QRectF(6, 0, kNameWidth, kHeaderHeight), Qt::AlignVCenter, "Aircraft (times in UTC)");
    for (int d = 0; d < kDays; ++d) {
        const QDate day = m_firstDay.addDays(d);
        const QRectF column(kNameWidth + d * dayWidth, kHeaderHeight, dayWidth, end - kHeaderHeight);
        if (day == now.date()) p.fillRect(column, QColor("#fff9e0"));
        else if (day.dayOfWeek() >= 6) p.fillRect(column, QColor("#f4f5f7"));
        p.setPen(Qt::black);
        p.drawText(QRectF(column.left(), 0, dayWidth, kHeaderHeight), Qt::AlignCenter, QLocale::c().toString(day, "ddd d MMM"));
        p.setPen(line);
        p.drawLine(QPointF(column.left(), 0), column.bottomLeft());
        p.setPen(QColor("#e4e7ec"));
        for (int hour = 6; hour < 24; hour += 6) {
            const double x = column.left() + dayWidth * hour / 24.0;
            p.drawLine(QPointF(x, kHeaderHeight), QPointF(x, end));
        }
    }

    double top = kHeaderHeight;
    for (const Row& r : m_rows) {
        p.setPen(line);
        p.drawLine(QPointF(0, top + r.height()), QPointF(width(), top + r.height()));
        p.setPen(r.aircraftId.isEmpty() ? QColor("#666666") : QColor(Qt::black));
        p.setFont(bold);
        const double nameEnd = 6 + p.fontMetrics().horizontalAdvance(r.name) + 8;
        p.drawText(QRectF(6, top, kNameWidth - 8, r.height()), Qt::AlignVCenter, r.name);
        p.setFont(font());
        p.setPen(QColor("#666666"));
        const int room = static_cast<int>(kNameWidth - nameEnd - 6);
        p.drawText(QRectF(nameEnd, top, room, r.height()), Qt::AlignVCenter, p.fontMetrics().elidedText(r.model, Qt::ElideRight, room));
        top += r.height();
    }

    const double nowX = kNameWidth + QDateTime(m_firstDay, QTime(0, 0), QTimeZone::utc()).secsTo(now) / 86400.0 * dayWidth;
    if (nowX >= kNameWidth && nowX <= width()) {
        p.setPen(QColor("#a80000"));
        p.drawLine(QPointF(nowX, kHeaderHeight), QPointF(nowX, end));
    }
}

void FleetScheduleWidget::paintBar(QPainter& p, const Bar& b) const {
    const bool selected = b.missionId == m_selectedId;
    p.setBrush(b.color);
    p.setPen(QPen(b.danger ? QColor("#a80000") : QColor("#6b7280"), b.danger ? 2 : 1, b.draft ? Qt::DashLine : Qt::SolidLine));
    p.drawRect(b.rect);
    if (selected) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#0a246a"), 2));
        p.drawRect(b.rect.adjusted(-3, -2, 3, 2));
    }
    // The route inside the bar, or next to it when the flight is short.
    const double textWidth = p.fontMetrics().horizontalAdvance(b.text) + 6;
    QRectF text = b.rect.adjusted(3, 0, 0, 0);
    if (b.rect.width() < textWidth) {
        text.moveLeft(b.rect.right() + 5);
        text.setWidth(textWidth);
        const bool taken = text.right() > width() || std::any_of(m_bars.begin(), m_bars.end(), [&](const Bar& o) {
            return o.missionId != b.missionId && o.rect.intersects(text);
        });
        if (taken) return; // the tooltip has it
    }
    p.setPen(Qt::black);
    p.drawText(text, Qt::AlignVCenter, b.text);
}

// The signals get copies: a slot may refresh the bars.
void FleetScheduleWidget::mousePressEvent(QMouseEvent* event) {
    if (const Bar* b = barAt(event->position())) emit missionSelected(QString(b->missionId));
}

void FleetScheduleWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (const Bar* b = barAt(event->position())) emit missionOpened(QString(b->missionId));
}

void FleetScheduleWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutBars();
}

bool FleetScheduleWidget::event(QEvent* event) {
    if (event->type() != QEvent::ToolTip) return QWidget::event(event);
    const auto* help = static_cast<QHelpEvent*>(event);
    const Bar* b = barAt(help->pos());
    QToolTip::showText(help->globalPos(), b ? b->tooltip : QString(), this);
    return true;
}

} // namespace apron
