#include "DebriefDialog.h"
#include "ReplayDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
QColor chartInk() { return ink(QColor("#191919")); }
QColor quietInk() { return ink(QColor("#595959")); }
QColor gridLine() { return edge(QColor("#e2e2e2")); }
const QColor kAltitude("#257de0"), kFuel("#f47230");
constexpr int kSide = 58, kPhaseRow = 18, kTitleRow = 22, kClockRow = 18, kSteps = 4;

QString elapsed(qint64 sec) { return QString("%1:%2").arg(sec / 3600).arg(sec / 60 % 60, 2, 10, QChar('0')); }

// The smallest round step that reaches the highest value in kSteps.
double axisStep(double highest) {
    const double least = std::max(100.0, highest) / kSteps, power = std::pow(10.0, std::floor(std::log10(least)));
    for (const double part : {1.0, 2.0, 2.5, 5.0}) if (least <= power * part) return power * part;
    return power * 10.0;
}

QString sectionHtml(const DebriefSection& s) {
    const auto cell = [](const QString& text, const QString& style = {}) {
        return QString("<td style=\"padding:2px 6px; %1\">%2</td>").arg(style, text.toHtmlEscaped());
    };
    const bool hasPlan = std::any_of(s.rows.cbegin(), s.rows.cend(), [](const DebriefRow& r) { return !r.planned.isEmpty(); });
    QString html = QString("<table width=\"100%\" cellspacing=\"0\"><tr style=\"background:#0a246a; color:#ffffff;\">"
                           "<td width=\"29%\" style=\"padding:3px 6px;\"><b>%1</b></td><td width=\"21%\" style=\"padding:3px 6px;\">%2</td>"
                           "<td width=\"22%\" style=\"padding:3px 6px;\">%3</td><td width=\"28%\"></td></tr>")
                       .arg(s.title.toHtmlEscaped(), hasPlan ? tl("Planned") : "", hasPlan ? tl("Flown") : "");
    bool shaded = false;
    for (const DebriefRow& r : s.rows) {
        const char* color = r.tone == DebriefTone::Good ? "#005c1c" : r.tone == DebriefTone::Bad ? "#a80000" : "#191919";
        const QString judged = QString("color:%1; %2").arg(color, r.tone == DebriefTone::Plain ? "" : "font-weight:bold;");
        html += QString("<tr style=\"background:%1;\">").arg(shaded ? "#f3f5f9" : "#ffffff") + cell(r.item, "color:#444444;") +
                cell(r.planned.isEmpty() && hasPlan ? "--" : r.planned) + cell(r.flown, r.difference.isEmpty() ? "font-weight:bold; " + judged : "font-weight:bold;") +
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
                   cell(tl("Time")) + cell("Distance") + cell(tl("Fuel")) + cell(tl("Average flow")) + "</tr>";
    bool shaded = false;
    for (const DebriefPhase& p : d.phases) {
        const double hours = static_cast<double>(p.toSec - p.fromSec) / 3600.0;
        html += QString("<tr style=\"background:%1;\">").arg(shaded ? "#f3f5f9" : "#ffffff") + cell(p.name) + cell(formatDuration(p.minutes())) +
                cell(QString("%1 NM").arg(p.nm, 0, 'f', p.nm < 10.0 ? 1 : 0)) + cell(p.fuelLbs ? weightText(*p.fuelLbs).toUpper() : "--") +
                cell(p.fuelLbs && hours > 0.01 ? flowText(qRound(*p.fuelLbs / hours)).toUpper() : "--") + "</tr>";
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
    setFixedHeight(260);
    setMouseTracking(true);
    setAccessibleName(tl("Altitude and fuel over the time of the flight"));
}

QRectF DebriefChart::plotArea() const {
    return QRectF(rect()).adjusted(kSide, kPhaseRow + kTitleRow, -kSide, -kClockRow - 4);
}

qint64 DebriefChart::startSec() const { return m_phases.isEmpty() ? m_track.first().epochSec : m_phases.first().fromSec; }

double DebriefChart::xOf(qint64 sec) const {
    const QRectF plot = plotArea();
    const double span = static_cast<double>(std::max<qint64>(1, m_track.last().epochSec - m_track.first().epochSec));
    return plot.left() + plot.width() * std::clamp(static_cast<double>(sec - m_track.first().epochSec) / span, 0.0, 1.0);
}

void DebriefChart::showTime(qint64 epochSec) {
    m_readSec = epochSec;
    update();
}

void DebriefChart::mouseMoveEvent(QMouseEvent* e) {
    if (m_track.size() < 2) return;
    const QRectF plot = plotArea();
    const double part = std::clamp((e->position().x() - plot.left()) / plot.width(), 0.0, 1.0);
    showTime(m_track.first().epochSec + std::llround(part * static_cast<double>(m_track.last().epochSec - m_track.first().epochSec)));
}

void DebriefChart::leaveEvent(QEvent*) { showTime(0); }

void DebriefChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    draw(p);
}

void DebriefChart::draw(QPainter& p) const {
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), paper(Qt::white));
    if (m_track.size() < 2) return;
    const QRectF plot = plotArea();
    // Both scales have the same number of steps, so that they share the lines of the grid
    const double stepFt = axisStep(m_topFt), unit = weightUnit() == WeightUnit::Kilograms ? kLbsPerKg : 1.0,
                 stepLbs = axisStep(std::max(m_topFuel, double(m_reserveLbs)) / unit) * unit; // round steps in the unit shown
    const auto yFt = [&](double ft) { return plot.bottom() - plot.height() * std::max(0.0, ft) / (stepFt * kSteps); };
    const auto yLbs = [&](double lbs) { return plot.bottom() - plot.height() * std::max(0.0, lbs) / (stepLbs * kSteps); };

    for (int i = 0; i <= kSteps; ++i) {
        const double y = yFt(stepFt * i);
        p.setPen(QPen(gridLine(), 1.0));
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(quietInk());
        p.drawText(QRectF(0, y - 8, kSide - 6, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(qRound(stepFt * i)));
        if (hasFuel()) p.drawText(QRectF(plot.right() + 6, y - 8, kSide - 6, 16), Qt::AlignLeft | Qt::AlignVCenter, QString::number(shownWeight(stepLbs * i)));
    }
    for (const DebriefPhase& phase : m_phases) {
        const double from = xOf(phase.fromSec), to = xOf(phase.toSec);
        if (from > plot.left() + 1.0) {
            p.setPen(QPen(edge(QColor("#b0b0b0")), 1.0));
            p.drawLine(QPointF(from, 3), QPointF(from, kPhaseRow - 1));
            p.drawLine(QPointF(from, plot.top()), QPointF(from, plot.bottom()));
        }
        // A short taxi has no room for its name; the table has it.
        p.setPen(quietInk());
        if (p.fontMetrics().horizontalAdvance(phase.name) + 6 <= to - from) p.drawText(QRectF(from, 1, to - from, kPhaseRow), Qt::AlignCenter, phase.name);
    }

    QPainterPath altitude, fuel;
    for (qsizetype i = 0; i < m_track.size(); ++i) {
        const double x = xOf(m_track[i].epochSec);
        i == 0 ? altitude.moveTo(x, yFt(m_track[i].altitudeMslFt)) : altitude.lineTo(x, yFt(m_track[i].altitudeMslFt));
        i == 0 ? fuel.moveTo(x, yLbs(m_track[i].fuelLbs)) : fuel.lineTo(x, yLbs(m_track[i].fuelLbs));
    }
    QPainterPath area = altitude;
    area.lineTo(plot.right(), plot.bottom());
    area.lineTo(plot.left(), plot.bottom());
    area.closeSubpath();
    QColor wash = kAltitude;
    wash.setAlphaF(0.12f);
    p.fillPath(area, wash);
    if (hasFuel() && m_reserveLbs > 0) {
        QPen limit(quietInk(), 1.5);
        limit.setDashPattern({4, 3});
        p.setPen(limit);
        p.drawLine(QPointF(plot.left(), yLbs(m_reserveLbs)), QPointF(plot.right(), yLbs(m_reserveLbs)));
        // In the middle, below the cruise: at the sides the altitude crosses the line
        p.drawText(QRectF(plot.left(), yLbs(m_reserveLbs) + 2, plot.width(), 16), Qt::AlignCenter, tl("Final reserve fuel %1").arg(weightText(m_reserveLbs)));
    }
    const auto line = [&p](const QPainterPath& path, const QColor& color) {
        p.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    };
    line(altitude, kAltitude);
    if (hasFuel()) line(fuel, kFuel);

    // Each title stands over its scale, with a piece of its line
    const double titleY = kPhaseRow + kTitleRow / 2.0 - 1.0;
    const auto title = [&](const QString& text, const QColor& color, bool right) {
        const double width = p.fontMetrics().horizontalAdvance(text);
        const double x = right ? this->width() - 6.0 - width : 26.0;
        line([&]() { QPainterPath l(QPointF(x - 20, titleY)); l.lineTo(x - 5, titleY); return l; }(), color);
        p.setPen(chartInk());
        p.drawText(QRectF(x, titleY - 8, width + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, text);
    };
    title("Altitude (ft)", kAltitude, false);
    if (hasFuel()) title(tl("Fuel on board (%1)").arg(weightUnitName()), kFuel, true);

    if (m_readSec > 0) {
        const auto next = std::lower_bound(m_track.cbegin(), m_track.cend(), m_readSec, [](const TrackPoint& t, qint64 s) { return t.epochSec < s; });
        const TrackPoint& b = next == m_track.cend() ? m_track.last() : *next;
        const TrackPoint& a = next == m_track.cbegin() ? b : *(next - 1);
        const double part = b.epochSec > a.epochSec ? static_cast<double>(m_readSec - a.epochSec) / static_cast<double>(b.epochSec - a.epochSec) : 1.0;
        const auto between = [part](double from, double to) { return from + (to - from) * std::clamp(part, 0.0, 1.0); };
        const double ft = between(a.altitudeMslFt, b.altitudeMslFt), lbs = between(a.fuelLbs, b.fuelLbs), x = xOf(m_readSec);
        p.setPen(QPen(quietInk(), 1.0));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        const auto dot = [&](double y, const QColor& color) {
            p.setPen(QPen(paper(Qt::white), 2.0));
            p.setBrush(color);
            p.drawEllipse(QPointF(x, y), 5.0, 5.0);
            p.setBrush(Qt::NoBrush);
        };
        dot(yFt(ft), kAltitude);
        if (hasFuel()) dot(yLbs(lbs), kFuel);
        p.setPen(chartInk());
        p.drawText(QRectF(plot.left(), titleY - 8, plot.width(), 16), Qt::AlignCenter,
                   tl("After %1:  %2 ft%3,  %4 kt over ground").arg(elapsed(std::max<qint64>(0, m_readSec - startSec()))).arg(qRound(ft))
                       .arg(hasFuel() ? tl(",  %1 of fuel").arg(weightText(qRound(lbs))) : QString()).arg(qRound(between(a.groundSpeedKts, b.groundSpeedKts))));
    }

    p.setPen(quietInk());
    const double y = plot.bottom() + 5.0;
    const qint64 span = m_track.last().epochSec - startSec();
    qint64 step = 300;
    for (const qint64 longer : {600, 900, 1800, 3600, 7200, 14400}) if (span / step > 9) step = longer;
    for (qint64 s = 0; s <= span; s += step) {
        const double x = xOf(startSec() + s);
        if (s > 0 && x > plot.right() - 100.0) break; // room for the unit
        p.drawText(QRectF(x - 30, y, 60, 15), Qt::AlignCenter, elapsed(s));
    }
    p.drawText(QRectF(plot.right() - 110, y, 110, 15), Qt::AlignRight, tl("since off block"));
}

DebriefDialog::DebriefDialog(DispatchController* controller, const QString& missionId, QWidget* parent) : QDialog(parent) {
    const Debrief debrief = controller->debriefOf(missionId);
    const QList<TrackPoint> track = controller->savedTrack(missionId);
    const auto mission = controller->findMission(missionId);
    setWindowTitle(tl("Flight Debrief") + (mission ? " " + mission->missionCode : QString()));
    resize(1080, 850);

    auto* root = new QVBoxLayout(this);
    auto* headline = new QLabel(debrief.available ? debrief.headline : tl("This flight has no post-flight record yet."), this);
    headline->setObjectName("headline");
    headline->setWordWrap(true);
    headline->setStyleSheet(themed("background:#0a246a; color:#ffffff; font-family:'Courier New',monospace; font-weight:bold; font-size:12px; padding:5px 8px;"));
    root->addWidget(headline);
    if (debrief.available && !debrief.measured) {
        auto* old = new QLabel(track.size() < 2 ? tl("This flight was not followed in X-Plane, so only the recorded times and fuel are known.")
                                                : tl("This flight was recorded by an earlier version: it has no fuel curve, takeoff or landing figures."), this);
        old->setWordWrap(true);
        root->addWidget(old);
    }
    if (track.size() >= 2) {
        m_chart = new DebriefChart(track, debrief, this);
        root->addWidget(m_chart);
    }

    auto* text = new QTextBrowser(this);
    text->setObjectName("figures");
    QString left, right;
    for (const DebriefSection& s : debrief.sections) {
        const bool onTheRight = s.title == tl("LANDING") || s.title == tl("TAKEOFF") || s.title == tl("PASSENGERS");
        (onTheRight ? right : left) += sectionHtml(s);
    }
    (right.isEmpty() ? left : right) += phasesHtml(debrief);
    m_figures = right.isEmpty() ? left
                                : QString("<table width=\"100%\" cellspacing=\"0\"><tr><td width=\"50%\" style=\"padding-right:6px;\">%1</td>"
                                          "<td width=\"50%\" style=\"padding-left:6px;\">%2</td></tr></table>").arg(left, right);
    text->setHtml(themed(m_figures));
    m_code = mission ? mission->missionCode : tl("flight");
    m_headline = debrief.headline;
    root->addWidget(text, 1);

    auto* bar = new QHBoxLayout();
    auto* replay = new QPushButton(tl("Replay Flight..."), this);
    replay->setEnabled(track.size() >= 2);
    auto* copy = new QPushButton(tl("Copy as Text"), this);
    copy->setEnabled(debrief.available);
    auto* pdf = new QPushButton(tl("Save as PDF..."), this);
    pdf->setEnabled(debrief.available);
    connect(pdf, &QPushButton::clicked, this, &DebriefDialog::askAndSavePdf);
    auto* close = new QPushButton(tl("Close"), this);
    close->setDefault(true);
    bar->addWidget(replay);
    bar->addWidget(copy);
    bar->addWidget(pdf);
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

void DebriefDialog::askAndSavePdf() {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, tl("Save Flight Debrief"), folder + "/Debrief-" + m_code + ".pdf", tl("PDF Files (*.pdf)"));
    if (!path.isEmpty() && !savePdf(path)) QMessageBox::warning(this, tl("Not Saved"), tl("The file could not be written:\n") + path);
}

bool DebriefDialog::savePdf(const QString& path) const {
    QPdfWriter writer(path);
    writer.setTitle(m_code + tl(" flight debrief"));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
    QPainter p(&writer);
    if (!p.isActive()) return false;

    const double wide = m_chart ? m_chart->width() : 1040.0; // drawn at the size of the window, then made to fit
    QFont font = this->font();
    font.setPixelSize(13);
    QTextDocument head, figures;
    for (QTextDocument* d : {&head, &figures}) {
        d->setDefaultFont(font);
        d->setDocumentMargin(0);
        d->setTextWidth(wide);
    }
    head.setHtml(tl("<h3 style=\"margin:0;\">Flight Debrief</h3><p style=\"margin:4px 0 8px 0;\"><b>") + m_headline.toHtmlEscaped() + "</b></p>");
    figures.setHtml(m_figures);
    const double chartHeight = m_chart ? m_chart->height() + 10.0 : 0.0;
    const double high = head.size().height() + chartHeight + figures.size().height();
    const QSizeF page = writer.pageLayout().paintRectPixels(writer.resolution()).size();
    const double scale = std::min(page.width() / wide, page.height() / high);
    p.scale(scale, scale);

    head.drawContents(&p);
    p.translate(0, head.size().height());
    if (m_chart) {
        const Theme shown = currentTheme(); // paper is white
        setCurrentTheme(Theme::Classic);
        p.setFont(font);
        m_chart->draw(p);
        setCurrentTheme(shown);
        p.translate(0, chartHeight);
    }
    figures.drawContents(&p);
    return p.end();
}

} // namespace apron
