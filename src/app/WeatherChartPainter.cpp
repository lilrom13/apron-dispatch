#include "WeatherChartPainter.h"
#include "WorldMapData.h"
#include "domain/Geo.h"
#include "services/OsmTileProvider.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace apron {
namespace {

constexpr double kMinLatSpanDeg = 6.0;
constexpr double kMaxLatDeg = 82.0;

// Chart colours
const QColor kOceanColor(135, 198, 246);    // #87C6F6 sky-blue sea & lakes
const QColor kLandColor(246, 246, 213);     // #F6F6D5 pale cream land
const QColor kCoastColor(115, 158, 190);    // subtle coastal hairline
const QColor kBorderColor(178, 178, 168);   // muted country borders
const QColor kPillBg(116, 116, 116);        // dark-gray degree pills
const QColor kAirportBlue(160, 212, 248);   // light-blue DEP/ARR/waypoint box
const QColor kAlternateYellow(252, 234, 78);// yellow ALTN box
const QColor kProfileRed(225, 29, 46);      // red vertical profile line

double unwrappedLonToX0(double lonDeg) { return ((lonDeg + 180.0) / 360.0) * 256.0; }
double latToY0(double latDeg) { return mercator::latToWorldPy(std::clamp(latDeg, -kMaxLatDeg, kMaxLatDeg), 0.0); }
double x0ToUnwrappedLon(double x0) { return (x0 / 256.0) * 360.0 - 180.0; }
double y0ToLat(double y0) { return mercator::worldPyToLat(std::clamp(y0, 0.0, 256.0), 0.0); }

// In pixels of the chart: points would grow a second time on a printer, which has far more dots per inch.
int chartPixels(double pt) { return static_cast<int>(std::lround(pt * 96.0 / 72.0)); }

QFont chartFont(double pt, bool bold = false) {
    QFont f("Courier New");
    f.setPixelSize(chartPixels(pt));
    f.setBold(bold);
    return f;
}

QFont chartSans(double pt, bool bold = false) {
    QFont f("Arial");
    f.setPixelSize(chartPixels(pt));
    f.setBold(bold);
    return f;
}

QString formatValidStamp(const QDateTime& validUtc) {
    if (!validUtc.isValid()) return "NO FORECAST";
    const QDateTime u = validUtc.toUTC();
    static const QLocale en(QLocale::English, QLocale::UnitedStates);
    return QString("VALID %1 UTC ON %2").arg(u.toString("HH"), en.toString(u, "dd.MMM.yyyy"));
}

QString flightFooterLine(const WeatherChartView& view) {
    const QString code = view.missionCode.isEmpty() ? "---" : view.missionCode;
    const QString dep = view.departureIcao.isEmpty() ? "---" : view.departureIcao;
    const QString arr = view.arrivalIcao.isEmpty() ? "---" : view.arrivalIcao;
    return QString("  Flight: %1        Dep / Dest: %2 / %3").arg(code, dep, arr);
}

struct ChartFrame {
    QRectF outer;
    QRectF plot;
    QRectF infoBar;    // optional row 1 of bottom footer (empty if single-row)
    QRectF flightBar;  // row 2 of bottom footer ("Flight: ... Dep / Dest: ...")
};

ChartFrame buildChartFrame(const QRectF& area, bool twoRowFooter) {
    ChartFrame f;
    f.outer = area.adjusted(4, 4, -4, -4);
    if (f.outer.width() < 80 || f.outer.height() < 80) return f;
    constexpr double kFlightH = 21.0;
    const double infoH = twoRowFooter ? 27.0 : 0.0;
    f.flightBar = QRectF(f.outer.left(), f.outer.bottom() - kFlightH, f.outer.width(), kFlightH);
    if (twoRowFooter) {
        f.infoBar = QRectF(f.outer.left(), f.flightBar.top() - infoH, f.outer.width(), infoH);
    }
    f.plot = QRectF(f.outer.left(), f.outer.top(), f.outer.width(), f.outer.height() - kFlightH - infoH);
    return f;
}

void drawChartFooterChrome(QPainter& p, const ChartFrame& f, const WeatherChartView& view, const QString& missing = {}) {
    p.save();
    p.fillRect(f.flightBar, Qt::white);
    if (!f.infoBar.isEmpty()) p.fillRect(f.infoBar, Qt::white);

    p.setPen(QPen(Qt::black, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(f.outer);
    p.drawLine(f.flightBar.topLeft(), f.flightBar.topRight());
    if (!f.infoBar.isEmpty()) p.drawLine(f.infoBar.topLeft(), f.infoBar.topRight());

    p.setFont(chartFont(9.0));
    p.setPen(Qt::black);
    p.drawText(f.flightBar.adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, flightFooterLine(view));
    QStringList notes;
    if (!view.note.isEmpty()) notes << view.note;
    if (!missing.isEmpty()) notes << missing;
    if (!notes.isEmpty()) {
        p.setFont(chartFont(9.0, true));
        p.setPen(QColor(168, 0, 0));
        p.drawText(f.flightBar.adjusted(330, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter,
                   QFontMetricsF(p.font()).elidedText(notes.join(" | "), Qt::ElideRight, f.flightBar.width() - 338));
    }
    p.restore();
}

struct MapProjection {
    QRectF plot;
    double x0Left = 0.0;
    double x0Span = 1.0;
    double y0Top = 0.0;
    double y0Span = 1.0;
    double midLon = 0.0;

    bool isValid() const { return plot.width() > 30.0 && plot.height() > 30.0 && x0Span > 0.0 && y0Span > 0.0; }

    double unwrapLon(double lonDeg) const { return midLon + geo::angleDiffDeg(lonDeg, midLon); }

    QPointF toScreenUnwrapped(double latDeg, double lonDeg) const {
        const double x = plot.left() + (unwrappedLonToX0(lonDeg) - x0Left) / x0Span * plot.width();
        const double y = plot.top() + (latToY0(latDeg) - y0Top) / y0Span * plot.height();
        return {x, y};
    }

    QPointF toScreen(double latDeg, double lonDeg) const { return toScreenUnwrapped(latDeg, unwrapLon(lonDeg)); }

    bool toLatLon(const QPointF& pt, double& latDeg, double& lonDeg) const {
        if (!plot.contains(pt)) return false;
        const double x0 = x0Left + (pt.x() - plot.left()) / plot.width() * x0Span;
        const double y0 = y0Top + (pt.y() - plot.top()) / plot.height() * y0Span;
        latDeg = y0ToLat(y0);
        lonDeg = x0ToUnwrappedLon(x0);
        return true;
    }
};

MapProjection buildProjection(const QRectF& plot, const ChartArea& box) {
    MapProjection proj;
    proj.plot = plot;
    if (plot.width() <= 30.0 || plot.height() <= 30.0 || box.east <= box.west || box.north <= box.south) return proj;

    double x0L = unwrappedLonToX0(box.west);
    double x0R = unwrappedLonToX0(box.east);
    double y0T = latToY0(box.north);
    double y0B = latToY0(box.south);
    double dx = std::max(0.2, x0R - x0L);
    double dy = std::max(0.2, y0B - y0T);

    const double targetAspect = plot.width() / plot.height();
    if (dx / dy < targetAspect) {
        const double wantDx = dy * targetAspect;
        const double pad = (wantDx - dx) * 0.5;
        x0L -= pad;
        x0R += pad;
        dx = wantDx;
    } else if (dx / dy > targetAspect) {
        const double wantDy = dx / targetAspect;
        const double pad = (wantDy - dy) * 0.5;
        y0T = std::max(0.5, y0T - pad);
        y0B = std::min(255.5, y0B + pad);
        dy = std::max(0.2, y0B - y0T);
    }

    proj.x0Left = x0L;
    proj.x0Span = dx;
    proj.y0Top = y0T;
    proj.y0Span = dy;
    proj.midLon = 0.5 * (box.west + box.east);
    return proj;
}

// Draws the offline Natural Earth 1:50m vector basemap in cream-land / sky-blue-water styling.
void paintChartVectorBasemap(QPainter& p, const MapProjection& proj) {
    p.save();
    p.setClipRect(proj.plot);
    p.fillRect(proj.plot, kOceanColor);

    const WorldMapData& map = worldMapData();
    if (!map.isLoaded()) {
        p.restore();
        return;
    }

    const double westLon = x0ToUnwrappedLon(proj.x0Left);
    const double eastLon = x0ToUnwrappedLon(proj.x0Left + proj.x0Span);
    const double northLat = y0ToLat(proj.y0Top);
    const double southLat = y0ToLat(proj.y0Top + proj.y0Span);

    auto drawShapes = [&](const QList<MapShape>& shapes, bool closed, const QPen& pen, const QBrush& brush) {
        p.setPen(pen);
        p.setBrush(brush);
        for (const double shift : {-360.0, 0.0, 360.0}) {
            if (180.0 + shift < westLon || -180.0 + shift > eastLon) continue;
            for (const MapShape& s : shapes) {
                if (s.maxLat < southLat || s.minLat > northLat) continue;
                if (s.maxLon + shift < westLon || s.minLon + shift > eastLon) continue;
                QPolygonF poly;
                poly.reserve(s.points.size());
                for (const QPointF& pt : s.points) {
                    poly << proj.toScreenUnwrapped(pt.y(), pt.x() + shift);
                }
                if (closed) p.drawPolygon(poly);
                else p.drawPolyline(poly);
            }
        }
    };

    drawShapes(map.land, true, QPen(kCoastColor, 0.6), kLandColor);
    drawShapes(map.lakes, true, QPen(kCoastColor, 0.5), kOceanColor);
    drawShapes(map.borders, false, QPen(kBorderColor, 0.8), Qt::NoBrush);
    p.restore();
}

// Draws dotted lat/lon graticule + signature dark-gray degree pills inside top & left edges.
void paintChartGraticule(QPainter& p, const MapProjection& proj) {
    const double westLon = x0ToUnwrappedLon(proj.x0Left);
    const double eastLon = x0ToUnwrappedLon(proj.x0Left + proj.x0Span);
    const double northLat = y0ToLat(proj.y0Top);
    const double southLat = y0ToLat(proj.y0Top + proj.y0Span);
    const double span = std::max(eastLon - westLon, northLat - southLat);

    double step = 2.0;
    if (span > 65.0) step = 10.0;
    else if (span > 32.0) step = 5.0;
    else if (span > 16.0) step = 2.0;
    else step = 1.0;

    p.save();
    p.setClipRect(proj.plot);
    p.setPen(QPen(QColor(0, 0, 0, 90), 0.75, Qt::DotLine));

    const double firstLat = std::ceil(southLat / step) * step;
    for (double lat = firstLat; lat <= northLat; lat += step) {
        if (std::abs(lat) > kMaxLatDeg) continue;
        const double y = proj.toScreenUnwrapped(lat, westLon).y();
        p.drawLine(QPointF(proj.plot.left(), y), QPointF(proj.plot.right(), y));
    }
    const double firstLon = std::ceil(westLon / step) * step;
    for (double lon = firstLon; lon <= eastLon; lon += step) {
        const double x = proj.toScreenUnwrapped(northLat, lon).x();
        p.drawLine(QPointF(x, proj.plot.top()), QPointF(x, proj.plot.bottom()));
    }

    // Dark-gray rectangular pills with white text tucked inside top & left borders
    const QFont pillFont = chartSans(7.5, true);
    p.setFont(pillFont);
    const QFontMetricsF fm(pillFont);

    double lastX = -1e9;
    for (double lon = firstLon; lon <= eastLon; lon += step) {
        const double x = proj.toScreenUnwrapped(northLat, lon).x();
        if (x < proj.plot.left() + 34 || x > proj.plot.right() - 24 || x - lastX < 46.0) continue;
        lastX = x;
        const double norm = mercator::normalizeLon(lon);
        const QString lbl = QString("%1%2").arg(std::abs(norm), 0, 'f', 1).arg(norm >= 0 ? "E" : "W");
        const double w = fm.horizontalAdvance(lbl) + 6.0;
        const QRectF pill(x - w * 0.5, proj.plot.top() + 3.0, w, fm.height() + 1.0);
        p.fillRect(pill, kPillBg);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, lbl);
    }

    double lastY = -1e9;
    for (double lat = firstLat; lat <= northLat; lat += step) {
        if (std::abs(lat) > kMaxLatDeg) continue;
        const double y = proj.toScreenUnwrapped(lat, westLon).y();
        if (y < proj.plot.top() + 24 || y > proj.plot.bottom() - 12 || std::abs(y - lastY) < 28.0) continue;
        lastY = y;
        const QString lbl = QString("%1%2").arg(std::abs(lat), 0, 'f', 1).arg(lat >= 0 ? "N" : "S");
        const double w = fm.horizontalAdvance(lbl) + 6.0;
        const QRectF pill(proj.plot.left() + 3.0, y - (fm.height() + 1.0) * 0.5, w, fm.height() + 1.0);
        p.fillRect(pill, kPillBg);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, lbl);
    }
    p.restore();
}

// Draws solid black route line, black square waypoint markers, light-blue DEP/ARR boxes, yellow ALTN box.
void paintChartRoute(QPainter& p, const MapProjection& proj, const WeatherChartView& view, QList<QRectF>& taken) {
    if (view.route.isEmpty()) return;
    p.save();
    p.setClipRect(proj.plot);

    // Solid black route line along great circles
    p.setPen(QPen(Qt::black, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    for (int i = 0; i + 1 < view.route.size(); ++i) {
        const RouteNode& a = view.route[i];
        const RouteNode& b = view.route[i + 1];
        const int steps = std::clamp(static_cast<int>(geo::greatCircleNm(a.latitude, a.longitude, b.latitude, b.longitude) / 40.0), 1, 100);
        QPolygonF leg;
        for (int s = 0; s <= steps; ++s) {
            double lat = 0.0, lon = 0.0;
            geo::greatCirclePoint(a.latitude, a.longitude, b.latitude, b.longitude, static_cast<double>(s) / steps, lat, lon);
            leg << proj.toScreen(lat, lon);
        }
        p.drawPolyline(leg);
    }

    // Black square markers at every route node
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    for (const RouteNode& n : view.route) {
        const QPointF pt = proj.toScreen(n.latitude, n.longitude);
        if (proj.plot.contains(pt)) p.fillRect(QRectF(pt.x() - 2.5, pt.y() - 2.5, 5.0, 5.0), Qt::black);
    }

    const QFont tagFont = chartSans(8.0, false);
    const QFontMetricsF fm(tagFont);
    p.setFont(tagFont);

    auto drawIcaoBox = [&](double lat, double lon, const QString& icao, const QColor& fill) {
        const QPointF pt = proj.toScreen(lat, lon);
        if (!proj.plot.contains(pt)) return;
        p.fillRect(QRectF(pt.x() - 2.5, pt.y() - 2.5, 5.0, 5.0), Qt::black);

        const double w = fm.horizontalAdvance(icao) + 6.0;
        const double h = fm.height() + 2.0;
        QRectF box(pt.x() + 5.0, pt.y() + 2.0, w, h);
        for (const QPointF& pos : {QPointF(pt.x() + 5.0, pt.y() + 2.0),
                                   QPointF(pt.x() + 5.0, pt.y() - h - 2.0),
                                   QPointF(pt.x() - w - 5.0, pt.y() + 2.0),
                                   QPointF(pt.x() - w - 5.0, pt.y() - h - 2.0)}) {
            const QRectF cand(pos, QSizeF(w, h));
            if (!proj.plot.adjusted(4, 22, -4, -4).contains(cand)) continue;
            if (std::none_of(taken.cbegin(), taken.cend(), [&](const QRectF& r) { return r.intersects(cand); })) {
                box = cand;
                break;
            }
        }
        box.moveLeft(std::clamp(box.left(), proj.plot.left() + 4.0, proj.plot.right() - box.width() - 4.0));
        box.moveTop(std::clamp(box.top(), proj.plot.top() + 22.0, proj.plot.bottom() - box.height() - 4.0));
        taken << box;

        p.setPen(QPen(Qt::black, 0.85));
        p.setBrush(fill);
        p.drawRect(box);
        p.setPen(Qt::black);
        p.drawText(box, Qt::AlignCenter, icao);
    };

    drawIcaoBox(view.route.first().latitude, view.route.first().longitude,
                view.departureIcao.isEmpty() ? view.route.first().ident : view.departureIcao, kAirportBlue);
    if (view.route.size() >= 2) {
        drawIcaoBox(view.route.last().latitude, view.route.last().longitude,
                    view.arrivalIcao.isEmpty() ? view.route.last().ident : view.arrivalIcao, kAirportBlue);
    }
    if (view.alternate) {
        drawIcaoBox(view.alternate->latitude, view.alternate->longitude, view.alternate->icao, kAlternateYellow);
    }

    if (view.aircraftLatLon) {
        const QPointF acPt = proj.toScreen(view.aircraftLatLon->y(), view.aircraftLatLon->x());
        if (proj.plot.contains(acPt)) {
            p.save();
            p.translate(acPt);
            p.rotate(view.aircraftHeadingDeg);
            p.setPen(QPen(Qt::black, 1.2));
            p.setBrush(kAlternateYellow);
            p.drawPolygon(QPolygonF({{0, -7}, {5.5, 6}, {0, 3.5}, {-5.5, 6}}));
            p.restore();
            taken << QRectF(acPt.x() - 9, acPt.y() - 9, 18, 18);
        }
    }
    p.restore();
}

// ---- SIGWX smooth contour extraction (directed cell boundaries + Chaikin smoothing) --------

struct GridEdge {
    int x0, y0, x1, y1;
};

quint64 vertexKey(int x, int y) { return (static_cast<quint64>(static_cast<quint32>(x)) << 32) | static_cast<quint32>(y); }

// Extracts closed screen-space polygons bounding all cells with (at(r, c) & mask), oriented clockwise in screen space
// (so the exterior of the hazard is always to the left of each directed edge — needed for outward CB scallops!).
QList<QPolygonF> extractSmoothContours(const SignificantWeather& wx, quint8 mask, const MapProjection& proj) {
    QList<GridEdge> edges;
    for (int r = 0; r < wx.rows; ++r) {
        for (int c = 0; c < wx.columns; ++c) {
            if (!(wx.at(r, c) & mask)) continue;
            // In screen coords (x right, y down), clockwise winding around an active cell (c..c+1, r..r+1) puts exterior on left:
            if (r == 0 || !(wx.at(r - 1, c) & mask)) edges.append({c, r, c + 1, r});           // top edge: left -> right
            if (c + 1 == wx.columns || !(wx.at(r, c + 1) & mask)) edges.append({c + 1, r, c + 1, r + 1}); // right: top -> bottom
            if (r + 1 == wx.rows || !(wx.at(r + 1, c) & mask)) edges.append({c + 1, r + 1, c, r + 1});    // bottom: right -> left
            if (c == 0 || !(wx.at(r, c - 1) & mask)) edges.append({c, r + 1, c, r});           // left: bottom -> top
        }
    }
    if (edges.isEmpty()) return {};

    QHash<quint64, QList<int>> byStart;
    for (int i = 0; i < edges.size(); ++i) byStart[vertexKey(edges[i].x0, edges[i].y0)] << i;

    std::vector<quint8> used(static_cast<size_t>(edges.size()), 0);
    QList<QPolygonF> loops;
    for (int startIdx = 0; startIdx < edges.size(); ++startIdx) {
        if (used[startIdx]) continue;
        QList<QPoint> gridPts;
        int cur = startIdx;
        while (cur >= 0 && !used[cur]) {
            used[cur] = true;
            gridPts << QPoint(edges[cur].x0, edges[cur].y0);
            const quint64 nextKey = vertexKey(edges[cur].x1, edges[cur].y1);
            int nextIdx = -1;
            const auto it = byStart.constFind(nextKey);
            if (it != byStart.cend()) {
                for (int cand : *it) {
                    if (!used[cand]) {
                        nextIdx = cand;
                        break;
                    }
                }
            }
            cur = nextIdx;
        }
        if (gridPts.size() < 4) continue;

        // Convert to screen coordinates and apply 2 passes of closed Chaikin smoothing for organic weather curves
        QPolygonF poly;
        poly.reserve(gridPts.size());
        for (const QPoint& gp : gridPts) {
            const double lon = wx.west + (gp.x() - 0.5) * wx.stepDeg;
            const double lat = wx.north - (gp.y() - 0.5) * wx.stepDeg;
            poly << proj.toScreenUnwrapped(lat, lon);
        }
        for (int pass = 0; pass < 2; ++pass) {
            QPolygonF smooth;
            smooth.reserve(poly.size() * 2);
            const int n = poly.size();
            for (int i = 0; i < n; ++i) {
                const QPointF& a = poly[i];
                const QPointF& b = poly[(i + 1) % n];
                smooth << (a * 0.75 + b * 0.25) << (a * 0.25 + b * 0.75);
            }
            poly = std::move(smooth);
        }
        loops << std::move(poly);
    }
    return loops;
}

// Draws WMO/ICAO scalloped cumulonimbus (CB) boundary along a closed clockwise screen-space contour.
void drawScallopedLoop(QPainter& p, const QPolygonF& loop, double scallopSpan = 13.0) {
    if (loop.size() < 3) return;
    // Resample perimeter into roughly equal chords of length scallopSpan
    QList<QPointF> pts;
    double accum = 0.0;
    pts << loop.first();
    const int n = loop.size();
    for (int i = 0; i < n; ++i) {
        QPointF a = loop[i];
        const QPointF b = loop[(i + 1) % n];
        double seg = std::hypot(b.x() - a.x(), b.y() - a.y());
        while (accum + seg >= scallopSpan && seg > 1e-3) {
            const double need = scallopSpan - accum;
            const double t = need / seg;
            a = a + (b - a) * t;
            pts << a;
            seg -= need;
            accum = 0.0;
        }
        accum += seg;
    }
    if (pts.size() < 3) return;

    QPainterPath path;
    path.moveTo(pts.first());
    const int m = pts.size();
    for (int i = 0; i < m; ++i) {
        const QPointF& a = pts[i];
        const QPointF& b = pts[(i + 1) % m];
        const QPointF d = b - a;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1.0) continue;
        // Outward normal for clockwise screen-space polygon (x right, y down) is (+dy, -dx) / len
        const QPointF outNormal(d.y() / len, -d.x() / len);
        const QPointF mid = (a + b) * 0.5;
        const double bulge = len * 0.55;
        const QPointF c1 = a + d * 0.25 + outNormal * bulge;
        const QPointF c2 = a + d * 0.75 + outNormal * bulge;
        path.cubicTo(c1, c2, b);
    }
    path.closeSubpath();
    p.drawPath(path);
}

// Draws authentic ICAO turbulence chevron (^ moderate, ^^ severe) or icing trident symbol.
void drawIcaoHazardSymbol(QPainter& p, const QRectF& box, SignificantArea::Kind kind, bool severe) {
    p.save();
    p.setBrush(Qt::NoBrush);
    const double cx = box.center().x(), cy = box.center().y();
    const double rx = box.width() * 0.42, ry = box.height() * 0.34;
    if (kind == SignificantArea::Kind::Turbulence) {
        p.setPen(QPen(Qt::black, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        // Classic WMO/ICAO turbulence caret with horizontal base wings
        auto drawCaret = [&](double offsetY) {
            p.drawPolyline(QPolygonF({{cx - rx, cy + ry + offsetY},
                                      {cx - rx * 0.45, cy + ry + offsetY},
                                      {cx, cy - ry + offsetY},
                                      {cx + rx * 0.45, cy + ry + offsetY},
                                      {cx + rx, cy + ry + offsetY}}));
        };
        drawCaret(severe ? 1.5 : 0.0);
        if (severe) drawCaret(-3.2);
    } else if (kind == SignificantArea::Kind::Icing) {
        p.setPen(QPen(QColor(29, 111, 165), 1.3, Qt::SolidLine, Qt::RoundCap));
        // Classic ICAO icing trident-bowl symbol
        p.drawArc(QRectF(cx - rx * 0.7, cy - ry * 0.7, rx * 1.4, ry * 1.5), 180 * 16, 180 * 16);
        p.drawLine(QPointF(cx, cy - ry * 0.9), QPointF(cx, cy + ry * 0.8));
        p.drawLine(QPointF(cx - rx * 0.45, cy + ry * 0.8), QPointF(cx + rx * 0.45, cy + ry * 0.8));
    }
    p.restore();
}

void drawChartWindBarb(QPainter& p, const QPointF& center, double windDirDeg, double windSpeedKts, double shaftLen = 19.0) {
    if (!std::isfinite(windDirDeg) || !std::isfinite(windSpeedKts)) return;
    p.save();
    p.setPen(QPen(Qt::black, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (windSpeedKts < 2.5) {
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(center, 2.5, 2.5);
        p.restore();
        return;
    }

    p.translate(center);
    p.rotate(windDirDeg);
    p.drawLine(QPointF(0, 0), QPointF(0, -shaftLen));

    int rem = static_cast<int>(std::lround(windSpeedKts / 5.0)) * 5;
    double y = -shaftLen;
    p.setBrush(Qt::black);
    while (rem >= 50) {
        p.drawPolygon(QPolygonF({{0, y}, {6.8, y + 2.0}, {0, y + 4.2}}));
        y += 5.2;
        rem -= 50;
    }
    while (rem >= 10) {
        p.drawLine(QPointF(0, y), QPointF(6.5, y - 2.2));
        y += 3.2;
        rem -= 10;
    }
    if (rem >= 5) {
        if (std::abs(y + shaftLen) < 0.5) y += 3.0;
        p.drawLine(QPointF(0, y), QPointF(3.6, y - 1.2));
    }
    p.restore();
}

// Without the small areas away from the route: a chart of an ocean has hundreds of them. Storms always stay.
QList<QPolygonF> withoutClutter(QList<QPolygonF> loops, const WeatherChartView& view, const MapProjection& proj) {
    constexpr double kSmallPx = 36.0;
    QList<QPointF> route;
    for (const RouteSample& s : sampleRoute(view.route, 10.0, 600)) route << proj.toScreen(s.latitude, s.longitude);
    loops.removeIf([&](const QPolygonF& loop) {
        const QRectF box = loop.boundingRect();
        if (std::max(box.width(), box.height()) >= kSmallPx) return false;
        const QRectF near = box.adjusted(-4, -4, 4, 4);
        return std::none_of(route.cbegin(), route.cend(), [&near](const QPointF& at) { return near.contains(at); });
    });
    return loops;
}

// Where to label an area: its middle, or the middle of the part on the map when it goes on beyond the edge.
std::optional<QPointF> visiblePlace(const SignificantWeather& wx, const SignificantArea& a, const MapProjection& proj) {
    const QRectF inside = proj.plot.adjusted(34, 24, -12, -12);
    const QPointF middle = proj.toScreenUnwrapped(a.latitude, a.longitude);
    if (inside.contains(middle)) return middle;

    const quint8 flag = a.kind == SignificantArea::Kind::Storm ? SignificantWeather::Storm
                      : a.kind == SignificantArea::Kind::Turbulence ? SignificantWeather::Turbulence : SignificantWeather::Icing;
    const auto screen = [&](qsizetype i) {
        return proj.toScreenUnwrapped(wx.north - static_cast<double>(i / wx.columns) * wx.stepDeg,
                                      wx.west + static_cast<double>(i % wx.columns) * wx.stepDeg);
    };
    const int row = static_cast<int>(std::lround((wx.north - a.latitude) / wx.stepDeg));
    const int column = static_cast<int>(std::lround((a.longitude - wx.west) / wx.stepDeg));
    if (row < 0 || column < 0 || row >= wx.rows || column >= wx.columns) return std::nullopt;

    // The cells of this area, from its middle outwards
    QList<qsizetype> members{static_cast<qsizetype>(row) * wx.columns + column};
    if (!(wx.cells[members.first()] & flag)) return std::nullopt;
    std::vector<bool> seen(static_cast<std::size_t>(wx.cells.size()), false);
    seen[static_cast<std::size_t>(members.first())] = true;
    QList<QPointF> visible;
    QPointF sum;
    for (qsizetype n = 0; n < members.size(); ++n) {
        const qsizetype i = members[n], c = i % wx.columns;
        if (const QPointF at = screen(i); inside.contains(at)) {
            visible << at;
            sum += at;
        }
        const auto visit = [&](bool exists, qsizetype j) {
            if (!exists || seen[static_cast<std::size_t>(j)] || !(wx.cells[j] & flag)) return;
            seen[static_cast<std::size_t>(j)] = true;
            members << j;
        };
        visit(i >= wx.columns, i - wx.columns);
        visit(i + wx.columns < wx.cells.size(), i + wx.columns);
        visit(c > 0, i - 1);
        visit(c + 1 < wx.columns, i + 1);
    }
    if (visible.isEmpty()) return std::nullopt;
    const QPointF center = sum / static_cast<double>(visible.size());
    return *std::min_element(visible.cbegin(), visible.cend(), [&center](const QPointF& x, const QPointF& y) {
        return std::hypot(x.x() - center.x(), x.y() - center.y()) < std::hypot(y.x() - center.x(), y.y() - center.y());
    });
}

QString flDigits(int ft) {
    if (ft <= 0) return "XXX";
    return QString("%1").arg(std::max(1, static_cast<int>(std::lround(ft / 100.0))), 3, 10, QChar('0'));
}

QString cbFrequencyWord(double coverPct) {
    if (coverPct >= 50.0) return "FRQ";
    if (coverPct >= 25.0) return "OCNL";
    return "ISOL";
}

} // namespace

ChartArea chartAreaWithMargins(const ChartArea& area) {
    if (area.east <= area.west || area.north <= area.south) return area;
    constexpr double kWidest = 3.2, kNarrowest = 1.0; // shapes of a chart on a screen or on paper
    const double x0L = unwrappedLonToX0(area.west), x0R = unwrappedLonToX0(area.east);
    const double y0T = latToY0(area.north), y0B = latToY0(area.south);
    const double padX = std::max(0.0, ((y0B - y0T) * kWidest - (x0R - x0L)) * 0.5);
    const double padY = std::max(0.0, ((x0R - x0L) / kNarrowest - (y0B - y0T)) * 0.5);
    ChartArea out;
    out.west = x0ToUnwrappedLon(x0L - padX);
    out.east = x0ToUnwrappedLon(x0R + padX);
    out.north = std::min(kMaxLatDeg, y0ToLat(std::max(0.5, y0T - padY)));
    out.south = std::max(-kMaxLatDeg, y0ToLat(std::min(255.5, y0B + padY)));
    return out;
}

ChartArea chartAreaForRoute(const QList<RouteNode>& route, const Airport* alternate, double aspectRatio) {
    ChartArea out;
    if (route.isEmpty()) return out;

    double minLat = 90.0, maxLat = -90.0;
    double minLon = 1e9, maxLon = -1e9;
    double prevLon = route.first().longitude;

    auto include = [&](double lat, double lon) {
        const double unwrapped = prevLon + geo::angleDiffDeg(lon, prevLon);
        prevLon = unwrapped;
        minLat = std::min(minLat, std::clamp(lat, -kMaxLatDeg, kMaxLatDeg));
        maxLat = std::max(maxLat, std::clamp(lat, -kMaxLatDeg, kMaxLatDeg));
        minLon = std::min(minLon, unwrapped);
        maxLon = std::max(maxLon, unwrapped);
    };

    for (int i = 0; i < route.size(); ++i) {
        include(route[i].latitude, route[i].longitude);
        if (i + 1 < route.size()) {
            for (const double frac : {0.25, 0.5, 0.75}) {
                double lat = 0.0, lon = 0.0;
                geo::greatCirclePoint(route[i].latitude, route[i].longitude,
                                      route[i + 1].latitude, route[i + 1].longitude, frac, lat, lon);
                include(lat, lon);
            }
        }
    }
    if (alternate) include(alternate->latitude, alternate->longitude);

    const double latSpan = std::max(kMinLatSpanDeg, maxLat - minLat);
    const double lonSpan = std::max(kMinLatSpanDeg, maxLon - minLon);
    const double latPad = std::max(1.5, latSpan * 0.30);
    const double lonPad = std::max(2.0, lonSpan * 0.30);

    double south = std::max(-kMaxLatDeg, minLat - latPad);
    double north = std::min(kMaxLatDeg, maxLat + latPad);
    double west = minLon - lonPad;
    double east = maxLon + lonPad;

    const double aspect = std::clamp(aspectRatio, 0.5, 3.0);
    const double x0L = unwrappedLonToX0(west), x0R = unwrappedLonToX0(east);
    const double y0T = latToY0(north), y0B = latToY0(south);
    const double dx = std::max(0.5, x0R - x0L);
    const double dy = std::max(0.5, y0B - y0T);
    if (dx / dy < aspect) {
        const double pad = (dy * aspect - dx) * 0.5;
        west = x0ToUnwrappedLon(x0L - pad);
        east = x0ToUnwrappedLon(x0R + pad);
    } else if (dx / dy > aspect) {
        const double pad = (dx / aspect - dy) * 0.5;
        north = std::min(kMaxLatDeg, y0ToLat(std::max(0.5, y0T - pad)));
        south = std::max(-kMaxLatDeg, y0ToLat(std::min(255.5, y0B + pad)));
    }

    if (east - west > 350.0) {
        const double mid = 0.5 * (west + east);
        west = mid - 175.0;
        east = mid + 175.0;
    }

    out.north = north;
    out.south = south;
    out.west = west;
    out.east = east;
    return out;
}

QList<int> uadLevelsAroundCruise(int cruiseFt) {
    const int maxLevel = static_cast<int>(weatherLayerInfo(WeatherLayer::Wind).levels.size()) - 1;
    const int mid = cruiseFt > 0 ? nearestAltitudeLevel(cruiseFt) : weatherLayerInfo(WeatherLayer::Wind).defaultLevel;
    QList<int> out;
    for (int l : {mid - 1, mid, mid + 1}) {
        if (l >= 1 && l <= maxLevel && !out.contains(l)) out << l;
    }
    return out;
}

// ---- Route Chart --------------------------------------------------------------

void paintRouteChart(QPainter& p, const QRectF& area, const WeatherChartView& view) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(area, Qt::white);

    const ChartFrame frame = buildChartFrame(area, false);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    if (!proj.isValid()) {
        p.restore();
        return;
    }

    paintChartVectorBasemap(p, proj);
    paintChartGraticule(p, proj);
    QList<QRectF> taken;
    paintChartRoute(p, proj, view, taken);
    drawChartFooterChrome(p, frame, view);
    p.restore();
}

// ---- SIGWX Chart --------------------------------------------------------------

void paintSignificantWeatherChart(QPainter& p, const QRectF& area, const SignificantWeather& wx, const WeatherChartView& view) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(area, Qt::white);

    const ChartFrame frame = buildChartFrame(area, true);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    if (!proj.isValid()) {
        p.restore();
        return;
    }

    paintChartVectorBasemap(p, proj);
    paintChartGraticule(p, proj);

    QList<SignificantArea> numberedLegend;

    if (wx.hasForecast()) {
        p.save();
        p.setClipRect(proj.plot);

        // 1. Icing areas: clean dashed steel-blue contours
        const QList<QPolygonF> icingLoops = withoutClutter(extractSmoothContours(wx, SignificantWeather::Icing, proj), view, proj);
        QPen icingPen(QColor(29, 111, 165), 1.3);
        icingPen.setDashPattern({5.0, 4.0});
        p.setPen(icingPen);
        p.setBrush(QColor(56, 189, 248, 22));
        for (const QPolygonF& loop : icingLoops) p.drawPolygon(loop);

        // 2. Turbulence (CAT) areas: bold dashed black contours
        const QList<QPolygonF> turbLoops = withoutClutter(extractSmoothContours(wx, SignificantWeather::Turbulence, proj), view, proj);
        QPen catPen(Qt::black, 1.5);
        catPen.setDashPattern({6.0, 4.5});
        p.setPen(catPen);
        p.setBrush(Qt::NoBrush);
        for (const QPolygonF& loop : turbLoops) p.drawPolygon(loop);

        // 3. Storm clouds (CB): iconic solid black scalloped cloud-puff boundaries
        const QList<QPolygonF> stormLoops = extractSmoothContours(wx, SignificantWeather::Storm, proj);
        p.setPen(QPen(Qt::black, 1.25));
        p.setBrush(QColor(255, 255, 255, 45));
        for (const QPolygonF& loop : stormLoops) drawScallopedLoop(p, loop, 13.0);

        p.restore();
    }

    QList<QRectF> taken;
    paintChartRoute(p, proj, view, taken);

    // Place SIGWX callout boxes (CB white boxes with arrows, and numbered [1]/[2] squares for CAT & Icing)
    if (wx.hasForecast()) {
        p.save();
        p.setClipRect(proj.plot);
        const QFont cbFont = chartSans(7.5, false);
        const QFont numFont = chartSans(8.5, true);
        const QFontMetricsF cfm(cbFont);

        int cbPlaced = 0;
        for (const SignificantArea& a : wx.areas) {
            const std::optional<QPointF> place = visiblePlace(wx, a, proj);
            if (!place) continue;
            const QPointF anchor = *place;

            if (a.kind == SignificantArea::Kind::Storm) {
                if (cbPlaced >= 6 && !a.onRoute) continue;
                const QStringList lines = {cbFrequencyWord(a.value), "CB", flDigits(a.topFt), flDigits(a.baseFt)};
                double w = 0.0;
                for (const QString& l : lines) w = std::max(w, cfm.horizontalAdvance(l));
                const double boxW = w + 8.0;
                const double boxH = lines.size() * (cfm.height() - 0.5) + 5.0;

                std::optional<QRectF> chosen;
                for (const QPointF& off : {QPointF(-boxW * 0.5, -boxH * 0.5),
                                           QPointF(16, -boxH * 0.5), QPointF(-16 - boxW, -boxH * 0.5),
                                           QPointF(-boxW * 0.5, -16 - boxH), QPointF(-boxW * 0.5, 16)}) {
                    const QRectF cand(anchor + off, QSizeF(boxW, boxH));
                    if (!proj.plot.adjusted(6, 22, -6, -6).contains(cand)) continue;
                    if (std::none_of(taken.cbegin(), taken.cend(), [&](const QRectF& r) { return r.intersects(cand); })) {
                        chosen = cand;
                        break;
                    }
                }
                if (!chosen) continue;
                taken << *chosen;
                ++cbPlaced;

                if (!chosen->contains(anchor)) {
                    p.setPen(QPen(Qt::black, 1.0));
                    p.drawLine(chosen->center(), anchor);
                    // Small arrow head at anchor
                    const QPointF d = anchor - chosen->center();
                    const double len = std::hypot(d.x(), d.y());
                    if (len > 4.0) {
                        const QPointF u = d / len, side(-u.y(), u.x());
                        p.drawLine(anchor, anchor - u * 5.0 + side * 2.8);
                        p.drawLine(anchor, anchor - u * 5.0 - side * 2.8);
                    }
                }
                p.setPen(QPen(Qt::black, 0.9));
                p.setBrush(Qt::white);
                p.drawRect(*chosen);
                p.setFont(cbFont);
                double y = chosen->top() + 2.5;
                for (const QString& l : lines) {
                    p.drawText(QRectF(chosen->left(), y, boxW, cfm.height()), Qt::AlignCenter, l);
                    y += cfm.height() - 0.5;
                }
            } else {
                // Turbulence & Icing: numbered white square [1], [2]... referenced in the bottom footer strip
                if (numberedLegend.size() >= 6) continue;
                const QRectF sq(anchor.x() - 9.0, anchor.y() - 9.0, 18.0, 18.0);
                if (std::any_of(taken.cbegin(), taken.cend(), [&](const QRectF& r) { return r.intersects(sq); })) continue;
                taken << sq;
                numberedLegend << a;
                const int num = numberedLegend.size();
                const QColor boxPen = a.kind == SignificantArea::Kind::Icing ? QColor(29, 111, 165) : Qt::black;
                p.setPen(QPen(boxPen, 1.1));
                p.setBrush(Qt::white);
                p.drawRect(sq);
                p.setFont(numFont);
                p.setPen(boxPen);
                p.drawText(sq, Qt::AlignCenter, QString::number(num));
            }
        }
        p.restore();
    } else {
        p.setFont(chartFont(9.5, true));
        p.setPen(Qt::black);
        p.drawText(proj.plot, Qt::AlignCenter, "No X-Plane forecast files for significant weather.");
    }

    drawChartFooterChrome(p, frame, view, wx.hasForecast() && !wx.missing.isEmpty() ? "NO FILES FOR " + wx.missing.join(", ").toUpper() : QString());

    // Row 1 footer: SIG WX title + valid time + numbered ICAO symbols & top/base flight levels
    p.save();
    p.setFont(chartFont(8.5));
    p.setPen(Qt::black);
    const QString left1 = QString("  SIG WX  CRZ %1  X-PLANE").arg(view.cruiseAltitudeFt > 0 ? formatLevel(view.cruiseAltitudeFt) : "ALL");
    const QString left2 = "  " + formatValidStamp(view.validUtc);
    p.drawText(QRectF(frame.infoBar.left(), frame.infoBar.top() + 1, 240, 13), Qt::AlignLeft | Qt::AlignVCenter, left1);
    p.drawText(QRectF(frame.infoBar.left(), frame.infoBar.top() + 13, 240, 13), Qt::AlignLeft | Qt::AlignVCenter, left2);

    double lx = frame.infoBar.left() + 248.0;
    const QFont flFont = chartSans(7.5, false);
    for (int i = 0; i < numberedLegend.size(); ++i) {
        if (lx + 76 > frame.infoBar.right() - 6) break;
        const SignificantArea& a = numberedLegend[i];
        const QColor penCol = a.kind == SignificantArea::Kind::Icing ? QColor(29, 111, 165) : Qt::black;
        const QRectF numSq(lx, frame.infoBar.top() + 5.0, 16.0, 17.0);
        p.setPen(QPen(penCol, 0.9));
        p.setBrush(Qt::white);
        p.drawRect(numSq);
        p.setFont(chartSans(8.0, true));
        p.setPen(penCol);
        p.drawText(numSq, Qt::AlignCenter, QString::number(i + 1));

        drawIcaoHazardSymbol(p, QRectF(lx + 20.0, frame.infoBar.top() + 4.0, 18.0, 19.0), a.kind, a.severe);

        p.setFont(flFont);
        p.setPen(penCol);
        p.drawText(QRectF(lx + 40.0, frame.infoBar.top() + 1.0, 32.0, 13.0), Qt::AlignLeft | Qt::AlignVCenter, flDigits(a.topFt));
        p.drawText(QRectF(lx + 40.0, frame.infoBar.top() + 13.0, 32.0, 13.0), Qt::AlignLeft | Qt::AlignVCenter, flDigits(a.baseFt));
        lx += 78.0;
    }
    p.restore();
    p.restore();
}

// ---- UAD Wind & Temperature Chart -----------------------------------------

void paintWindTempChart(QPainter& p, const QRectF& area, const WeatherField* wind, const WeatherField* temp,
                        int altitudeFt, const WeatherChartView& view) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(area, Qt::white);

    const ChartFrame frame = buildChartFrame(area, true);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    if (!proj.isValid()) {
        p.restore();
        return;
    }

    paintChartVectorBasemap(p, proj);
    paintChartGraticule(p, proj);

    const bool hasWind = wind && wind->windEast.isValid() && wind->windNorth.isValid();
    const bool hasTemp = temp && temp->values.isValid();

    if (hasWind || hasTemp) {
        p.save();
        p.setClipRect(proj.plot);
        const QFont tempFont = chartSans(7.2, false);
        p.setFont(tempFont);
        const QFontMetricsF tfm(tempFont);

        // Dense clean barb grid (~52 px spacing, pure monochrome black — zero rainbow clutter)
        constexpr double kSpacing = 54.0;
        const int cols = std::max(3, static_cast<int>(proj.plot.width() / kSpacing));
        const int rows = std::max(3, static_cast<int>(proj.plot.height() / kSpacing));
        const double stepX = proj.plot.width() / cols;
        const double stepY = proj.plot.height() / rows;

        for (int r = 0; r < rows; ++r) {
            const double py = proj.plot.top() + (r + 0.5) * stepY;
            if (py < proj.plot.top() + 22.0) continue; // keep top degree pills clean
            for (int c = 0; c < cols; ++c) {
                const double px = proj.plot.left() + (c + 0.5) * stepX;
                if (px < proj.plot.left() + 34.0) continue; // keep left degree pills clean
                double lat = 0.0, lon = 0.0;
                if (!proj.toLatLon(QPointF(px, py), lat, lon)) continue;
                const double normLon = mercator::normalizeLon(lon);

                if (hasWind) {
                    const auto wr = wind->windEast.row(lat);
                    const auto wc = wind->windEast.column(normLon);
                    const double east = wind->windEast.at(wr, wc);
                    const double north = wind->windNorth.at(wr, wc);
                    if (std::isfinite(east) && std::isfinite(north)) {
                        const double spd = std::hypot(east, north);
                        const double dir = geo::normalizeDeg(geo::toDeg(std::atan2(-east, -north)));
                        drawChartWindBarb(p, QPointF(px, py), dir, spd, 17.5);
                    }
                }
                if (hasTemp) {
                    const auto tr = temp->values.row(lat);
                    const auto tc = temp->values.column(normLon);
                    const float tC = temp->values.at(tr, tc);
                    if (std::isfinite(tC)) {
                        const int deg = static_cast<int>(std::lround(tC));
                        const QString txt = QString::number(deg);
                        p.setPen(Qt::black);
                        p.drawText(QRectF(px + 4.0, py - tfm.height() * 0.5, 24.0, tfm.height()),
                                   Qt::AlignLeft | Qt::AlignVCenter, txt);
                    }
                }
            }
        }
        p.restore();
    } else {
        p.setFont(chartFont(9.5, true));
        p.setPen(Qt::black);
        p.drawText(proj.plot, Qt::AlignCenter, "No X-Plane wind or temperature files for this level.");
    }

    QList<QRectF> taken;
    paintChartRoute(p, proj, view, taken);
    drawChartFooterChrome(p, frame, view);

    // Row 1 footer: UAD   VALID ...   FL XXX
    p.save();
    p.setFont(chartFont(9.0));
    p.setPen(Qt::black);
    const QString flText = altitudeFt > 0 ? QString("FL %1").arg(flDigits(altitudeFt)) : QString("SFC");
    const QString info = QString("  WIND / TEMPERATURE      %1      %2").arg(formatValidStamp(view.validUtc), flText);
    p.drawText(frame.infoBar.adjusted(6, 0, -6, 0), Qt::AlignLeft | Qt::AlignVCenter, info);
    p.restore();
    p.restore();
}

// ---- Vertical Profile Chart ---------------------------------------------------

void paintVerticalProfileChart(QPainter& p, const QRectF& area, const RouteCrossSection& s,
                               const RouteProfileView& profile, const WeatherChartView& view, bool showWeatherOverlay) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(area, Qt::white);

    const ChartFrame frame = buildChartFrame(area, true);
    const QRectF plot = frame.plot.adjusted(44, 20, -44, -10);
    if (plot.width() <= 40.0 || plot.height() <= 40.0) {
        p.restore();
        return;
    }

    constexpr double kMaxFt = 48000.0;
    const double totalNm = std::max(1.0, s.isValid() ? s.totalNm() : (view.route.size() >= 2 ? view.route.last().cumulativeNm : 1.0));
    auto xOfNm = [&](double nm) { return plot.left() + std::clamp(nm / totalNm, 0.0, 1.0) * plot.width(); };
    auto yOfFt = [&](double ft) { return plot.bottom() - std::clamp(ft / kMaxFt, 0.0, 1.0) * plot.height(); };

    // Alternating subtle light-gray horizontal FL bands (Page 19 style)
    p.fillRect(plot, QColor(246, 247, 249));
    for (int fl = 0; fl < 450; fl += 50) {
        if ((fl / 50) % 2 == 0) {
            const double yTop = yOfFt((fl + 50) * 100.0);
            const double yBot = yOfFt(fl * 100.0);
            p.fillRect(QRectF(plot.left(), yTop, plot.width(), yBot - yTop), QColor(235, 237, 240));
        }
    }

    // Optional subtle X-Plane cloud / icing / storm / turbulence weather overlay behind wind barbs
    if (showWeatherOverlay && s.isValid()) {
        p.save();
        p.setClipRect(plot);
        p.setRenderHint(QPainter::Antialiasing, false);
        const auto strip = [&](qsizetype i) -> QPair<double, double> {
            const double here = s.points[i].nm;
            return {i > 0 ? (here + s.points[i - 1].nm) * 0.5 : here,
                    i + 1 < s.points.size() ? (here + s.points[i + 1].nm) * 0.5 : here};
        };
        for (qsizetype i = 0; i < s.points.size(); ++i) {
            const auto [from, to] = strip(i);
            for (const QList<CloudSpan>* layer : {&s.lowCloud, &s.midCloud, &s.highCloud}) {
                if (i >= layer->size()) continue;
                const CloudSpan& c = (*layer)[i];
                if (c.coverPct < 20.0f) continue;
                const int alpha = std::clamp(18 + static_cast<int>(c.coverPct * 0.45f), 18, 68);
                p.fillRect(QRectF(QPointF(xOfNm(from), yOfFt(c.topFt)), QPointF(xOfNm(to) + 0.5, yOfFt(c.baseFt))),
                           QColor(148, 163, 184, alpha));
            }
            if (i < s.storms.size() && s.storms[i].coverPct >= kStormCoverPct) {
                const CloudSpan& c = s.storms[i];
                p.fillRect(QRectF(QPointF(xOfNm(from), yOfFt(c.topFt)), QPointF(xOfNm(to) + 0.5, yOfFt(c.baseFt))),
                           QBrush(QColor(190, 24, 93, 110), Qt::DiagCrossPattern));
            }
        }
        if (s.turbulenceEdr.size() == s.altitudesFt.size() * s.points.size()) {
            for (qsizetype a = 0; a < s.altitudesFt.size(); ++a) {
                const double ft = s.altitudesFt[a];
                const double low = a > 0 ? (ft + s.altitudesFt[a - 1]) * 0.5 : ft;
                const double high = a + 1 < s.altitudesFt.size() ? (ft + s.altitudesFt[a + 1]) * 0.5 : ft + 1000.0;
                for (qsizetype i = 0; i < s.points.size(); ++i) {
                    const float edr = s.turbulenceEdr[s.index(a, i)];
                    if (!(edr >= kModerateEdr)) continue;
                    const auto [from, to] = strip(i);
                    p.fillRect(QRectF(QPointF(xOfNm(from), yOfFt(high)), QPointF(xOfNm(to) + 0.5, yOfFt(low))),
                               QBrush(edr >= kSevereEdr ? QColor(220, 38, 38, 115) : QColor(234, 88, 12, 95), Qt::BDiagPattern));
                }
            }
        }
        p.restore();
    }

    // Axis headers ("Flightlevel" top-left, "hPa" top-right) + ticks
    p.setFont(chartSans(8.0, true));
    p.setPen(Qt::black);
    p.drawText(QRectF(frame.plot.left() + 4, frame.plot.top() + 2, 74, 15), Qt::AlignLeft | Qt::AlignVCenter, "Flightlevel");
    p.drawText(QRectF(frame.plot.right() - 44, frame.plot.top() + 2, 38, 15), Qt::AlignRight | Qt::AlignVCenter, "hPa");

    const QFont axisFont = chartSans(7.5);
    p.setFont(axisFont);
    for (int fl = 0; fl <= 450; fl += 50) {
        const double y = yOfFt(fl * 100.0);
        p.setPen(QPen(Qt::black, 0.7));
        p.drawLine(QPointF(frame.plot.left(), y), QPointF(frame.plot.left() + 5, y));
        p.drawText(QRectF(frame.plot.left() + 7, y - 6, 32, 12), Qt::AlignLeft | Qt::AlignVCenter, QString::number(fl));
    }

    // Standard aviation pressure levels along the right Y-axis
    static constexpr int kHpaMarks[] = {850, 750, 700, 600, 500, 450, 400, 350, 300, 275, 250, 225, 200, 175, 150};
    double lastHpaY = 1e9;
    for (int hpa : kHpaMarks) {
        const double y = yOfFt(isaPressureAltitudeFt(hpa * 100.0));
        if (y < plot.top() + 4 || y > plot.bottom() - 4 || lastHpaY - y < 13.0) continue;
        lastHpaY = y;
        p.setPen(QPen(Qt::black, 0.7));
        p.drawLine(QPointF(frame.plot.right() - 5, y), QPointF(frame.plot.right(), y));
        p.drawText(QRectF(frame.plot.right() - 40, y - 6, 33, 12), Qt::AlignRight | Qt::AlignVCenter, QString::number(hpa));
    }

    // Wind barbs & temperatures arranged in crisp vertical columns across flight levels
    if (s.isValid()) {
        p.save();
        p.setClipRect(plot);
        const bool hasBarbs = s.windDirDeg.size() == s.altitudesFt.size() * s.points.size() &&
                              s.windSpeedKts.size() == s.altitudesFt.size() * s.points.size();
        const int colCount = std::clamp(static_cast<int>(plot.width() / 135.0), 3, 7);
        const QFont tFont = chartSans(7.2);
        p.setFont(tFont);

        double lastY = 1e9;
        for (qsizetype a = 0; a < s.altitudesFt.size(); ++a) {
            const int alt = s.altitudesFt[a];
            if (alt < 2000 || alt > 46000) continue;
            const double y = yOfFt(alt);
            if (lastY - y < 23.0) continue;
            lastY = y;

            for (int c = 0; c < colCount; ++c) {
                const qsizetype pi = static_cast<qsizetype>((c + 0.5) / colCount * (s.points.size() - 1));
                const double x = xOfNm(s.points[pi].nm);
                if (hasBarbs) {
                    const float dir = s.windDirDeg[s.index(a, pi)];
                    const float spd = s.windSpeedKts[s.index(a, pi)];
                    if (std::isfinite(dir) && std::isfinite(spd)) {
                        drawChartWindBarb(p, QPointF(x, y), dir, spd, 15.0);
                    }
                }
                if (s.tempC.size() == s.altitudesFt.size() * s.points.size()) {
                    const float tC = s.tempC[s.index(a, pi)];
                    if (std::isfinite(tC)) {
                        p.setPen(Qt::black);
                        p.drawText(QRectF(x - 24.0, y - 10.0, 22.0, 12.0), Qt::AlignRight | Qt::AlignVCenter,
                                   QString::number(static_cast<int>(std::lround(tC))));
                    }
                }
            }
        }
        p.restore();
    } else {
        p.setFont(chartFont(9.5, true));
        p.setPen(Qt::black);
        p.drawText(plot, Qt::AlignCenter, "No X-Plane forecast files for this route.");
    }

    // Red climb / cruise / descent profile line + yellow waypoint squares + light-blue boxed labels
    const int cruiseFt = profile.cruiseAltitudeFt > 0 ? profile.cruiseAltitudeFt : view.cruiseAltitudeFt;
    if (cruiseFt > 0) {
        double climbNm = profile.climbNm > 0 ? profile.climbNm : cruiseFt / 350.0;
        double descentNm = profile.descentNm > 0 ? profile.descentNm : cruiseFt / 320.0;
        double peakFt = cruiseFt;
        if (climbNm + descentNm > totalNm) {
            const double share = totalNm / std::max(1.0, climbNm + descentNm);
            climbNm *= share;
            descentNm *= share;
            peakFt = std::max<double>(std::max(view.departureElevFt, view.arrivalElevFt), cruiseFt * share);
        }

        auto profileAltAt = [&](double nm) {
            if (nm <= climbNm && climbNm > 0.0) {
                return view.departureElevFt + (peakFt - view.departureElevFt) * (nm / climbNm);
            }
            if (nm >= totalNm - descentNm && descentNm > 0.0) {
                return view.arrivalElevFt + (peakFt - view.arrivalElevFt) * ((totalNm - nm) / descentNm);
            }
            return peakFt;
        };

        const QPolygonF path({
            {xOfNm(0.0), yOfFt(view.departureElevFt)},
            {xOfNm(climbNm), yOfFt(peakFt)},
            {xOfNm(totalNm - descentNm), yOfFt(peakFt)},
            {xOfNm(totalNm), yOfFt(view.arrivalElevFt)},
        });
        p.setPen(QPen(kProfileRed, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(path);

        // Waypoint markers & light-blue labels along the red profile
        struct ProfileMark {
            double nm;
            QString label;
        };
        QList<ProfileMark> marks;
        marks << ProfileMark{0.0, profile.departure.isEmpty() ? view.departureIcao : profile.departure};
        if (climbNm > 5.0 && climbNm < totalNm - descentNm) marks << ProfileMark{climbNm, "T O C"};
        for (int i = 1; i + 1 < view.route.size(); ++i) {
            marks << ProfileMark{view.route[i].cumulativeNm, view.route[i].ident};
        }
        if (descentNm > 5.0 && totalNm - descentNm > climbNm) marks << ProfileMark{totalNm - descentNm, "T O D"};
        marks << ProfileMark{totalNm, profile.arrival.isEmpty() ? view.arrivalIcao : profile.arrival};

        const QFont wpFont = chartSans(7.5);
        const QFontMetricsF fm(wpFont);
        p.setFont(wpFont);
        QList<QRectF> taken;

        for (const ProfileMark& m : marks) {
            if (m.label.isEmpty()) continue;
            const QPointF pt(xOfNm(m.nm), yOfFt(profileAltAt(m.nm)));
            p.setPen(QPen(Qt::black, 0.8));
            p.setBrush(kAlternateYellow);
            p.drawRect(QRectF(pt.x() - 2.5, pt.y() - 2.5, 5.0, 5.0));

            const double w = fm.horizontalAdvance(m.label) + 7.0;
            const double h = fm.height() + 2.0;
            std::optional<QRectF> box;
            for (const QPointF& off : {QPointF(-w * 0.5, -h - 6.0), QPointF(-w * 0.5, 6.0),
                                       QPointF(6.0, -h * 0.5), QPointF(-w - 6.0, -h * 0.5)}) {
                QRectF cand(pt + off, QSizeF(w, h));
                cand.moveLeft(std::clamp(cand.left(), plot.left() + 2.0, plot.right() - w - 2.0));
                cand.moveTop(std::clamp(cand.top(), plot.top() + 2.0, plot.bottom() - h - 2.0));
                if (std::none_of(taken.cbegin(), taken.cend(), [&](const QRectF& r) { return r.intersects(cand); })) {
                    box = cand;
                    break;
                }
            }
            if (!box) continue;
            taken << *box;
            p.setPen(QPen(Qt::black, 0.8));
            p.setBrush(kAirportBlue);
            p.drawRect(*box);
            p.drawText(*box, Qt::AlignCenter, m.label);
        }

        // Live aircraft position along vertical profile
        if (profile.aircraftNm) {
            const QPointF ac(xOfNm(*profile.aircraftNm), yOfFt(profile.aircraftFt));
            p.setPen(QPen(Qt::black, 1.2));
            p.setBrush(kAlternateYellow);
            p.drawPolygon(QPolygonF({ac + QPointF(8, 0), ac + QPointF(-6, -5), ac + QPointF(-3.5, 0), ac + QPointF(-6, 5)}));
        }
    }

    drawChartFooterChrome(p, frame, view);
    p.save();
    p.setFont(chartFont(9.0));
    p.setPen(Qt::black);
    p.drawText(frame.infoBar.adjusted(6, 0, -6, 0), Qt::AlignLeft | Qt::AlignVCenter,
               QString("  Profile      %1").arg(formatValidStamp(s.validUtc.isValid() ? s.validUtc : view.validUtc)));
    p.restore();
    p.restore();
}

// ---- Tooltips -------------------------------------------------------------------------------

QString describeRouteChart(const QPointF& at, const QRectF& area, const WeatherChartView& view) {
    const ChartFrame frame = buildChartFrame(area, false);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    double lat = 0.0, lon = 0.0;
    if (!proj.isValid() || !proj.toLatLon(at, lat, lon)) return {};
    const double normLon = mercator::normalizeLon(lon);
    return QString("%1%2  %3%4")
        .arg(std::abs(lat), 0, 'f', 2).arg(lat >= 0 ? "N" : "S")
        .arg(std::abs(normLon), 0, 'f', 2).arg(normLon >= 0 ? "E" : "W");
}

QString describeSignificantWeatherChart(const QPointF& at, const QRectF& area, const SignificantWeather& wx,
                                        const WeatherChartView& view) {
    const ChartFrame frame = buildChartFrame(area, true);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    double lat = 0.0, lon = 0.0;
    if (!proj.isValid() || !proj.toLatLon(at, lat, lon)) return {};

    const double normLon = mercator::normalizeLon(lon);
    QStringList lines{QString("%1%2  %3%4")
                          .arg(std::abs(lat), 0, 'f', 2).arg(lat >= 0 ? "N" : "S")
                          .arg(std::abs(normLon), 0, 'f', 2).arg(normLon >= 0 ? "E" : "W")};
    if (!wx.hasForecast()) return lines.join("\n");

    const int r = static_cast<int>(std::lround((wx.north - lat) / wx.stepDeg));
    const int c = static_cast<int>(std::lround((lon - wx.west) / wx.stepDeg));
    if (r < 0 || c < 0 || r >= wx.rows || c >= wx.columns) return lines.join("\n");

    const quint8 flags = wx.at(r, c);
    if (!flags) {
        lines << "No significant weather";
        return lines.join("\n");
    }
    if (flags & SignificantWeather::Storm) lines << "CB storm clouds";
    if (flags & SignificantWeather::SevereTurbulence) lines << "Severe turbulence near cruise";
    else if (flags & SignificantWeather::Turbulence) lines << "Moderate turbulence near cruise";
    if (flags & SignificantWeather::Icing) lines << "Icing possible (cloud 0 to -20 °C)";
    return lines.join("\n");
}

QString describeWindTempChart(const QPointF& at, const QRectF& area, const WeatherField* wind, const WeatherField* temp,
                              int altitudeFt, const WeatherChartView& view) {
    const ChartFrame frame = buildChartFrame(area, true);
    const MapProjection proj = buildProjection(frame.plot, view.area);
    double lat = 0.0, lon = 0.0;
    if (!proj.isValid() || !proj.toLatLon(at, lat, lon)) return {};

    const double normLon = mercator::normalizeLon(lon);
    QStringList lines{QString("%1%2  %3%4")
                          .arg(std::abs(lat), 0, 'f', 2).arg(lat >= 0 ? "N" : "S")
                          .arg(std::abs(normLon), 0, 'f', 2).arg(normLon >= 0 ? "E" : "W")};

    if (wind && wind->windEast.isValid() && wind->windNorth.isValid()) {
        const auto wr = wind->windEast.row(lat);
        const auto wc = wind->windEast.column(normLon);
        const double east = wind->windEast.at(wr, wc);
        const double north = wind->windNorth.at(wr, wc);
        if (std::isfinite(east) && std::isfinite(north)) {
            const int spd = static_cast<int>(std::lround(std::hypot(east, north)));
            if (spd < 1) {
                lines << "Wind: calm";
            } else {
                const int dir = static_cast<int>(std::lround(geo::normalizeDeg(geo::toDeg(std::atan2(-east, -north))))) % 360;
                lines << QString("Wind: %1 deg / %2 kt").arg(dir == 0 ? 360 : dir, 3, 10, QChar('0')).arg(spd);
            }
        }
    }
    if (temp && temp->values.isValid()) {
        const auto tr = temp->values.row(lat);
        const auto tc = temp->values.column(normLon);
        const float tC = temp->values.at(tr, tc);
        if (std::isfinite(tC)) {
            const int deg = static_cast<int>(std::lround(tC));
            if (altitudeFt > 0) {
                const int isaDev = static_cast<int>(std::lround(tC - geo::isaTempC(altitudeFt)));
                lines << QString("Temperature: %1 °C (ISA %2%3)").arg(deg).arg(isaDev >= 0 ? "+" : "").arg(isaDev);
            } else {
                lines << QString("Temperature: %1 °C").arg(deg);
            }
        }
    }
    return lines.join("\n");
}

QString describeVerticalProfileChart(const QPointF& at, const QRectF& area, const RouteCrossSection& s) {
    if (!s.isValid()) return {};
    const ChartFrame frame = buildChartFrame(area, true);
    const QRectF plot = frame.plot.adjusted(44, 20, -44, -10);
    if (!plot.contains(at) || plot.width() <= 0 || plot.height() <= 0) return {};

    constexpr double kMaxFt = 48000.0;
    const double totalNm = std::max(1.0, s.totalNm());
    const double nm = (at.x() - plot.left()) / plot.width() * totalNm;
    const double ft = (plot.bottom() - at.y()) / plot.height() * kMaxFt;
    const auto i = static_cast<qsizetype>(std::clamp<qint64>(std::lround(nm / totalNm * (s.points.size() - 1)), 0, s.points.size() - 1));

    QStringList lines{QString("%1 NM, %2").arg(std::lround(nm)).arg(formatLevel(static_cast<int>(std::lround(ft / 100.0)) * 100))};
    if (!s.altitudesFt.isEmpty()) {
        qsizetype bestA = 0;
        for (qsizetype a = 1; a < s.altitudesFt.size(); ++a) {
            if (std::abs(s.altitudesFt[a] - ft) < std::abs(s.altitudesFt[bestA] - ft)) bestA = a;
        }
        if (s.windDirDeg.size() == s.altitudesFt.size() * s.points.size() &&
            s.windSpeedKts.size() == s.altitudesFt.size() * s.points.size()) {
            const float dir = s.windDirDeg[s.index(bestA, i)];
            const float spd = s.windSpeedKts[s.index(bestA, i)];
            if (std::isfinite(dir) && std::isfinite(spd)) {
                const int d = static_cast<int>(std::lround(dir)) % 360;
                lines << QString("Wind: %1 deg / %2 kt").arg(d == 0 ? 360 : d, 3, 10, QChar('0')).arg(std::lround(spd));
            }
        }
        if (s.tempC.size() == s.altitudesFt.size() * s.points.size()) {
            const float tC = s.tempC[s.index(bestA, i)];
            if (std::isfinite(tC)) lines << QString("Temperature: %1 °C").arg(std::lround(tC));
        }
    }
    return lines.join("\n");
}

} // namespace apron
