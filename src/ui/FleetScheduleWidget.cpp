#include "FleetScheduleWidget.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QDateTime>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QTimeZone>
#include <QToolTip>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

constexpr int kDays = 7;
constexpr double kNameWidth = 190.0;
constexpr double kHeaderHeight = 26.0;
constexpr double kLaneHeight = 24.0;
constexpr double kRowPadding = 5.0;
constexpr int kStepMinutes = 15; // a dragged mission leaves on the quarter hour

QColor colorOf(MissionStatus status) {
    switch (status) {
        case MissionStatus::Draft:     return mark(QColor("#e7e9ee"));
        case MissionStatus::Scheduled: return mark(QColor("#bcd3f5"));
        case MissionStatus::Briefed:   return mark(QColor("#f5e3a1"));
        case MissionStatus::Released:  return mark(QColor("#b4e0b4"));
        case MissionStatus::InFlight:  return mark(QColor("#f7c38b"));
        case MissionStatus::Completed: return mark(QColor("#c9cfc9"));
        case MissionStatus::Cancelled: break;
    }
    return paper(Qt::white);
}

} // namespace

double FleetScheduleWidget::Row::height() const { return lanes * kLaneHeight + 2 * kRowPadding; }

FleetScheduleWidget::FleetScheduleWidget(DispatchController* controller, QWidget* parent)
    : QWidget(parent), m_controller(controller) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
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

void FleetScheduleWidget::setByPilot(bool byPilot) {
    if (m_byPilot == byPilot) return;
    m_byPilot = byPilot;
    m_drag = {};
    refresh();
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
    const QDateTime start(m_firstDay, QTime(0, 0), QTimeZone::utc());
    const QDateTime end = start.addDays(kDays);
    const double perSecond = std::max(1.0, width() - kNameWidth) / static_cast<double>(start.secsTo(end));
    const auto icao = [this](const QString& id) {
        const Airport* a = m_controller->findAirport(id);
        return a ? a->icao : QString("----");
    };

    const auto inWeek = [&](const ScheduledFlight& f) { return f.to > start && f.from < end; };
    if (m_byPilot) {
        // Everyone of the crew list that flies, and who else is on a flight of this week
        QStringList known;
        const auto add = [&](const QString& name, const QString& position) {
            const QString key = name.trimmed().toLower();
            if (key.isEmpty() || known.contains(key)) return;
            known << key;
            m_rows.append({key, name.trimmed(), position});
        };
        for (const CrewMember& c : m_controller->data().crew) if (c.position != "Cabin Crew") add(c.name, c.position);
        for (const ScheduledFlight& f : m_controller->schedule().flights()) {
            if (!inWeek(f)) continue;
            add(f.captain, {});
            add(f.firstOfficer, {});
        }
    } else {
        for (const Aircraft& ac : m_controller->data().aircraft) m_rows.append({ac.id, ac.tailNumber, ac.model});
    }
    std::sort(m_rows.begin(), m_rows.end(), [](const Row& a, const Row& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    m_rows.append({QString(), m_byPilot ? tl("No captain") : tl("No aircraft"), QString()});

    double top = kHeaderHeight;
    for (Row& row : m_rows) {
        const auto belongsHere = [&](const ScheduledFlight& f) {
            const QString captain = f.captain.trimmed().toLower();
            if (m_byPilot) return captain == row.aircraftId || (!row.aircraftId.isEmpty() && f.firstOfficer.trimmed().toLower() == row.aircraftId);
            return row.aircraftId.isEmpty() ? !m_controller->findAircraft(f.aircraftId) : f.aircraftId == row.aircraftId;
        };
        QList<double> laneEnds;
        for (const ScheduledFlight& f : m_controller->schedule().flights()) { // by departure time
            if (!inWeek(f) || !belongsHere(f)) continue;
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
            b.movable = !m_controller->isReadOnly() && (b.draft || f.status == MissionStatus::Scheduled);
            b.aircraftId = f.aircraftId;
            b.from = f.from;
            b.to = f.to;
            b.tooltip = tl("%1  %2\n%3Z to %4\n%5")
                            .arg(f.missionCode, b.text, f.from.toString("yyyy-MM-dd HH:mm"), formatUtcTimeOnly(f.to), toString(f.status));
            if (m_byPilot) {
                if (const Aircraft* ac = m_controller->findAircraft(f.aircraftId)) b.tooltip += "\n" + ac->tailNumber;
            }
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
    paintDrag(p);
}

void FleetScheduleWidget::paintGrid(QPainter& p) const {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const double dayWidth = (width() - kNameWidth) / kDays;
    const double end = bottom();
    const QColor line = edge(QColor("#b5bac3"));
    QFont bold = font();
    bold.setBold(true);

    p.fillRect(rect(), paper(Qt::white));
    p.fillRect(QRectF(0, 0, width(), kHeaderHeight), paper(QColor("#e3e6eb")));
    p.setFont(bold);
    p.drawText(QRectF(6, 0, kNameWidth, kHeaderHeight), Qt::AlignVCenter, m_byPilot ? tl("Pilot (times in UTC)") : tl("Aircraft (times in UTC)"));
    for (int d = 0; d < kDays; ++d) {
        const QDate day = m_firstDay.addDays(d);
        const QRectF column(kNameWidth + d * dayWidth, kHeaderHeight, dayWidth, end - kHeaderHeight);
        if (day == now.date()) p.fillRect(column, paper(QColor("#fff9e0")));
        else if (day.dayOfWeek() >= 6) p.fillRect(column, paper(QColor("#f4f5f7")));
        p.setPen(ink(Qt::black));
        p.drawText(QRectF(column.left(), 0, dayWidth, kHeaderHeight), Qt::AlignCenter, textLocale().toString(day, "ddd d MMM"));
        p.setPen(line);
        p.drawLine(QPointF(column.left(), 0), column.bottomLeft());
        p.setPen(edge(QColor("#e4e7ec")));
        for (int hour = 6; hour < 24; hour += 6) {
            const double x = column.left() + dayWidth * hour / 24.0;
            p.drawLine(QPointF(x, kHeaderHeight), QPointF(x, end));
        }
    }

    double top = kHeaderHeight;
    for (const Row& r : m_rows) {
        p.setPen(line);
        p.drawLine(QPointF(0, top + r.height()), QPointF(width(), top + r.height()));
        p.setPen(r.aircraftId.isEmpty() ? ink(QColor("#666666")) : ink(Qt::black));
        p.setFont(bold);
        const double nameEnd = 6 + p.fontMetrics().horizontalAdvance(r.name) + 8;
        p.drawText(QRectF(6, top, kNameWidth - 8, r.height()), Qt::AlignVCenter, r.name);
        p.setFont(font());
        p.setPen(ink(QColor("#666666")));
        const int room = static_cast<int>(kNameWidth - nameEnd - 6);
        p.drawText(QRectF(nameEnd, top, room, r.height()), Qt::AlignVCenter, p.fontMetrics().elidedText(r.model, Qt::ElideRight, room));
        top += r.height();
    }

    const double nowX = kNameWidth + QDateTime(m_firstDay, QTime(0, 0), QTimeZone::utc()).secsTo(now) / 86400.0 * dayWidth;
    if (nowX >= kNameWidth && nowX <= width()) {
        p.setPen(ink(QColor("#a80000")));
        p.drawLine(QPointF(nowX, kHeaderHeight), QPointF(nowX, end));
    }
}

void FleetScheduleWidget::paintBar(QPainter& p, const Bar& b) const {
    const bool selected = b.missionId == m_selectedId;
    p.setBrush(b.color);
    p.setPen(QPen(b.danger ? ink(QColor("#a80000")) : ink(QColor("#6b7280")), b.danger ? 2 : 1, b.draft ? Qt::DashLine : Qt::SolidLine));
    p.drawRect(b.rect);
    if (selected) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink(QColor("#0a246a")), 2));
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
    p.setPen(ink(Qt::black));
    p.drawText(text, Qt::AlignVCenter, b.text);
}

// The signals get copies: a slot may refresh the bars.
void FleetScheduleWidget::mousePressEvent(QMouseEvent* event) {
    const Bar* b = barAt(event->position());
    m_drag = {};
    if (!b) return;
    if (b->movable && event->button() == Qt::LeftButton) m_drag = {b->missionId, event->position(), event->position()};
    emit missionSelected(QString(b->missionId));
}

void FleetScheduleWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_drag.missionId.isEmpty()) {
        const Bar* b = barAt(event->position());
        setCursor(b && b->movable ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    m_drag.now = event->position();
    if (!m_drag.moved && (m_drag.now - m_drag.start).manhattanLength() < 8) return;
    m_drag.moved = true;
    setCursor(Qt::ClosedHandCursor);
    update();
}

void FleetScheduleWidget::mouseReleaseEvent(QMouseEvent*) {
    const Bar* b = m_drag.moved ? draggedBar() : nullptr;
    const QString id = m_drag.missionId;
    QString aircraftId;
    QDateTime departure;
    if (b) {
        const Row* row = droppedRow();
        aircraftId = row ? row->aircraftId : b->aircraftId;
        departure = droppedDeparture(*b);
        if (aircraftId == b->aircraftId && departure == b->from) b = nullptr;
    }
    m_drag = {};
    unsetCursor();
    update();
    if (b) emit missionMoved(id, aircraftId, departure);
}

void FleetScheduleWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Escape || m_drag.missionId.isEmpty()) return QWidget::keyPressEvent(event);
    m_drag = {};
    unsetCursor();
    update();
}

double FleetScheduleWidget::secondsPerPixel() const { return kDays * 86400.0 / std::max(1.0, width() - kNameWidth); }

const FleetScheduleWidget::Bar* FleetScheduleWidget::draggedBar() const {
    const auto it = std::find_if(m_bars.begin(), m_bars.end(), [&](const Bar& b) { return b.missionId == m_drag.missionId; });
    return it == m_bars.end() ? nullptr : &*it;
}

QDateTime FleetScheduleWidget::droppedDeparture(const Bar& bar) const {
    const double pixels = m_drag.now.x() - m_drag.start.x();
    if (std::abs(pixels) < 4.0) return bar.from; // straight up or down: another aircraft at the same time
    constexpr qint64 step = kStepMinutes * 60;
    const double wanted = static_cast<double>(bar.from.toSecsSinceEpoch()) + pixels * secondsPerPixel();
    return QDateTime::fromSecsSinceEpoch(static_cast<qint64>(std::llround(wanted / step)) * step, QTimeZone::utc());
}

const FleetScheduleWidget::Row* FleetScheduleWidget::droppedRow() const {
    if (m_byPilot) return nullptr;
    double top = kHeaderHeight;
    for (const Row& r : m_rows) {
        const bool start = m_drag.start.y() >= top && m_drag.start.y() < top + r.height();
        const bool here = m_drag.now.y() >= top && m_drag.now.y() < top + r.height();
        if (here) return start || r.aircraftId.isEmpty() ? nullptr : &r;
        top += r.height();
    }
    return nullptr;
}

void FleetScheduleWidget::paintDrag(QPainter& p) const {
    const Bar* b = m_drag.moved ? draggedBar() : nullptr;
    if (!b) return;
    const QDateTime from = droppedDeparture(*b);
    const Row* row = droppedRow();
    double y = b->rect.top();
    if (row) {
        y = kHeaderHeight + kRowPadding + 1;
        for (const Row& r : m_rows) {
            if (&r == row) break;
            y += r.height();
        }
    }
    const double x = kNameWidth + static_cast<double>(QDateTime(m_firstDay, QTime(0, 0), QTimeZone::utc()).secsTo(from)) / secondsPerPixel();
    const QRectF ghost(x, y, std::max(6.0, static_cast<double>(b->from.secsTo(b->to)) / secondsPerPixel()), b->rect.height());
    p.setPen(QPen(ink(QColor("#0a246a")), 2));
    p.setBrush(QColor(10, 36, 106, 60));
    p.drawRect(ghost);
    const QString text = textLocale().toString(from, "ddd HH:mm") + "Z" + (row ? "  " + row->name : QString());
    QRectF label(ghost.left(), ghost.bottom() + 3, p.fontMetrics().horizontalAdvance(text) + 12, 20);
    label.moveLeft(std::clamp(label.left(), 0.0, std::max(0.0, width() - label.width())));
    if (label.bottom() > height()) label.moveBottom(ghost.top() - 3);
    p.fillRect(label, paper(QColor("#0a246a")));
    p.setPen(Qt::white);
    p.drawText(label, Qt::AlignCenter, text);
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
