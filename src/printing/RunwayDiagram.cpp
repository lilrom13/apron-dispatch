#include "RunwayDiagram.h"
#include "domain/Geo.h"
#include "domain/RunwayPlanning.h"
#include "domain/Language.h"

#include <QFont>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace apron {

namespace {

QPointF direction(double headingTrue) { // unit vector, north up
    const double rad = headingTrue * std::numbers::pi / 180.0;
    return {std::sin(rad), -std::cos(rad)};
}

QFont diagramFont(double px, bool bold) {
    QFont f("Courier New");
    f.setPixelSize(qRound(px));
    f.setBold(bold);
    return f;
}

// Runway 09L lies to the left of 09R.
int sideOf(const QString& ident) { return ident.endsWith('L') ? -1 : ident.endsWith('R') ? 1 : 0; }

void drawArrow(QPainter& p, const QPointF& from, const QPointF& to, double head) {
    const QPointF along = to - from;
    const double length = std::hypot(along.x(), along.y());
    if (length < 1.0) return;
    const QPointF u = along / length, side(-u.y(), u.x());
    p.drawLine(from, to - u * head * 0.6);
    p.setBrush(p.pen().color());
    p.drawPolygon(QPolygonF({to, to - u * head + side * head * 0.5, to - u * head - side * head * 0.5}));
}

} // namespace

bool drawRunwayDiagram(QPainter& p, const QRectF& area, const Airport& airport, const RunwayPlan& plan, const StationWeather* weather) {
    QList<RunwayEnd> runways; // each one once, and the planned one in its direction of use
    for (const RunwayEnd& end : runwayEnds(airport)) {
        const bool planned = plan.end && plan.end->ident == end.ident;
        const auto same = std::find_if(runways.begin(), runways.end(), [&](const RunwayEnd& r) { return r.ident == end.oppositeIdent && r.oppositeIdent == end.ident; });
        if (same == runways.end()) runways << end;
        else if (planned) *same = end;
    }
    if (runways.isEmpty()) return false;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double radius = std::min(area.width(), area.height()) / 2.0 - 8.0;
    const QPointF center = area.center();
    p.setPen(QPen(QColor("#9a9a9a"), 0.8));
    p.setBrush(Qt::white);
    p.drawEllipse(center, radius, radius);
    for (int deg = 0; deg < 360; deg += 30) p.drawLine(center + direction(deg) * radius, center + direction(deg) * (radius - (deg % 90 ? 2.5 : 5.0)));
    p.setFont(diagramFont(8.0, true));
    p.setPen(QColor("#555555"));
    p.drawText(QRectF(center.x() - 8, center.y() - radius - 9, 16, 9), Qt::AlignCenter, "N");

    int longest = 1;
    for (const RunwayEnd& r : runways) longest = std::max(longest, r.lengthFt);
    for (const bool planned : {false, true}) {
        for (const RunwayEnd& r : runways) {
            if ((plan.end && plan.end->ident == r.ident) != planned) continue;
            const QPointF u = direction(r.headingTrue), right(-u.y(), u.x());
            const double half = radius * 0.66 * std::clamp(static_cast<double>(r.lengthFt) / longest, 0.3, 1.0);
            const QPointF middle = center + right * (sideOf(r.ident) * 5.0);
            p.setPen(QPen(planned ? QColor("#111111") : QColor("#b0b0b0"), planned ? 5.0 : 3.5, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(middle - u * half, middle + u * half);
            if (!planned) continue;
            p.setFont(diagramFont(9.5, true));
            const QPointF label = middle - u * (half + 9.0);
            p.setPen(QColor("#111111"));
            p.drawText(QRectF(label.x() - 14, label.y() - 7, 28, 14), Qt::AlignCenter, r.ident);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white); // points where the aircraft goes
            const QPointF tip = middle + u * (half * 0.75);
            p.drawPolygon(QPolygonF({tip, tip - u * 7.0 + right * 2.0, tip - u * 7.0 - right * 2.0}));
        }
    }

    if (weather && weather->windDirDegTrue && weather->windSpeedKts > 0) { // blowing from the edge towards the middle
        const QPointF from = direction(*weather->windDirDegTrue);
        p.setPen(QPen(QColor("#1144aa"), 1.8));
        drawArrow(p, center + from * (radius + 6.0), center + from * (radius * 0.55), 7.0);
    }
    p.restore();
    return true;
}

QImage runwayDiagramStrip(const MissionInputs& inputs, const MissionMetrics& metrics, const WeatherBriefing& weather,
                          const QSize& size, double scale) {
    QImage image((QSizeF(size) * scale).toSize(), QImage::Format_RGB32);
    if (image.isNull()) return {};
    image.fill(Qt::white);
    QPainter p(&image);
    p.scale(scale, scale);
    bool any = false;
    const auto panel = [&](double left, const QString& title, const Airport* airport, const RunwayPlan& plan) {
        if (!airport) return;
        const StationWeather* wx = weather.find(airport->icao);
        if (!drawRunwayDiagram(p, QRectF(left, 0, size.height(), size.height()), *airport, plan, wx)) return;
        any = true;
        const QRectF text(left + size.height() + 8, 0, size.width() / 2.0 - size.height() - 12, size.height());
        p.setFont(diagramFont(12, true));
        p.setPen(Qt::black);
        p.drawText(text.adjusted(0, 18, 0, 0), Qt::AlignLeft, title + " " + airport->icao);
        p.drawText(text.adjusted(0, 34, 0, 0), Qt::AlignLeft, plan.end ? "RWY " + plan.end->ident : tl("NO RUNWAY CHOSEN"));
        p.setFont(diagramFont(12, true));
        p.setPen(QColor("#1144aa"));
        p.drawText(text.adjusted(0, 50, 0, 0), Qt::AlignLeft, wx ? tl("WIND ") + formatWind(*wx) : tl("WIND NOT KNOWN"));
    };
    panel(0, "DEP", inputs.dep, metrics.depRunway);
    panel(size.width() / 2.0, "ARR", inputs.arr, metrics.arrRunway);
    p.end();
    return any ? image : QImage();
}

} // namespace apron
