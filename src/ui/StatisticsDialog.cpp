#include "StatisticsDialog.h"
#include "FlightWeatherMapWidget.h"
#include "DebriefDialog.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/Economy.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <iterator>

namespace apron {

namespace {
QColor chartInk() { return ink(QColor("#191919")); }
QColor quietInk() { return ink(QColor("#595959")); }
QColor gridLine() { return edge(QColor("#e2e2e2")); }
const QColor kAboveZero("#257de0"), kBelowZero("#8a8f98");
constexpr int kLeft = 56, kTop = 26, kBottom = 22, kRight = 12;
constexpr int kFlightsShown = 40; // a chart of single flights stays readable

// A round step so that about four of them cover the span.
double roundStep(double span) {
    const double least = std::max(span, 1.0) / 4.0, power = std::pow(10.0, std::floor(std::log10(least)));
    for (const double part : {1.0, 2.0, 2.5, 5.0}) if (least <= power * part) return power * part;
    return power * 10.0;
}

QString signedText(int value) { return (value > 0 ? "+" : "") + QString::number(value); }
} // namespace

StatChart::StatChart(const QString& title, bool dots, const QString& whenEmpty, QWidget* parent)
    : QWidget(parent), m_title(title), m_dots(dots), m_whenEmpty(whenEmpty) {
    setMinimumSize(340, 210);
    setMouseTracking(true);
    setAccessibleName(title);
}

void StatChart::setMarks(const QList<StatMark>& marks, const QList<StatLimit>& limits) {
    m_marks = marks;
    m_limits = limits;
    m_reading = -1;
    update();
}

void StatChart::setReading(int mark) {
    if (m_reading == mark) return;
    m_reading = mark;
    update();
}

QRectF StatChart::plotArea() const { return QRectF(rect()).adjusted(kLeft, kTop, -kRight, -kBottom); }

int StatChart::markAt(const QPointF& at) const {
    const QRectF plot = plotArea();
    if (m_marks.isEmpty() || at.x() < plot.left() || at.x() > plot.right()) return -1;
    return std::clamp(static_cast<int>((at.x() - plot.left()) / plot.width() * double(m_marks.size())), 0, int(m_marks.size()) - 1);
}

void StatChart::mouseMoveEvent(QMouseEvent* e) { setReading(markAt(e->position())); }
void StatChart::leaveEvent(QEvent*) { setReading(-1); }
void StatChart::mouseDoubleClickEvent(QMouseEvent* e) {
    const int mark = markAt(e->position());
    if (mark >= 0 && !m_marks[mark].missionId.isEmpty()) emit missionActivated(m_marks[mark].missionId);
}

void StatChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), paper(Qt::white));
    const QRectF plot = plotArea();
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    p.setPen(chartInk());
    const bool any = std::any_of(m_marks.cbegin(), m_marks.cend(), [](const StatMark& m) { return m.value != 0.0 || !m.missionId.isEmpty(); });
    const bool reads = any && m_reading >= 0 && m_reading < m_marks.size();
    p.drawText(QRectF(8, 4, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter, m_title);
    const double titleEnd = 8 + p.fontMetrics().horizontalAdvance(m_title) + 14;
    p.setFont(font());
    if (!any) {
        p.setPen(quietInk());
        p.drawText(plot, Qt::AlignCenter | Qt::TextWordWrap, m_whenEmpty);
        return;
    }
    if (reads) {
        const QRectF room(titleEnd, 4, width() - titleEnd - 8, 18);
        p.drawText(room, Qt::AlignRight | Qt::AlignVCenter, p.fontMetrics().elidedText(m_marks[m_reading].reading, Qt::ElideRight, int(room.width())));
    }

    double low = 0.0, high = 0.0;
    for (const StatMark& m : m_marks) {
        low = std::min(low, m.value);
        high = std::max(high, m.value);
    }
    // A limit belongs in the picture when a figure comes near it
    for (const StatLimit& l : m_limits) if (high > l.value * 0.6) high = std::max(high, l.value * 1.05);
    const double step = roundStep(high - low);
    low = std::floor(low / step) * step;
    high = std::max(std::ceil(high / step) * step, low + step);
    const auto y = [&](double value) { return plot.bottom() - plot.height() * (value - low) / (high - low); };
    for (double tick = low; tick <= high + step * 0.01; tick += step) {
        p.setPen(QPen(std::abs(tick) < step * 0.01 ? quietInk() : gridLine(), 1.0));
        p.drawLine(QPointF(plot.left(), y(tick)), QPointF(plot.right(), y(tick)));
        p.setPen(quietInk());
        p.drawText(QRectF(0, y(tick) - 8, kLeft - 6, 16), Qt::AlignRight | Qt::AlignVCenter, textLocale().toString(tick, 'f', std::abs(step - std::round(step)) > 0.01 ? 1 : 0));
    }

    const double slot = plot.width() / double(m_marks.size());
    const double bar = std::clamp(slot - 2.0, 1.0, 22.0);
    double textEnd = plot.left() - 100.0;
    for (int i = 0; i < m_marks.size(); ++i) {
        const StatMark& m = m_marks[i];
        const double x = plot.left() + slot * (i + 0.5);
        const QColor color = m.value < 0.0 ? kBelowZero : kAboveZero;
        if (i == m_reading) p.fillRect(QRectF(x - slot / 2, plot.top(), slot, plot.height()), QColor(37, 125, 224, 28));
        if (m_dots) {
            p.setPen(QPen(paper(Qt::white), 2.0));
            p.setBrush(color);
            p.drawEllipse(QPointF(x, y(m.value)), 5.0, 5.0);
            p.setBrush(Qt::NoBrush);
        } else if (m.value != 0.0) {
            // Rounded at the end of the bar, straight at zero
            const QRectF r = QRectF(QPointF(x - bar / 2, y(std::max(m.value, 0.0))), QPointF(x + bar / 2, y(std::min(m.value, 0.0))));
            const double round = std::min({4.0, bar / 2, r.height()});
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            path.addRoundedRect(r, round, round);
            path.addRect(m.value > 0.0 ? r.adjusted(0, r.height() - round, 0, 0) : r.adjusted(0, 0, 0, -(r.height() - round)));
            p.fillPath(path, color);
        }
        const double textWidth = p.fontMetrics().horizontalAdvance(m.below);
        if (!m.below.isEmpty() && x - textWidth / 2 > textEnd + 8 && x + textWidth / 2 <= width() - 4) {
            p.setPen(quietInk());
            p.drawText(QRectF(x - textWidth / 2 - 2, plot.bottom() + 4, textWidth + 4, 15), Qt::AlignCenter, m.below);
            textEnd = x + textWidth / 2;
        }
    }
    for (const StatLimit& l : m_limits) {
        if (l.value > high) continue;
        QPen dashed(quietInk(), 1.2);
        dashed.setDashPattern({4, 3});
        p.setPen(dashed);
        p.drawLine(QPointF(plot.left(), y(l.value)), QPointF(plot.right(), y(l.value)));
        const double textWidth = p.fontMetrics().horizontalAdvance(l.text) + 6;
        const QRectF label(plot.right() - textWidth, y(l.value) - 16, textWidth, 15);
        p.fillRect(label, paper(QColor(255, 255, 255, 210)));
        p.drawText(label, Qt::AlignCenter, l.text);
    }
}

StatisticsDialog::StatisticsDialog(DispatchController* controller, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_flights(controller->flownFlights()) {
    setWindowTitle(tl("Flight Statistics"));
    resize(1040, 660);
    auto* root = new QVBoxLayout(this);

    auto* filters = new QHBoxLayout();
    const auto addFilter = [&](const QString& label, const QString& all) {
        auto* box = new QComboBox(this);
        box->addItem(all, QString());
        filters->addWidget(new QLabel(label, this));
        filters->addWidget(box);
        filters->addSpacing(10);
        connect(box, &QComboBox::currentIndexChanged, this, &StatisticsDialog::refresh);
        return box;
    };
    m_pilot = addFilter(tl("Pilot:"), tl("All Pilots"));
    m_aircraft = addFilter(tl("Aircraft:"), tl("All Aircraft"));
    m_period = addFilter(tl("Period:"), tl("All Flights"));
    m_period->addItem(tl("Last 12 Months"), 12);
    m_period->addItem(tl("Last 3 Months"), 3);
    m_period->addItem(tl("Last Month"), 1);
    for (const PilotTotals& t : pilotTotals(m_controller->logbook())) m_pilot->addItem(t.pilot, t.pilot);
    for (const Aircraft& ac : m_controller->data().aircraft) m_aircraft->addItem(ac.tailNumber, ac.id);
    filters->addStretch();
    root->addLayout(filters);

    m_totals = new QLabel(this);
    m_totals->setObjectName("totals");
    m_totals->setTextFormat(Qt::RichText);
    m_totals->setStyleSheet(themed("background:#ffffff; padding:6px;"));
    root->addWidget(m_totals);

    auto* grid = new QGridLayout();
    grid->setSpacing(6);
    const QString followed = tl("Nothing to show yet. Flights that are followed in X-Plane have a landing rate.");
    m_hours = new StatChart(tl("Block hours per month"), false, tl("No flights in this period."), this);
    m_landings = new StatChart(tl("Landing rate (ft/min)"), true, followed, this);
    m_delays = new StatChart(tl("Landed later (+) or earlier (-) than planned (min)"), false, tl("No flight was flown at its planned time."), this);
    m_fuel = new StatChart(tl("Trip fuel more (+) or less (-) than planned (%)"), false, tl("No flight has a fuel plan and both fuel figures."), this);
    grid->addWidget(m_hours, 0, 0);
    grid->addWidget(m_landings, 0, 1);
    grid->addWidget(m_delays, 1, 0);
    grid->addWidget(m_fuel, 1, 1);
    if (const EconomySettings& economy = m_controller->data().settings.economy; economy.enabled) {
        m_results = new StatChart(tl("Result per month (%1)").arg(economy.currency), false, tl("No flights in this period."), this);
        m_byAircraft = new StatChart(tl("Result per aircraft (%1)").arg(economy.currency), false, tl("No flights in this period."), this);
        grid->addWidget(m_results, 0, 2);
        grid->addWidget(m_byAircraft, 1, 2);
        resize(1320, 660);
    }
    root->addLayout(grid, 1);
    for (StatChart* chart : {m_landings, m_delays, m_fuel}) {
        connect(chart, &StatChart::missionActivated, this, [this](const QString& id) { DebriefDialog(m_controller, id, this).exec(); });
    }

    auto* bar = new QHBoxLayout();
    bar->addWidget(new QLabel(tl("Point at a flight for its figures, double-click it for its debrief. The last %1 flights are shown.").arg(kFlightsShown), this), 1);
    m_map = new QPushButton(tl("Map of These Flights..."), this);
    connect(m_map, &QPushButton::clicked, this, &StatisticsDialog::showMap);
    bar->addWidget(m_map);
    auto* close = new QPushButton(tl("Close"), this);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    bar->addWidget(close);
    root->addLayout(bar);
    refresh();
}

void StatisticsDialog::refresh() {
    if (!m_fuel) return; // still being built
    const QString pilot = m_pilot->currentData().toString(), aircraft = m_aircraft->currentData().toString();
    const int months = m_period->currentData().toInt();
    const QDate today = QDateTime::currentDateTimeUtc().date();
    QList<FlownFlight> flights;
    for (const FlownFlight& f : m_flights) {
        if (!pilot.isEmpty() && f.pic.compare(pilot, Qt::CaseInsensitive) != 0 && f.sic.compare(pilot, Qt::CaseInsensitive) != 0) continue;
        if (!aircraft.isEmpty() && f.aircraftId != aircraft) continue;
        if (months > 0 && f.offBlockUtc.date() < today.addMonths(-months)) continue;
        flights << f;
    }
    m_shown = flights;
    m_map->setEnabled(!routesOf(flights).isEmpty());

    const FlightTotals t = totalsOf(flights);
    const QLocale number = textLocale();
    const auto tile = [](const QString& value, const QString& name) {
        return QString("<td style=\"padding:2px 16px;\"><span style=\"font-size:17px; font-weight:bold; color:#191919;\">%1</span><br>"
                       "<span style=\"color:#595959;\">%2</span></td>").arg(value, name);
    };
    m_totals->setText(themed("<table cellspacing=\"0\"><tr>" + tile(number.toString(t.flights), tl("flights")) +
                      tile(QString("%1:%2").arg(t.blockMinutes / 60).arg(t.blockMinutes % 60, 2, 10, QChar('0')), tl("block hours")) +
                      tile(number.toString(t.distanceNm) + " NM", tl("distance")) + tile(number.toString(shownWeight(t.fuelUsedLbs)) + " " + weightUnitName(), tl("fuel used")) +
                      tile(number.toString(t.airports), tl("airports")) +
                      tile(t.onTimePct ? QString("%1 %").arg(*t.onTimePct) : "--", tl("landed on time")) +
                      tile(t.usualLandingFpm ? QString("%1 ft/min").arg(*t.usualLandingFpm) : "--", tl("usual landing")) +
                      (t.passengerPoints ? tile(starsText(*t.passengerPoints), tl("stars of passengers")) : QString()) +
                      tile(t.usualFuelPct ? signedText(*t.usualFuelPct) + " %" : "--", tl("usual trip fuel")) +
                      (t.result ? tile(moneyText(*t.result, m_controller->data().settings.economy.currency), tl("result")) : QString()) + "</tr></table>"));

    QList<StatMark> hours;
    for (const MonthHours& m : hoursByMonth(flights, 12, today)) {
        const QString month = textLocale().toString(m.month, "MMM");
        hours.append({m.minutes / 60.0, month, tl("%1 %2: %3, %4 flight(s)").arg(month).arg(m.month.year()).arg(formatDuration(m.minutes)).arg(m.flights), {}});
    }
    m_hours->setMarks(hours);
    if (m_results) {
        const QString currency = m_controller->data().settings.economy.currency;
        QList<StatMark> results, tails;
        for (const MonthHours& m : hoursByMonth(flights, 12, today)) {
            const QString month = textLocale().toString(m.month, "MMM");
            results.append({double(m.result), month, QString("%1 %2: %3").arg(month).arg(m.month.year()).arg(moneyText(m.result, currency)), {}});
        }
        for (const Aircraft& ac : m_controller->data().aircraft) {
            QList<FlownFlight> own;
            std::copy_if(flights.cbegin(), flights.cend(), std::back_inserter(own), [&](const FlownFlight& f) { return f.aircraftId == ac.id; });
            const FlightTotals of = totalsOf(own);
            if (of.flights > 0) tails.append({double(of.result.value_or(0)), ac.tailNumber, tl("%1: %2, %3 flight(s)").arg(ac.tailNumber, moneyText(of.result.value_or(0), currency)).arg(of.flights), {}});
        }
        m_results->setMarks(results);
        m_byAircraft->setMarks(tails);
    }

    const auto marksOf = [&](std::optional<int> FlownFlight::*figure, const QString& unit, bool withSign) {
        QList<StatMark> marks;
        for (auto f = flights.crbegin(); f != flights.crend() && marks.size() < kFlightsShown; ++f) {
            if (!((*f).*figure)) continue;
            const int value = *((*f).*figure);
            marks.prepend({double(value), textLocale().toString(f->offBlockUtc.date(), "d MMM"),
                           QString("%1  %2-%3  %4%5").arg(f->missionCode, f->departureIcao, f->arrivalIcao, withSign ? signedText(value) : QString::number(value), unit),
                           f->missionId});
        }
        return marks;
    };
    m_landings->setMarks(marksOf(&FlownFlight::landingFpm, " ft/min", false), {{kFirmLandingFpm, tl("firm")}, {kHardLandingFpm, tl("hard")}});
    m_delays->setMarks(marksOf(&FlownFlight::arrivalDelayMin, " min", true), {{double(Debrief::kOnTimeMinutes), tl("late")}});
    m_fuel->setMarks(marksOf(&FlownFlight::fuelDifferencePct, " %", true));
}

void StatisticsDialog::showMap() {
    QDialog dialog(this);
    dialog.setWindowTitle(tl("Flown Routes"));
    dialog.resize(1100, 720);
    auto* layout = new QVBoxLayout(&dialog);
    auto* map = new FlightWeatherMapWidget(m_controller->osmTileProvider(), &dialog);
    const QList<FlownRoute> routes = routesOf(m_shown);
    QSet<QString> airports;
    int flights = 0;
    for (const FlownRoute& r : routes) {
        airports << r.icaoA << r.icaoB;
        flights += r.flights;
    }
    map->setPlanning(true);
    map->setFollowAircraft(false);
    map->setMissionRoute(tl("%1 FLIGHTS, %2 ROUTES, %3 AIRPORTS").arg(flights).arg(routes.size()).arg(airports.size()), {}, {}, nullptr, {});
    map->setLinkStatus(XPlaneLinkState::Disconnected, tl("A WIDER LINE HAS MORE FLIGHTS"));
    map->setFlownRoutes(routes);
    layout->addWidget(map, 1);

    auto* bar = new QHBoxLayout();
    bar->addWidget(new QLabel(tl("Point at an airport for its routes. Drag to move the map, turn the wheel to zoom."), &dialog), 1);
    auto* close = new QPushButton(tl("Close"), &dialog);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    bar->addWidget(close);
    layout->addLayout(bar);
    dialog.exec();
}

} // namespace apron
