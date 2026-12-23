#include "DebriefDialog.h"
#include "ReplayDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
const QColor kInk("#191919"), kQuietInk("#595959"), kGrid("#e2e2e2"), kAltitude("#257de0"), kFuel("#f47230");
constexpr int kLeft = 58, kRight = 14, kPhaseRow = 18, kTitleRow = 18, kClockRow = 18;

QString elapsed(qint64 sec) { return QString("%1:%2").arg(sec / 3600).arg(sec / 60 % 60, 2, 10, QChar('0')); }

// A round step with two to five lines up to the top value.
double gridStep(double top) {
    const double power = std::pow(10.0, std::floor(std::log10(std::max(1.0, top))));
    for (const double part : {0.2, 0.5, 1.0}) {
        if (top / (power * part) <= 5.0) return power * part;
    }
    return power * 2.0;
}

QString sectionHtml(const DebriefSection& s) {
    const auto cell = [](const QString& text, const QString& style = {}) {
        return QString("<td style=\"padding:2px 6px; %1\">%2</td>").arg(style, text.toHtmlEscaped());
    };
    QString html = QString("<table width=\"100%\" cellspacing=\"0\"><tr style=\"background:#0a246a; color:#ffffff;\">"
                           "<td width=\"29%\" style=\"padding:3px 6px;\"><b>%1</b></td><td width=\"21%\" style=\"padding:3px 6px;\">Planned</td>"
                           "<td width=\"22%\" style=\"padding:3px 6px;\">Flown</td><td width=\"28%\"></td></tr>").arg(s.title.toHtmlEscaped());
    bool shaded = false;
    for (const DebriefRow& r : s.rows) {
        const char* color = r.tone == DebriefTone::Good ? "#005c1c" : r.tone == DebriefTone::Bad ? "#a80000" : "#191919";
        const QString judged = QString("color:%1; %2").arg(color, r.tone == DebriefTone::Plain ? "" : "font-weight:bold;");
        html += QString("<tr style=\"background:%1;\">").arg(shaded ? "#f3f5f9" : "#ffffff") + cell(r.item, "color:#444444;") +
                cell(r.planned.isEmpty() ? "--" : r.planned) + cell(r.flown, r.difference.isEmpty() ? "font-weight:bold; " + judged : "font-weight:bold;") +
                cell(r.difference, judged) + "</tr>";
        shaded = !shaded;
    }
    html += "</table>";
    if (!s.note.isEmpty()) html += "<p style=\"margin:3px 6px; color:#444444;\">" + s.note.toHtmlEscaped() + "</p>";
    return html + "<p style=\"margin:0; font-size:6px;\">&nbsp;</p>";
}

QString phasesHtml(const Debrief& d) {
    if (d.phases.isEmpty()) return {};
    const auto cell = [](const QString& text) { return "<td style=\"padding:2px 6px;\">" + text + "</td>"; };
    QString html = "<table width=\"100%\" cellspacing=\"0\"><tr style=\"background:#0a246a; color:#ffffff;\"><td style=\"padding:3px 6px;\"><b>PHASES</b></td>" +
                   cell("Time") + cell("Distance") + cell("Fuel") + cell("Average flow") + "</tr>";
    bool shaded = false;
    for (const DebriefPhase& p : d.phases) {
        const double hours = static_cast<double>(p.toSec - p.fromSec) / 3600.0;
        html += QString("<tr style=\"background:%1;\">").arg(shaded ? "#f3f5f9" : "#ffffff") + cell(p.name) + cell(formatDuration(p.minutes())) +
                cell(QString("%1 NM").arg(p.nm, 0, 'f', p.nm < 10.0 ? 1 : 0)) + cell(p.fuelLbs ? QString("%1 LB").arg(*p.fuelLbs) : "--") +
                cell(p.fuelLbs && hours > 0.01 ? QString("%1 LB/H").arg(qRound(*p.fuelLbs / hours)) : "--") + "</tr>";
        shaded = !shaded;
    }
    html += "</table>";
    if (!d.phaseNote.isEmpty()) html += "<p style=\"margin:3px 6px; color:#444444;\">" + d.phaseNote.toHtmlEscaped() + "</p>";
    return html;
}
} // namespace

DebriefChart::DebriefChart(const QList<TrackPoint>& track, const Debrief& debrief, QWidget* parent)
    : QWidget(parent), m_track(track), m_phases(debrief.phases), m_reserveLbs(debrief.reserveLbs) {
    double topFuel = 0.0;
    bool fuelKnown = m_track.size() >= 2;
    for (const TrackPoint& t : m_track) {
        m_topFt = std::max(m_topFt, t.altitudeMslFt);
        topFuel = std::max(topFuel, t.fuelLbs);
        fuelKnown = fuelKnown && t.fuelLbs >= 0.0;
    }
    if (fuelKnown) m_topFuel = topFuel;
    setFixedHeight(hasFuel() ? 270 : 160);
    setMouseTracking(true);
    setAccessibleName("Altitude and fuel over the time of the flight");
}

QRectF DebriefChart::plotArea(int index) const {
    const double each = (height() - kPhaseRow - kClockRow) / (hasFuel() ? 2.0 : 1.0);
    return {double(kLeft), kPhaseRow + index * each + kTitleRow, double(width() - kLeft - kRight), each - kTitleRow - 4.0};
}

qint64 DebriefChart::startSec() const { return m_phases.isEmpty() ? m_track.first().epochSec : m_phases.first().fromSec; }

double DebriefChart::xOf(qint64 sec) const {
    const QRectF plot = plotArea(0);
    const double span = static_cast<double>(std::max<qint64>(1, m_track.last().epochSec - m_track.first().epochSec));
    return plot.left() + plot.width() * std::clamp(static_cast<double>(sec - m_track.first().epochSec) / span, 0.0, 1.0);
}

void DebriefChart::showTime(qint64 epochSec) {
    m_readSec = epochSec;
    update();
}

void DebriefChart::mouseMoveEvent(QMouseEvent* e) {
    if (m_track.size() < 2) return;
    const QRectF plot = plotArea(0);
    const double part = std::clamp((e->position().x() - plot.left()) / plot.width(), 0.0, 1.0);
    showTime(m_track.first().epochSec + std::llround(part * static_cast<double>(m_track.last().epochSec - m_track.first().epochSec)));
}

void DebriefChart::leaveEvent(QEvent*) { showTime(0); }

void DebriefChart::drawPlot(QPainter& p, int index) const {
    const bool fuel = index == 1;
    const QRectF plot = plotArea(index);
    const auto valueOf = [fuel](const TrackPoint& t) { return std::max(0.0, fuel ? t.fuelLbs : t.altitudeMslFt); };
    const double highest = std::max(100.0, fuel ? std::max(m_topFuel, double(m_reserveLbs)) : m_topFt);
    const double step = gridStep(highest), top = std::ceil(highest / step) * step;
    const auto y = [&](double v) { return plot.bottom() - plot.height() * v / top; };
    const QColor color = fuel ? kFuel : kAltitude;

    for (double v = 0.0; v <= top + 1.0; v += step) {
        p.setPen(QPen(kGrid, 1.0));
        p.drawLine(QPointF(plot.left(), y(v)), QPointF(plot.right(), y(v)));
        p.setPen(kQuietInk);
        p.drawText(QRectF(0, y(v) - 8, kLeft - 6, 16), Qt::AlignRight | Qt::AlignVCenter, QLocale::c().toString(qRound(v)));
    }

    QPainterPath line;
    for (qsizetype i = 0; i < m_track.size(); ++i) {
        const QPointF at(xOf(m_track[i].epochSec), y(valueOf(m_track[i])));
        i == 0 ? line.moveTo(at) : line.lineTo(at);
    }
    QPainterPath area = line;
    area.lineTo(plot.right(), plot.bottom());
    area.lineTo(plot.left(), plot.bottom());
    area.closeSubpath();
    QColor wash = color;
    wash.setAlphaF(0.12f);
    p.fillPath(area, wash);
    if (fuel && m_reserveLbs > 0) {
        QPen limit(kQuietInk, 1.5);
        limit.setDashPattern({4, 3});
        p.setPen(limit);
        p.drawLine(QPointF(plot.left(), y(m_reserveLbs)), QPointF(plot.right(), y(m_reserveLbs)));
        p.drawText(QRectF(plot.left() + 4, y(m_reserveLbs) - 17, 220, 16), Qt::AlignLeft | Qt::AlignVCenter, QString("Final reserve %1 lb").arg(m_reserveLbs));
    }
    p.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);

    p.setPen(kInk);
    QString title = fuel ? "Fuel on board (lb)" : "Altitude (ft)";
    if (m_readSec > 0) {
        const auto next = std::lower_bound(m_track.cbegin(), m_track.cend(), m_readSec, [](const TrackPoint& t, qint64 s) { return t.epochSec < s; });
        const TrackPoint& b = next == m_track.cend() ? m_track.last() : *next;
        const TrackPoint& a = next == m_track.cbegin() ? b : *(next - 1);
        const double part = b.epochSec > a.epochSec ? static_cast<double>(m_readSec - a.epochSec) / static_cast<double>(b.epochSec - a.epochSec) : 1.0;
        const auto between = [part](double from, double to) { return from + (to - from) * std::clamp(part, 0.0, 1.0); };
        const double value = between(valueOf(a), valueOf(b));
        title += QString(":  %1").arg(QLocale::c().toString(qRound(value)));
        if (!fuel) title += QString("  after %1,  ground speed %2 kt").arg(elapsed(std::max<qint64>(0, m_readSec - startSec()))).arg(qRound(between(a.groundSpeedKts, b.groundSpeedKts)));
        const double x = xOf(m_readSec);
        p.setPen(QPen(kQuietInk, 1.0));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        p.setPen(QPen(Qt::white, 2.0));
        p.setBrush(color);
        p.drawEllipse(QPointF(x, y(value)), 5.0, 5.0);
        p.setBrush(Qt::NoBrush);
        p.setPen(kInk);
    }
    p.drawText(QRectF(plot.left(), plot.top() - kTitleRow, plot.width(), kTitleRow - 2), Qt::AlignLeft | Qt::AlignVCenter, title);
}

void DebriefChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Qt::white);
    if (m_track.size() < 2) return;
    const QRectF first = plotArea(0), last = plotArea(hasFuel() ? 1 : 0);
    for (const DebriefPhase& phase : m_phases) {
        const double from = xOf(phase.fromSec), to = xOf(phase.toSec);
        if (from > first.left() + 1.0) {
            p.setPen(QPen(QColor("#b0b0b0"), 1.0));
            p.drawLine(QPointF(from, 3), QPointF(from, kPhaseRow - 1));
            for (const QRectF& plot : {first, last}) p.drawLine(QPointF(from, plot.top()), QPointF(from, plot.bottom()));
        }
        // A short taxi has no room for its name; the table has it.
        p.setPen(kQuietInk);
        if (p.fontMetrics().horizontalAdvance(phase.name) + 6 <= to - from) p.drawText(QRectF(from, 1, to - from, kPhaseRow), Qt::AlignCenter, phase.name);
    }
    drawPlot(p, 0);
    if (hasFuel()) drawPlot(p, 1);
    p.setPen(kQuietInk);
    const double y = last.bottom() + 3.0;
    const qint64 span = m_track.last().epochSec - startSec();
    qint64 step = 300;
    for (const qint64 longer : {600, 900, 1800, 3600, 7200, 14400}) if (span / step > 9) step = longer;
    for (qint64 s = 0; s <= span; s += step) {
        const double x = xOf(startSec() + s);
        if (s > 0 && x > last.right() - 100.0) break; // room for the unit
        p.drawText(QRectF(x - 30, y, 60, 15), Qt::AlignCenter, elapsed(s));
    }
    p.drawText(QRectF(last.right() - 90, y, 90, 15), Qt::AlignRight, "since off block");
}

DebriefDialog::DebriefDialog(DispatchController* controller, const QString& missionId, QWidget* parent) : QDialog(parent) {
    const Debrief debrief = controller->debriefOf(missionId);
    const QList<TrackPoint> track = controller->savedTrack(missionId);
    const auto mission = controller->findMission(missionId);
    setWindowTitle("Flight Debrief" + (mission ? " " + mission->missionCode : QString()));
    resize(1080, 850);

    auto* root = new QVBoxLayout(this);
    auto* headline = new QLabel(debrief.available ? debrief.headline : "This flight has no post-flight record yet.", this);
    headline->setObjectName("headline");
    headline->setWordWrap(true);
    headline->setStyleSheet("background:#0a246a; color:#ffffff; font-family:'Courier New',monospace; font-weight:bold; font-size:12px; padding:5px 8px;");
    root->addWidget(headline);
    if (debrief.available && !debrief.measured) {
        auto* old = new QLabel(track.size() < 2 ? "This flight was not followed in X-Plane, so only the recorded times and fuel are known."
                                                : "This flight was recorded by an earlier version: it has no fuel curve, takeoff or landing figures.", this);
        old->setWordWrap(true);
        root->addWidget(old);
    }
    if (track.size() >= 2) root->addWidget(new DebriefChart(track, debrief, this));

    auto* text = new QTextBrowser(this);
    text->setObjectName("figures");
    QString left, right;
    for (const DebriefSection& s : debrief.sections) {
        const bool onTheRight = s.title == "LANDING" || s.title == "TAKEOFF";
        (onTheRight ? right : left) += sectionHtml(s);
    }
    (right.isEmpty() ? left : right) += phasesHtml(debrief);
    text->setHtml(right.isEmpty() ? left
                                  : QString("<table width=\"100%\" cellspacing=\"0\"><tr><td width=\"50%\" style=\"padding-right:6px;\">%1</td>"
                                            "<td width=\"50%\" style=\"padding-left:6px;\">%2</td></tr></table>").arg(left, right));
    root->addWidget(text, 1);

    auto* bar = new QHBoxLayout();
    auto* replay = new QPushButton("Replay Flight...", this);
    replay->setEnabled(track.size() >= 2);
    auto* copy = new QPushButton("Copy as Text", this);
    copy->setEnabled(debrief.available);
    auto* close = new QPushButton("Close", this);
    close->setDefault(true);
    bar->addWidget(replay);
    bar->addWidget(copy);
    bar->addStretch();
    bar->addWidget(close);
    root->addLayout(bar);
    connect(replay, &QPushButton::clicked, this, [this, controller, missionId]() {
        ReplayDialog dlg(controller, missionId, this);
        dlg.exec();
    });
    connect(copy, &QPushButton::clicked, this, [debrief]() { QApplication::clipboard()->setText(debriefText(debrief)); });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

} // namespace apron
