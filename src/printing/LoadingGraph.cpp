#include "LoadingGraph.h"
#include "domain/Units.h"
#include "domain/Language.h"

#include <QFont>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
const QColor kInk("#191919"), kQuiet("#555555"), kGrid("#e2e2e2"), kArea("#257de0"), kBad("#a80000");

double roundStep(double span, int most) {
    const double least = std::max(span, 1e-6) / most, power = std::pow(10.0, std::floor(std::log10(least)));
    for (const double part : {1.0, 2.0, 5.0}) if (least <= power * part) return power * part;
    return power * 10.0;
}

QFont graphFont(double px, bool bold = false) {
    QFont f("Courier New");
    f.setPixelSize(qRound(px));
    f.setBold(bold);
    return f;
}
} // namespace

QImage loadingGraph(const WeightBalanceResult& wb, const QSize& size, double scale) {
    const QList<CgLimitPoint>& limits = wb.spec.envelope;
    if (limits.size() < 2) return {};

    struct Mark { const WbCondition* at; QString name; };
    QList<Mark> marks;
    if (wb.cgComputed) {
        for (const Mark& m : {Mark{&wb.zeroFuel, "ZFW"}, Mark{&wb.ramp, tl("RAMP")}, Mark{&wb.takeoff, "TOW"}, Mark{&wb.landing, "LDW"}}) {
            if (m.at->cgArmIn) marks << m;
        }
    }
    double left = limits.first().fwdArmIn, right = limits.first().aftArmIn, low = limits.first().weightLbs, high = low;
    const auto include = [&](double arm, double lbs) {
        left = std::min(left, arm);
        right = std::max(right, arm);
        low = std::min(low, lbs);
        high = std::max(high, lbs);
    };
    for (const CgLimitPoint& l : limits) {
        include(l.fwdArmIn, l.weightLbs);
        include(l.aftArmIn, l.weightLbs);
    }
    for (const Mark& m : marks) include(*m.at->cgArmIn, m.at->weightLbs);
    if (!(right > left) || !(high > low)) return {};
    const double armRoom = (right - left) * 0.08, lbsRoom = (high - low) * 0.07;
    left -= armRoom;
    right += armRoom;
    low -= lbsRoom;
    high += lbsRoom;

    QImage image(size * scale, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter p(&image);
    p.scale(scale, scale);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot(52, 8, size.width() - 52 - 60, size.height() - 8 - 30);
    const auto x = [&](double arm) { return plot.left() + (arm - left) / (right - left) * plot.width(); };
    const auto y = [&](double lbs) { return plot.bottom() - (lbs - low) / (high - low) * plot.height(); };

    p.setFont(graphFont(10));
    const double unit = weightUnit() == WeightUnit::Kilograms ? 1.0 / kLbsPerKg : 1.0; // round steps in the unit shown
    const double lbsStep = roundStep((high - low) * unit, 5) / unit, armStep = roundStep(right - left, 8);
    for (double lbs = std::ceil(low / lbsStep) * lbsStep; lbs <= high; lbs += lbsStep) {
        p.setPen(QPen(kGrid, 1.0));
        p.drawLine(QPointF(plot.left(), y(lbs)), QPointF(plot.right(), y(lbs)));
        p.setPen(kQuiet);
        p.drawText(QRectF(0, y(lbs) - 7, plot.left() - 5, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(shownWeight(lbs)));
    }
    for (double arm = std::ceil(left / armStep) * armStep; arm <= right; arm += armStep) {
        p.setPen(QPen(kGrid, 1.0));
        p.drawLine(QPointF(x(arm), plot.top()), QPointF(x(arm), plot.bottom()));
        p.setPen(kQuiet);
        p.drawText(QRectF(x(arm) - 25, plot.bottom() + 2, 50, 13), Qt::AlignCenter, QString::number(arm, 'f', armStep < 1.0 ? 1 : 0));
    }
    p.drawText(QRectF(plot.left(), plot.bottom() + 15, plot.width(), 13), Qt::AlignCenter, tl("CG, INCHES AFT OF DATUM  (WEIGHT IN ") + weightUnitName().toUpper() + ")");

    QPolygonF area;
    for (const CgLimitPoint& l : limits) area << QPointF(x(l.fwdArmIn), y(l.weightLbs));
    for (auto it = limits.crbegin(); it != limits.crend(); ++it) area << QPointF(x(it->aftArmIn), y(it->weightLbs));
    QColor wash = kArea;
    wash.setAlpha(30);
    p.setPen(QPen(kArea, 1.5));
    p.setBrush(wash);
    p.drawPolygon(area);

    // The weight limits, named on the right. Names that would touch move apart.
    struct Limit { QString name; int lbs; };
    QList<Limit> lines;
    for (const Limit& l : {Limit{"MZFW", wb.spec.mzfwLbs}, Limit{"MLW", wb.spec.mlwLbs}, Limit{"MTOW", wb.spec.mtowLbs}}) {
        if (l.lbs > low && l.lbs < high) lines << l;
    }
    std::sort(lines.begin(), lines.end(), [](const Limit& a, const Limit& b) { return a.lbs < b.lbs; });
    double before = size.height() + 100.0;
    for (const Limit& l : lines) {
        p.setPen(QPen(kQuiet, 1.0, Qt::DashLine));
        p.drawLine(QPointF(plot.left(), y(l.lbs)), QPointF(plot.right(), y(l.lbs)));
        const double at = std::min(y(l.lbs), before - 12.0);
        before = at;
        p.setPen(kQuiet);
        p.drawText(QRectF(plot.right() + 5, at - 7, 55, 14), Qt::AlignLeft | Qt::AlignVCenter, l.name);
    }

    if (marks.size() >= 2) { // burning the fuel moves along this line
        p.setPen(QPen(kInk, 1.5));
        for (qsizetype i = 1; i < marks.size(); ++i) {
            if (marks[i - 1].name == "ZFW") continue;
            p.drawLine(QPointF(x(*marks[i - 1].at->cgArmIn), y(marks[i - 1].at->weightLbs)), QPointF(x(*marks[i].at->cgArmIn), y(marks[i].at->weightLbs)));
        }
        p.setPen(QPen(kInk, 1.0, Qt::DotLine));
        p.drawLine(QPointF(x(*wb.landing.cgArmIn), y(wb.landing.weightLbs)), QPointF(x(*wb.zeroFuel.cgArmIn), y(wb.zeroFuel.weightLbs)));
    }
    p.setFont(graphFont(10, true));
    for (const Mark& m : marks) {
        const bool ramp = m.name == tl("RAMP"); // beside the takeoff, a small mark without a name
        const QPointF at(x(*m.at->cgArmIn), y(m.at->weightLbs));
        const bool bad = m.at->cgOutOfLimits() || m.at->overWeight();
        p.setPen(QPen(Qt::white, 1.5));
        p.setBrush(bad ? kBad : kInk);
        p.drawEllipse(at, ramp ? 2.8 : 4.5, ramp ? 2.8 : 4.5);
        if (ramp && !bad) continue;
        const QString text = m.name + (bad ? tl(" OUT") : "");
        const bool onTheLeft = at.x() + 60 > plot.right();
        const QRectF label(onTheLeft ? at.x() - 68 : at.x() + 8, at.y() - 7, 60, 14);
        p.setPen(bad ? kBad : kInk);
        p.drawText(label, (onTheLeft ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, text);
    }
    return image;
}

} // namespace apron
