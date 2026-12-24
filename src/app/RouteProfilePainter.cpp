#include "RouteProfilePainter.h"
#include "domain/Language.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace apron {
namespace {

constexpr double kTopFt = 50000.0;

struct Frame {
    QRectF plot;
    double totalNm = 1.0;

    double x(double nm) const { return plot.left() + plot.width() * nm / totalNm; }
    double y(double ft) const { return plot.bottom() - plot.height() * std::clamp(ft, 0.0, kTopFt) / kTopFt; }
};

Frame frameOf(const QRectF& area, const RouteCrossSection& s) {
    return {area.adjusted(56, 12, -12, -44), std::max(1.0, s.totalNm())};
}

// The strip around one point, up to the middle between it and its neighbours.
QPair<double, double> strip(const RouteCrossSection& s, qsizetype i) {
    const double here = s.points[i].nm;
    return {i > 0 ? (here + s.points[i - 1].nm) / 2.0 : here,
            i + 1 < s.points.size() ? (here + s.points[i + 1].nm) / 2.0 : here};
}

// Between the two nearest altitudes; nothing when the files have none.
std::optional<double> valueAt(const RouteCrossSection& s, const QList<int>& alt, const QList<float>& values, qsizetype point, double ft) {
    if (alt.isEmpty() || values.size() != alt.size() * s.points.size()) return std::nullopt;
    qsizetype above = std::lower_bound(alt.cbegin(), alt.cend(), static_cast<int>(ft)) - alt.cbegin();
    above = std::min(above, alt.size() - 1);
    const qsizetype below = alt[above] > ft && above > 0 ? above - 1 : above;
    const float a = values[s.index(below, point)], b = values[s.index(above, point)];
    if (std::isnan(a) || std::isnan(b)) return std::nullopt;
    const int span = alt[above] - alt[below];
    return a + (b - a) * (span > 0 ? std::clamp((ft - alt[below]) / span, 0.0, 1.0) : 0.0);
}

// Supercooled water is likely in cloud between 0 and -20 C.
bool icingPossible(const std::optional<double>& tempC) { return tempC && *tempC <= 0.0 && *tempC >= -20.0; }

void paintClouds(QPainter& p, const Frame& f, const RouteCrossSection& s, bool dark) {
    constexpr int kSliceFt = 1000;
    for (qsizetype i = 0; i < s.points.size(); ++i) {
        const auto [from, to] = strip(s, i);
        for (const QList<CloudSpan>* layer : {&s.lowCloud, &s.midCloud, &s.highCloud}) {
            if (layer->size() != s.points.size()) continue;
            const CloudSpan& c = (*layer)[i];
            if (c.coverPct < 10.0f) continue;
            const int alpha = 30 + static_cast<int>(c.coverPct * 1.6);
            for (double ft = c.baseFt; ft < c.topFt; ft += kSliceFt) {
                const double top = std::min<double>(ft + kSliceFt, c.topFt);
                const bool ice = c.coverPct >= 50.0f && icingPossible(valueAt(s, s.altitudesFt, s.tempC, i, (ft + top) / 2.0));
                QColor color = ice ? QColor(56, 189, 248) : dark ? QColor(148, 163, 184) : QColor(100, 116, 139);
                color.setAlpha(alpha);
                p.fillRect(QRectF(QPointF(f.x(from), f.y(top)), QPointF(f.x(to) + 0.5, f.y(ft))), color);
            }
        }
    }
}

void paintTurbulence(QPainter& p, const Frame& f, const RouteCrossSection& s) {
    const QList<int>& alt = s.turbulenceAltitudesFt;
    if (s.turbulenceEdr.size() != alt.size() * s.points.size()) return;
    for (qsizetype a = 0; a < alt.size(); ++a) {
        const double ft = alt[a];
        const double low = a > 0 ? (ft + alt[a - 1]) / 2.0 : ft;
        const double high = a + 1 < alt.size() ? (ft + alt[a + 1]) / 2.0 : ft + 500.0;
        for (qsizetype i = 0; i < s.points.size(); ++i) {
            const float edr = s.turbulenceEdr[s.index(a, i)];
            if (std::isnan(edr) || edr < kModerateEdr) continue;
            const auto [from, to] = strip(s, i);
            const QColor color = edr >= kSevereEdr ? QColor(220, 38, 38, 190) : QColor(234, 88, 12, 160);
            p.fillRect(QRectF(QPointF(f.x(from), f.y(high)), QPointF(f.x(to) + 0.5, f.y(low))), QBrush(color, Qt::BDiagPattern));
        }
    }
}

void paintStorms(QPainter& p, const Frame& f, const RouteCrossSection& s) {
    if (s.storms.size() != s.points.size()) return;
    for (qsizetype i = 0; i < s.points.size(); ++i) {
        const CloudSpan& c = s.storms[i];
        if (c.coverPct < kStormCoverPct) continue;
        const auto [from, to] = strip(s, i);
        const QRectF cell(QPointF(f.x(from), f.y(c.topFt)), QPointF(f.x(to) + 0.5, f.y(c.baseFt)));
        p.fillRect(cell, QColor(190, 24, 93, 60 + static_cast<int>(std::min(c.coverPct, 100.0f))));
        p.fillRect(cell, QBrush(QColor(190, 24, 93, 220), Qt::DiagCrossPattern));
    }
}

void paintRain(QPainter& p, const Frame& f, const RouteCrossSection& s) {
    if (s.rainMmPerHour.size() != s.points.size()) return;
    for (qsizetype i = 0; i < s.points.size(); ++i) {
        const float rain = s.rainMmPerHour[i];
        if (std::isnan(rain) || rain < 0.2f) continue;
        const auto [from, to] = strip(s, i);
        const QColor color = rain >= 8.0f ? QColor(239, 68, 68) : rain >= 2.5f ? QColor(234, 179, 8) : QColor(22, 163, 74);
        p.fillRect(QRectF(QPointF(f.x(from), f.plot.bottom() + 1), QPointF(f.x(to) + 0.5, f.plot.bottom() + 7)), color);
    }
}

void paintFreezingLevel(QPainter& p, const Frame& f, const RouteCrossSection& s, bool dark) {
    if (s.tempC.size() != s.altitudesFt.size() * s.points.size()) return;
    QPainterPath line;
    bool drawing = false;
    for (qsizetype i = 0; i < s.points.size(); ++i) {
        std::optional<double> zero;
        for (qsizetype a = 0; a + 1 < s.altitudesFt.size() && !zero; ++a) { // from below: the lowest crossing
            const float t0 = s.tempC[s.index(a, i)], t1 = s.tempC[s.index(a + 1, i)];
            if (!std::isnan(t0) && !std::isnan(t1) && t0 > 0.0f && t1 <= 0.0f) {
                zero = s.altitudesFt[a] + (s.altitudesFt[a + 1] - s.altitudesFt[a]) * t0 / (t0 - t1);
            }
        }
        if (!zero) {
            drawing = false;
            continue;
        }
        const QPointF at(f.x(s.points[i].nm), f.y(*zero));
        if (drawing) line.lineTo(at);
        else line.moveTo(at);
        drawing = true;
    }
    p.setPen(QPen(dark ? QColor(125, 211, 252) : QColor(3, 105, 161), 1.6, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
}

void paintWinds(QPainter& p, const Frame& f, const RouteCrossSection& s, bool dark) {
    if (s.headwindKts.size() != s.altitudesFt.size() * s.points.size()) return;
    const QFontMetricsF metrics(p.font());
    const int columns = std::clamp(static_cast<int>(f.plot.width() / 110.0), 1, static_cast<int>(s.points.size()));
    double lastY = 1e9;
    for (qsizetype a = 0; a < s.altitudesFt.size(); ++a) {
        const double y = f.y(s.altitudesFt[a]);
        if (s.altitudesFt[a] < 3000 || s.altitudesFt[a] >= kTopFt || lastY - y < metrics.height() + 4) continue;
        lastY = y;
        for (int c = 0; c < columns; ++c) {
            const qsizetype i = static_cast<qsizetype>((c + 0.5) / columns * (s.points.size() - 1));
            const float wind = s.headwindKts[s.index(a, i)];
            if (std::isnan(wind)) continue;
            const int kts = static_cast<int>(std::lround(wind));
            const QString text = kts == 0 ? QString("0") : QString("%1 %2").arg(kts > 0 ? "H" : "T").arg(std::abs(kts));
            const double w = metrics.horizontalAdvance(text);
            const QRectF box(f.x(s.points[i].nm) - w / 2 - 3, y - metrics.height() / 2, w + 6, metrics.height());
            p.fillRect(box, dark ? QColor(11, 22, 38, 170) : QColor(255, 255, 255, 170));
            p.setPen(kts > 5 ? (dark ? QColor(252, 165, 165) : QColor(153, 27, 27))
                             : kts < -5 ? (dark ? QColor(134, 239, 172) : QColor(22, 101, 52)) : (dark ? Qt::white : Qt::black));
            p.drawText(box, Qt::AlignCenter, text);
        }
    }
}

void paintScales(QPainter& p, const Frame& f, const RouteProfileView& v, const QColor& ink, const QColor& grid) {
    p.setPen(QPen(grid, 1));
    for (int ft = 10000; ft < kTopFt; ft += 10000) p.drawLine(QPointF(f.plot.left(), f.y(ft)), QPointF(f.plot.right(), f.y(ft)));
    p.setPen(ink);
    const QFontMetricsF metrics(p.font());
    for (int ft = 0; ft <= kTopFt; ft += 10000) {
        const QRectF box(f.plot.left() - 56, f.y(ft) - metrics.height() / 2, 50, metrics.height());
        p.drawText(box, Qt::AlignRight | Qt::AlignVCenter, ft == 0 ? QString("0 ft") : formatLevel(ft).replace(" FT", " ft"));
    }
    const double y = f.plot.bottom() + 22;
    p.drawText(QPointF(f.plot.left(), y), v.departure);
    const QString end = QString("%1  %2 NM").arg(v.arrival).arg(std::lround(f.totalNm));
    const double endX = f.plot.right() - metrics.horizontalAdvance(end);
    p.drawText(QPointF(endX, y), end);
    int step = 25;
    while (step < 1'000'000 && f.plot.width() * step / f.totalNm < 70) step *= 2;
    for (int nm = step; nm < f.totalNm; nm += step) {
        const QString text = QString::number(nm);
        const double w = metrics.horizontalAdvance(text), x = f.x(nm);
        if (x - w / 2 < f.plot.left() + metrics.horizontalAdvance(v.departure) + 8 || x + w / 2 > endX - 8) continue;
        p.drawLine(QPointF(x, f.plot.bottom()), QPointF(x, f.plot.bottom() + 5));
        p.drawText(QPointF(x - w / 2, y), text);
    }
}

void paintFlightPath(QPainter& p, const Frame& f, const RouteProfileView& v) {
    if (v.cruiseAltitudeFt > 0) {
        double climb = v.climbNm, descent = v.descentNm;
        if (climb <= 0.0) climb = v.cruiseAltitudeFt / 350.0; // about 3 degrees
        if (descent <= 0.0) descent = v.cruiseAltitudeFt / 320.0;
        double cruise = v.cruiseAltitudeFt;
        if (climb + descent > f.totalNm) { // too short to reach the level
            const double share = f.totalNm / (climb + descent);
            climb *= share;
            descent *= share;
            cruise *= share;
        }
        const QPolygonF path({{f.x(0), f.y(0)}, {f.x(climb), f.y(cruise)}, {f.x(f.totalNm - descent), f.y(cruise)}, {f.x(f.totalNm), f.y(0)}});
        p.setPen(QPen(v.dark ? QColor(0, 0, 0, 160) : QColor(255, 255, 255, 210), 6));
        p.drawPolyline(path);
        p.setPen(QPen(v.dark ? QColor(232, 121, 249) : QColor(139, 48, 214), 2.6));
        p.drawPolyline(path);
    }
    if (v.aircraftNm) {
        const QPointF at(f.x(std::clamp(*v.aircraftNm, 0.0, f.totalNm)), f.y(v.aircraftFt));
        p.setPen(QPen(QColor(11, 22, 38), 1.5));
        p.setBrush(QColor(250, 204, 21));
        p.drawPolygon(QPolygonF({at + QPointF(8, 0), at + QPointF(-7, -6), at + QPointF(-4, 0), at + QPointF(-7, 6)}));
        p.setBrush(Qt::NoBrush);
    }
}

void paintLegend(QPainter& p, const QRectF& area, bool dark, const QColor& ink) {
    const QFontMetricsF metrics(p.font());
    double x = area.left() + 56;
    const double y = area.bottom() - 13;
    const auto item = [&](const QString& name, const QBrush& brush) {
        const double w = 14 + 5 + metrics.horizontalAdvance(name) + 14;
        if (x + w > area.right()) return;
        p.fillRect(QRectF(x, y, 14, 9), brush);
        p.setPen(ink);
        p.drawText(QPointF(x + 19, y + 9), name);
        x += w;
    };
    item(tl("Cloud"), dark ? QColor(148, 163, 184) : QColor(100, 116, 139));
    item(tl("Cloud with icing"), QColor(56, 189, 248));
    item(tl("Storms"), QBrush(QColor(190, 24, 93), Qt::DiagCrossPattern));
    item("Turbulence", QBrush(QColor(234, 88, 12), Qt::BDiagPattern));
    item(tl("Rain on the ground"), QColor(22, 163, 74));
    item("0 °C", QBrush(dark ? QColor(125, 211, 252) : QColor(3, 105, 161), Qt::Dense4Pattern));
    p.drawText(QPointF(x, y + 9), tl("H / T: headwind, tailwind in kt"));
}

} // namespace

void paintRouteProfile(QPainter& p, const QRectF& area, const RouteCrossSection& s, const RouteProfileView& v) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = v.dark ? QColor(238, 243, 250) : QColor(30, 41, 59);
    p.fillRect(area, v.dark ? QColor(11, 22, 38) : QColor(255, 255, 255));
    if (!s.isValid()) {
        p.setPen(ink);
        p.drawText(area, Qt::AlignCenter, tl("No forecast from X-Plane for this route."));
        p.restore();
        return;
    }
    const Frame f = frameOf(area, s);
    if (f.plot.width() < 1.0 || f.plot.height() < 1.0) {
        p.restore();
        return;
    }
    QLinearGradient sky(f.plot.topLeft(), f.plot.bottomLeft());
    sky.setColorAt(0, v.dark ? QColor(15, 30, 54) : QColor(219, 234, 254));
    sky.setColorAt(1, v.dark ? QColor(24, 45, 78) : QColor(244, 249, 255));
    p.fillRect(f.plot, sky);

    p.save();
    p.setClipRect(f.plot.adjusted(0, 0, 0, 8));
    p.setRenderHint(QPainter::Antialiasing, false); // no seams between neighbouring strips
    paintClouds(p, f, s, v.dark);
    paintTurbulence(p, f, s);
    paintStorms(p, f, s);
    paintRain(p, f, s);
    p.setRenderHint(QPainter::Antialiasing);
    paintFreezingLevel(p, f, s, v.dark);
    p.restore();
    paintScales(p, f, v, ink, v.dark ? QColor(255, 255, 255, 40) : QColor(15, 23, 42, 45));
    paintWinds(p, f, s, v.dark);
    paintFlightPath(p, f, v);
    paintLegend(p, area, v.dark, ink);
    p.restore();
}

QString describeRouteProfile(const QPointF& at, const QRectF& area, const RouteCrossSection& s) {
    if (!s.isValid()) return {};
    const Frame f = frameOf(area, s);
    if (f.plot.width() < 1.0 || f.plot.height() < 1.0 || !f.plot.contains(at)) return {};
    const double nm = (at.x() - f.plot.left()) / f.plot.width() * f.totalNm;
    const double ft = (f.plot.bottom() - at.y()) / f.plot.height() * kTopFt;
    const qsizetype i = std::clamp<qsizetype>(static_cast<qsizetype>(std::lround(nm / f.totalNm * (s.points.size() - 1))),
                                              0, s.points.size() - 1);
    QStringList lines{QString("%1 NM, %2").arg(std::lround(nm)).arg(formatLevel(static_cast<int>(std::lround(ft / 100.0)) * 100).replace(" FT", " ft"))};
    if (const auto wind = valueAt(s, s.altitudesFt, s.headwindKts, i, ft)) {
        lines << QString("%1 %2 kt").arg(*wind >= 0 ? tl("Headwind") : tl("Tailwind")).arg(std::lround(std::abs(*wind)));
    }
    if (const auto temp = valueAt(s, s.altitudesFt, s.tempC, i, ft)) lines << QString("%1 °C").arg(std::lround(*temp));
    for (const QList<CloudSpan>* layer : {&s.lowCloud, &s.midCloud, &s.highCloud}) {
        if (layer->size() != s.points.size()) continue;
        const CloudSpan& c = (*layer)[i];
        if (c.coverPct >= 10.0f && ft >= c.baseFt && ft <= c.topFt) {
            lines << tl("Cloud %1 %").arg(std::lround(c.coverPct));
            break;
        }
    }
    if (s.storms.size() == s.points.size()) {
        if (const CloudSpan& c = s.storms[i]; c.coverPct >= kStormCoverPct && ft <= c.topFt) {
            lines << tl("Storms on %1 % of the area, tops %2").arg(std::lround(c.coverPct)).arg(formatLevel(static_cast<int>(c.topFt)));
        }
    }
    if (const auto edr = valueAt(s, s.turbulenceAltitudesFt, s.turbulenceEdr, i, ft); edr && *edr >= kModerateEdr) {
        lines << tl("%1 turbulence").arg(*edr >= kSevereEdr ? tl("Severe") : tl("Moderate"));
    }
    return lines.join("\n");
}

} // namespace apron
