#include "FlightWeatherMapWidget.h"
#include "domain/AviationCalc.h"
#include "domain/Geo.h"

#include <QAction>
#include <QActionGroup>
#include <QFontMetrics>
#include <QImage>
#include <QMenu>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <span>

namespace apron {

namespace {

QColor flightCategoryColor(const QString& cat, bool lightBg) {
    const QString c = cat.trimmed().toUpper();
    if (c == "VFR")  return lightBg ? QColor("#15803d") : QColor("#22c55e");
    if (c == "MVFR") return lightBg ? QColor("#1d4ed8") : QColor("#3b82f6");
    if (c == "IFR")  return lightBg ? QColor("#b91c1c") : QColor("#ef4444");
    if (c == "LIFR") return lightBg ? QColor("#a21caf") : QColor("#e879f9");
    return lightBg ? QColor("#475569") : QColor("#94a3b8");
}

constexpr double kRadarCellDeg = 1.0 / 60.0; // X-Plane scans one cell per NM

QColor precipRadarColor(double ratio, int alpha) {
    if (ratio >= 0.80) return QColor(217, 70, 239, alpha); // Extreme: Magenta
    if (ratio >= 0.52) return QColor(239, 68, 68, alpha);  // Heavy: Red
    if (ratio >= 0.24) return QColor(234, 179, 8, alpha);  // Moderate: Amber/Yellow
    return QColor(22, 163, 74, alpha);                     // Light: WX Green
}

constexpr double kRadarReachDeg = 2.0; // the live scan covers 120 NM north, south, east and west

// Forecast rain in mm/h, as the radar ratio of the same colour. The rates are averages over 60 NM,
// so they stay well below what a single shower brings.
constexpr float kForecastRainMin = 0.2f;

double forecastRainRatio(float mmPerHour) {
    if (mmPerHour >= 25.0f) return 0.90;
    if (mmPerHour >= 8.0f) return 0.60;
    if (mmPerHour >= 2.0f) return 0.30;
    return 0.10;
}

QFont mapMonoFont(qreal pt, bool bold = false) {
    QFont f("Courier New");
    f.setPointSizeF(pt);
    f.setBold(bold);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QImage buildDarkRadarTileImage(const QImage& src) {
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int h = img.height();
    const int w = img.width();
    for (int y = 0; y < h; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb px = line[x];
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            // Detect OSM ocean/river blue vs land/roads and map into a crisp dark avionics slate palette
            const bool isWater = (b > r + 18 && b > g + 8);
            if (isWater) {
                line[x] = qRgba(7, 22, 42, 255);
            } else {
                const int lum = (r * 77 + g * 150 + b * 29) >> 8;
                const int inv = 255 - lum;
                const int dr = std::clamp(14 + (inv * 46) / 255, 10, 74);
                const int dg = std::clamp(26 + (inv * 68) / 255, 18, 105);
                const int db = std::clamp(44 + (inv * 92) / 255, 30, 145);
                line[x] = qRgba(dr, dg, db, 255);
            }
        }
    }
    return img;
}

} // namespace

FlightWeatherMapWidget::FlightWeatherMapWidget(OsmTileProvider* tileProvider, QWidget* parent)
    : QWidget(parent), m_tileProvider(tileProvider) {
    setMinimumSize(460, 360);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    if (m_tileProvider) {
        connect(m_tileProvider, &OsmTileProvider::tileReady, this,
                [this](int z, int x, int y, const QByteArray& pngBytes) {
                    QImage img;
                    if (img.loadFromData(pngBytes, "PNG")) {
                        cacheTile(z, x, y, img, m_basemapStyle == MapBasemapStyle::OsmDarkRadar);
                        update();
                    }
                });
        connect(m_tileProvider, &OsmTileProvider::retryPossible, this, qOverload<>(&QWidget::update));
    }
}

bool FlightWeatherMapWidget::isLightMapBackground() const {
    return m_basemapStyle == MapBasemapStyle::OsmStandard;
}

double FlightWeatherMapWidget::currentNmPerPixel() const {
    return mercator::nmPerPixelAtLat(m_centerLat, m_zoom);
}

void FlightWeatherMapWidget::setMissionRoute(
    const QString& missionLabel,
    const QString& aircraftLabel,
    const QList<RouteNode>& routeNodes,
    const Airport* alternateAirport,
    const RouteProgress& progress
) {
    const bool routeChanged = (m_missionLabel != missionLabel) || (m_routeNodes.size() != routeNodes.size());
    m_missionLabel = missionLabel;
    m_aircraftLabel = aircraftLabel;
    m_routeNodes = routeNodes;
    if (alternateAirport) m_alternateAirport = *alternateAirport;
    else m_alternateAirport.reset();
    m_progress = progress;

    if ((!m_hasFittedInitial || routeChanged) && (!m_routeNodes.isEmpty() || m_aircraft.valid)) {
        fitToRoute();
        m_hasFittedInitial = true;
    }
    update();
}

void FlightWeatherMapWidget::setLinkStatus(XPlaneLinkState state, const QString& weatherSourceLabel) {
    m_linkState = state;
    m_weatherSourceLabel = weatherSourceLabel;
    update();
}

void FlightWeatherMapWidget::setForecast(const WeatherForecastPtr& forecast, const QString& note) {
    m_forecastNote = note;
    if (m_forecast != forecast) {
        m_forecast = forecast;
        m_forecastLayerView.clear();
    }
    update();
}

void FlightWeatherMapWidget::setWeatherLayer(WeatherLayer layer, int level, const WeatherFieldPtr& field) {
    const WeatherLayerInfo* info = &weatherLayerInfo(layer);
    if (info != m_layerInfo || level != m_layerLevel || field != m_field) {
        m_layerInfo = info;
        m_layerLevel = level;
        m_field = field;
        m_forecastLayerView.clear();
        m_radarLayerView.clear();
    }
    update();
}

void FlightWeatherMapWidget::setShowForecast(bool show) {
    m_showForecast = show;
    m_radarLayerView.clear();
    update();
}

void FlightWeatherMapWidget::setAircraftState(const XPlaneAircraftState& state) {
    m_aircraft = state;
    if (m_aircraft.valid && m_followAircraft) {
        // Move the map in whole pixels: a smaller step does not show, and would redraw every weather layer.
        const QPointF off = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude) - QPointF(width() * 0.5, height() * 0.5);
        if (std::max(std::abs(off.x()), std::abs(off.y())) >= 1.0) {
            m_centerLat = mercator::clampLat(m_aircraft.latitude);
            m_centerLon = mercator::normalizeLon(m_aircraft.longitude);
        }
    }
    update();
}

void FlightWeatherMapWidget::setFlightTrack(const QList<TrackPoint>& track) {
    m_track = track;
    update();
}

void FlightWeatherMapWidget::setRadarCells(const QList<XPlaneRadarCell>& cells) {
    if (m_radarCells.isSharedWith(cells)) return; // telemetry updates pass the same list again
    m_radarCells = cells;
    m_radarLayerView.clear();
    update();
}

void FlightWeatherMapWidget::setWeatherStations(const QList<RouteWeatherStation>& stations) {
    m_stations = stations;
    update();
}

void FlightWeatherMapWidget::setParkingSpots(const QList<MapParkingMarker>& spots) {
    m_parkingSpots = spots;
    update();
}

void FlightWeatherMapWidget::setShowParkingSpots(bool show) {
    m_showParkingSpots = show;
    update();
}

void FlightWeatherMapWidget::setFlownRoutes(const QList<FlownRoute>& routes) {
    m_flownRoutes = routes;
    QMap<QString, VisitedAirport> visited;
    const auto count = [&](const QString& icao, double lat, double lon, int flights) {
        VisitedAirport& a = visited[icao];
        a = {icao, lat, lon, a.flights + flights};
    };
    for (const FlownRoute& r : routes) {
        count(r.icaoA, r.latA, r.lonA, r.flights);
        if (r.icaoB != r.icaoA) count(r.icaoB, r.latB, r.lonB, r.flights);
    }
    m_visited = visited.values();
    std::stable_sort(m_visited.begin(), m_visited.end(), [](const VisitedAirport& a, const VisitedAirport& b) { return a.flights > b.flights; });
    fitToRoute();
}

void FlightWeatherMapWidget::setHighlightedStation(const QString& icao) {
    m_highlightedIcao = icao.trimmed().toUpper();
    update();
}

void FlightWeatherMapWidget::setFollowAircraft(bool follow) {
    if (m_followAircraft == follow) return;
    m_followAircraft = follow;
    if (m_followAircraft && m_aircraft.valid) {
        m_centerLat = mercator::clampLat(m_aircraft.latitude);
        m_centerLon = mercator::normalizeLon(m_aircraft.longitude);
    }
    emit followAircraftToggled(m_followAircraft);
    update();
}

void FlightWeatherMapWidget::setBasemapStyle(MapBasemapStyle style) {
    if (m_basemapStyle == style) return;
    m_basemapStyle = style;
    update();
}

void FlightWeatherMapWidget::setShowRadarLayer(bool show) { m_showRadar = show; update(); }
void FlightWeatherMapWidget::setShowWeatherStations(bool show) { m_showStations = show; update(); }
void FlightWeatherMapWidget::setShowWindBarbs(bool show) { m_showWindBarbs = show; update(); }
void FlightWeatherMapWidget::setShowWaypoints(bool show) { m_showWaypoints = show; update(); }

void FlightWeatherMapWidget::centerOnLatLon(double latDeg, double lonDeg) {
    m_centerLat = mercator::clampLat(latDeg);
    m_centerLon = mercator::normalizeLon(lonDeg);
    if (m_followAircraft) {
        m_followAircraft = false;
        emit followAircraftToggled(false);
    }
    update();
}

void FlightWeatherMapWidget::fitToRoute() {
    // World pixels at zoom 0 (256 x 256). Longitudes are unwrapped around the first point, so a route
    // across the 180 degree meridian stays in one piece.
    double x0 = 0.0, x1 = 0.0, y0 = 0.0, y1 = 0.0, refLon = 0.0;
    int count = 0;
    auto includePt = [&](double lat, double lon) {
        if (count == 0) refLon = lon;
        const double x = (refLon + geo::angleDiffDeg(lon, refLon) + 180.0) / 360.0 * 256.0;
        const double y = mercator::latToWorldPy(lat, 0.0);
        x0 = count ? std::min(x0, x) : x;
        x1 = count ? std::max(x1, x) : x;
        y0 = count ? std::min(y0, y) : y;
        y1 = count ? std::max(y1, y) : y;
        ++count;
    };

    for (int i = 0; i < m_routeNodes.size(); ++i) {
        const auto& n = m_routeNodes[i];
        includePt(n.latitude, n.longitude);
        if (i + 1 < m_routeNodes.size()) { // the great circle can bulge well north or south of both ends
            double lat = 0.0, lon = 0.0;
            for (const double f : {0.25, 0.5, 0.75}) {
                geo::greatCirclePoint(n.latitude, n.longitude, m_routeNodes[i + 1].latitude,
                                      m_routeNodes[i + 1].longitude, f, lat, lon);
                includePt(lat, lon);
            }
        }
    }
    for (const FlownRoute& r : m_flownRoutes) {
        includePt(r.latA, r.lonA);
        double lat = 0.0, lon = 0.0;
        geo::greatCirclePoint(r.latA, r.lonA, r.latB, r.lonB, 0.5, lat, lon);
        includePt(lat, lon);
        includePt(r.latB, r.lonB);
    }
    if (m_alternateAirport.has_value()) includePt(m_alternateAirport->latitude, m_alternateAirport->longitude);
    if (m_aircraft.valid) includePt(m_aircraft.latitude, m_aircraft.longitude);
    if (count == 0) return;

    const double usableW = std::max(260, width() - 120);
    const double usableH = std::max(200, height() - 120);
    const double dx0 = std::max(0.25, x1 - x0);
    const double dy0 = std::max(0.25, y1 - y0);

    m_centerLon = mercator::worldPxToLon((x0 + x1) * 0.5, 0.0);
    m_centerLat = mercator::worldPyToLat((y0 + y1) * 0.5, 0.0);

    const double zx = std::log2(usableW / dx0);
    const double zy = std::log2(usableH / dy0);
    m_zoom = std::clamp(std::min({zx, zy, 12.5}) - 0.15,
                        static_cast<double>(mercator::kMinZoom),
                        static_cast<double>(mercator::kMaxZoom));
    update();
}

void FlightWeatherMapWidget::zoomIn() {
    m_zoom = std::clamp(m_zoom + 0.75, static_cast<double>(mercator::kMinZoom), static_cast<double>(mercator::kMaxZoom));
    update();
}

void FlightWeatherMapWidget::zoomOut() {
    m_zoom = std::clamp(m_zoom - 0.75, static_cast<double>(mercator::kMinZoom), static_cast<double>(mercator::kMaxZoom));
    update();
}

QPointF FlightWeatherMapWidget::latLonToScreen(double latDeg, double lonDeg) const {
    const double cx = mercator::lonToWorldPx(m_centerLon, m_zoom);
    const double cy = mercator::latToWorldPy(m_centerLat, m_zoom);
    double wx = mercator::lonToWorldPx(lonDeg, m_zoom);
    const double wy = mercator::latToWorldPy(latDeg, m_zoom);

    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    if (wx - cx > worldSize * 0.5) wx -= worldSize;
    else if (cx - wx > worldSize * 0.5) wx += worldSize;

    return QPointF(width() * 0.5 + (wx - cx), height() * 0.5 + (wy - cy));
}

QPolygonF FlightWeatherMapWidget::greatCircleOnScreen(double latA, double lonA, double latB, double lonB) const {
    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    const int steps = std::clamp(static_cast<int>(geo::greatCircleNm(latA, lonA, latB, lonB) / 40.0), 1, 120);
    QPolygonF line;
    line.reserve(steps + 1);
    for (int i = 0; i <= steps; ++i) {
        double lat = 0.0, lon = 0.0;
        geo::greatCirclePoint(latA, lonA, latB, lonB, static_cast<double>(i) / steps, lat, lon);
        QPointF pt = latLonToScreen(lat, lon);
        if (!line.isEmpty()) { // keep the line continuous where the map wraps around
            pt.rx() -= std::round((pt.x() - line.last().x()) / worldSize) * worldSize;
        }
        line << pt;
    }
    return line;
}

void FlightWeatherMapWidget::screenToLatLon(const QPointF& pt, double& outLatDeg, double& outLonDeg) const {
    const double cx = mercator::lonToWorldPx(m_centerLon, m_zoom);
    const double cy = mercator::latToWorldPy(m_centerLat, m_zoom);
    const double wx = cx + (pt.x() - width() * 0.5);
    const double wy = cy + (pt.y() - height() * 0.5);
    outLonDeg = mercator::worldPxToLon(wx, m_zoom);
    outLatDeg = mercator::worldPyToLat(wy, m_zoom);
}

void FlightWeatherMapWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!m_hasFittedInitial && hasRoute()) {
        fitToRoute();
        m_hasFittedInitial = true;
    }
}

void FlightWeatherMapWidget::wheelEvent(QWheelEvent* event) {
    const QPointF cursor = event->position();
    double anchorLat = 0.0, anchorLon = 0.0;
    screenToLatLon(cursor, anchorLat, anchorLon);

    // 120 units per mouse wheel notch; touchpads send many small steps.
    const double step = 0.40 * std::clamp(event->angleDelta().y() / 120.0, -3.0, 3.0);
    m_zoom = std::clamp(m_zoom + step, static_cast<double>(mercator::kMinZoom), static_cast<double>(mercator::kMaxZoom));

    if (!m_followAircraft || !m_aircraft.valid) {
        // Keep anchorLat/anchorLon locked under the mouse cursor
        const double anchorWx = mercator::lonToWorldPx(anchorLon, m_zoom);
        const double anchorWy = mercator::latToWorldPy(anchorLat, m_zoom);
        const double newCx = anchorWx - (cursor.x() - width() * 0.5);
        const double newCy = anchorWy - (cursor.y() - height() * 0.5);
        m_centerLon = mercator::worldPxToLon(newCx, m_zoom);
        m_centerLat = mercator::worldPyToLat(newCy, m_zoom);
    }
    update();
    event->accept();
}

void FlightWeatherMapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_lastDragPos = event->pos();
        m_pressPos = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void FlightWeatherMapWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging) {
        const QPoint delta = event->pos() - m_lastDragPos;
        m_lastDragPos = event->pos();
        if ((event->pos() - m_pressPos).manhattanLength() > 4 && m_followAircraft) {
            m_followAircraft = false;
            emit followAircraftToggled(false);
        }
        const double cx = mercator::lonToWorldPx(m_centerLon, m_zoom) - delta.x();
        const double cy = mercator::latToWorldPy(m_centerLat, m_zoom) - delta.y();
        m_centerLon = mercator::worldPxToLon(cx, m_zoom);
        m_centerLat = mercator::worldPyToLat(cy, m_zoom);
        update();
        return;
    }

    const QString tip = buildHoverTooltip(event->position());
    if (!tip.isEmpty()) {
        QToolTip::showText(event->globalPosition().toPoint(), tip, this);
    } else {
        QToolTip::hideText();
    }
}

void FlightWeatherMapWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const bool wasClick = (event->pos() - m_pressPos).manhattanLength() <= 5;
        m_dragging = false;
        unsetCursor();
        if (wasClick && m_showStations) {
            for (const auto& st : m_stations) {
                const QPointF p = latLonToScreen(st.latitude, st.longitude);
                if (std::hypot(p.x() - event->position().x(), p.y() - event->position().y()) <= 14.0) {
                    m_highlightedIcao = st.icao;
                    emit stationClicked(st.icao);
                    update();
                    break;
                }
            }
        }
    }
}

QString FlightWeatherMapWidget::buildHoverTooltip(const QPointF& pos) const {
    if (m_aircraft.valid) {
        const QPointF acPt = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude);
        if (std::hypot(acPt.x() - pos.x(), acPt.y() - pos.y()) <= 16.0) {
            return QString("AIRCRAFT %1\nPOS: %2 %3\nALT: %4 ft MSL (%5 ft AGL)\nGS: %6 kt | IAS: %7 kt | TAS: %8 kt\n"
                           "XP WX: OAT %9 C | WIND %10/%11 KT | QNH %12 hPa\nCLOUDS: %13")
                .arg(m_aircraftLabel.isEmpty() ? "LIVE" : m_aircraftLabel)
                .arg(formatCoordinate(m_aircraft.latitude, true), formatCoordinate(m_aircraft.longitude, false))
                .arg(static_cast<int>(std::lround(m_aircraft.altitudeMslFt)))
                .arg(static_cast<int>(std::lround(m_aircraft.altitudeAglFt)))
                .arg(static_cast<int>(std::lround(m_aircraft.groundSpeedKts)))
                .arg(static_cast<int>(std::lround(m_aircraft.iasKts)))
                .arg(static_cast<int>(std::lround(m_aircraft.tasKts)))
                .arg(m_aircraft.ambientTempC, 0, 'f', 1)
                .arg(static_cast<int>(std::lround(m_aircraft.windDirTrueDeg)), 3, 10, QChar('0'))
                .arg(static_cast<int>(std::lround(m_aircraft.windSpeedKts)))
                .arg(static_cast<int>(std::lround(m_aircraft.qnhHpa)))
                .arg(formatAircraftCloudSummary(m_aircraft));
        }
    }

    for (const VisitedAirport& a : m_visited) {
        const QPointF p = latLonToScreen(a.lat, a.lon);
        if (std::hypot(p.x() - pos.x(), p.y() - pos.y()) > 10.0) continue;
        QStringList lines{QString("%1: %2 flight(s)").arg(a.icao).arg(a.flights)};
        for (const FlownRoute& r : m_flownRoutes) {
            if (lines.size() > 8 || (r.icaoA != a.icao && r.icaoB != a.icao)) continue;
            const QString other = r.icaoA == a.icao ? r.icaoB : r.icaoA;
            lines << QString("%1  %2").arg(other == a.icao ? QString("local") : other).arg(r.flights);
        }
        return lines.join("\n");
    }

    if (m_showParkingSpots && !m_parkingSpots.isEmpty()) {
        for (const auto& pm : m_parkingSpots) {
            if (!pm.selected && m_zoom < 12.0) continue;
            const QPointF p = latLonToScreen(pm.spot.latitude, pm.spot.longitude);
            if (std::hypot(p.x() - pos.x(), p.y() - pos.y()) <= 10.0) {
                QStringList lines;
                lines << QString("%1 STAND: %2%3")
                             .arg(pm.airportIcao, pm.spot.name,
                                  pm.selected ? (pm.isDeparture ? "  [BRIEFED DEPARTURE]" : "  [BRIEFED ARRIVAL]") : "");
                QString meta = pm.spot.type.isEmpty() ? QStringLiteral("ramp") : pm.spot.type;
                if (!pm.spot.sizeCode.isEmpty()) meta += " | Cat " + pm.spot.sizeCode;
                meta += QString(" | HDG %1T").arg(static_cast<int>(std::lround(pm.spot.headingTrueDeg)), 3, 10, QChar('0'));
                lines << meta;
                lines << QString("POS: %1 %2")
                             .arg(formatCoordinate(pm.spot.latitude, true), formatCoordinate(pm.spot.longitude, false));
                return lines.join("\n");
            }
        }
    }

    if (m_showStations) {
        for (const auto& st : m_stations) {
            const QPointF p = latLonToScreen(st.latitude, st.longitude);
            if (std::hypot(p.x() - pos.x(), p.y() - pos.y()) <= 14.0) {
                QStringList lines;
                lines << QString("%1 - %2 [%3]").arg(st.icao, st.name.isEmpty() ? "Aerodrome" : st.name, st.role);
                if (!st.weather.flightCategory.isEmpty()) {
                    lines << QString("CATEGORY: %1 | WIND: %2 | VIS: %3 SM | CEIL: %4")
                                 .arg(st.weather.flightCategory,
                                      formatWind(st.weather),
                                      st.weather.visibility.isEmpty() ? "---" : st.weather.visibility,
                                      st.weather.ceilingFt.has_value() ? QString("%1 ft").arg(*st.weather.ceilingFt) : "UNL");
                }
                if (st.weather.tempC.has_value() || st.weather.qnhHpa.has_value()) {
                    lines << QString("TEMP: %1 | QNH: %2")
                                 .arg(st.weather.tempC.has_value() ? QString("%1 C").arg(*st.weather.tempC, 0, 'f', 0) : "---",
                                      st.weather.qnhHpa.has_value() ? QString("%1 hPa").arg(static_cast<int>(std::lround(*st.weather.qnhHpa))) : "---");
                }
                if (!st.weather.metarRaw.isEmpty()) {
                    lines << "X-PLANE METAR: " + st.weather.metarRaw;
                }
                return lines.join("\n");
            }
        }
    }

    if (m_showWaypoints) {
        for (const auto& n : m_routeNodes) {
            const QPointF p = latLonToScreen(n.latitude, n.longitude);
            if (std::hypot(p.x() - pos.x(), p.y() - pos.y()) <= 10.0) {
                return QString("WAYPOINT %1 (%2)\nROUTE DIST: %3 NM%4")
                    .arg(n.ident, n.type)
                    .arg(static_cast<int>(std::lround(n.cumulativeNm)))
                    .arg(n.plannedAltFt > 0 ? QString("\nPLANNED ALT: %1 ft").arg(n.plannedAltFt) : "");
            }
        }
    }

    if (showsRadar() && !m_radarCells.isEmpty()) {
        double lat = 0.0, lon = 0.0;
        screenToLatLon(pos, lat, lon);
        const double halfLat = kRadarCellDeg * 0.5;
        const double halfLon = halfLat / std::max(0.05, std::cos(geo::toRad(lat)));
        for (const auto& c : m_radarCells) {
            if (std::abs(c.latitude - lat) > halfLat || std::abs(c.longitude - lon) > halfLon) continue;
            return QString("X-PLANE RADAR CELL (%1 %2)\nCLOUDS: %3%  (BASE %4 ft / TOP %5 ft)\nPRECIPITATION: %6%")
                .arg(formatCoordinate(c.latitude, true), formatCoordinate(c.longitude, false))
                .arg(static_cast<int>(std::lround(c.cloudRatio * 100.0)))
                .arg(static_cast<int>(std::lround(c.cloudBaseFt)))
                .arg(static_cast<int>(std::lround(c.cloudTopFt)))
                .arg(static_cast<int>(std::lround(c.precipRatio * 100.0)));
        }
    }

    if (showsField()) {
        if (!m_field) return {};
        double lat = 0.0, lon = 0.0;
        screenToLatLon(pos, lat, lon);
        return QString("FORECAST %1Z (%2 %3)\n%4: %5")
            .arg(m_field->validUtc.toString("dd MMM HH:mm"), formatCoordinate(lat, true), formatCoordinate(lon, false),
                 m_layerInfo->fullName(m_layerLevel).toUpper(), describeFieldValue(*m_field, lat, lon));
    }

    if (m_showForecast && m_forecast && !liveRadarArea().contains(pos)) {
        double lat = 0.0, lon = 0.0;
        screenToLatLon(pos, lat, lon);
        const auto pct = [&](const ForecastGrid& grid) { return static_cast<int>(std::lround(grid.sample(lat, lon))); };
        return QString("FORECAST %1Z (%2 %3)\nRAIN: %4 mm/h\nCLOUDS: LOW %5% / MIDDLE %6% / HIGH %7%")
            .arg(m_forecast->validUtc.toString("dd MMM HH:mm"), formatCoordinate(lat, true), formatCoordinate(lon, false))
            .arg(m_forecast->rainMmPerHour.sample(lat, lon), 0, 'f', 1)
            .arg(pct(m_forecast->cloudLowPct)).arg(pct(m_forecast->cloudMidPct)).arg(pct(m_forecast->cloudHighPct));
    }

    return {};
}

const QPixmap* FlightWeatherMapWidget::lookupOrDecodeTile(int z, int x, int y, bool requestNetwork, bool darkFilter) {
    const int n = 1 << z;
    if (y < 0 || y >= n) return nullptr;
    const int wx = mercator::wrapTileX(x, z);

    if (const QPixmap* known = m_pixmapCache.object({{z, darkFilter}, {wx, y}})) return known;
    if (!m_tileProvider) return nullptr;
    const QByteArray bytes = requestNetwork
        ? m_tileProvider->tileBytesOrRequest(z, wx, y)
        : m_tileProvider->cachedTileBytes(z, wx, y);
    if (bytes.isEmpty()) return nullptr;

    QImage img;
    if (!img.loadFromData(bytes, "PNG")) return nullptr;

    return cacheTile(z, wx, y, img, darkFilter);
}

const QPixmap* FlightWeatherMapWidget::cacheTile(int z, int x, int y, const QImage& img, bool darkFilter) {
    const TileKey key{{z, darkFilter}, {x, y}};
    m_pixmapCache.insert(key, new QPixmap(QPixmap::fromImage(darkFilter ? buildDarkRadarTileImage(img) : img)));
    return m_pixmapCache.object(key);
}

void FlightWeatherMapWidget::drawOsmTiles(QPainter& p) {
    if (!m_tileProvider) return;
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const bool darkMode = (m_basemapStyle == MapBasemapStyle::OsmDarkRadar);
    const int tileZ = std::clamp(static_cast<int>(std::floor(m_zoom + 0.2)), mercator::kMinZoom, mercator::kMaxZoom);
    const double scale = std::pow(2.0, m_zoom - tileZ);
    const double tileDrawSize = 256.0 * scale;
    const int numTiles = 1 << tileZ;

    const double cxWorld = mercator::lonToWorldPx(m_centerLon, m_zoom);
    const double cyWorld = mercator::latToWorldPy(m_centerLat, m_zoom);
    const double leftWorld = cxWorld - width() * 0.5;
    const double topWorld = cyWorld - height() * 0.5;

    const int minTx = static_cast<int>(std::floor(leftWorld / tileDrawSize));
    const int maxTx = static_cast<int>(std::floor((leftWorld + width()) / tileDrawSize));
    const int minTy = std::max(0, static_cast<int>(std::floor(topWorld / tileDrawSize)));
    const int maxTy = std::min(numTiles - 1, static_cast<int>(std::floor((topWorld + height()) / tileDrawSize)));

    for (int ty = minTy; ty <= maxTy; ++ty) {
        for (int tx = minTx; tx <= maxTx; ++tx) {
            const QRectF dstRect(tx * tileDrawSize - leftWorld,
                                 ty * tileDrawSize - topWorld,
                                 std::ceil(tileDrawSize + 0.5),
                                 std::ceil(tileDrawSize + 0.5));
            const int wx = mercator::wrapTileX(tx, tileZ);

            if (const QPixmap* pm = lookupOrDecodeTile(tileZ, wx, ty, true, darkMode)) {
                p.drawPixmap(dstRect, *pm, QRectF(0, 0, pm->width(), pm->height()));
                continue;
            }

            // Progressive parent-tile fallback from local cache while high-res tile downloads
            bool drewFallback = false;
            for (int dz = 1; dz <= 4 && (tileZ - dz) >= mercator::kMinZoom; ++dz) {
                const int pz = tileZ - dz;
                const int factor = 1 << dz;
                const int px = wx / factor;
                const int py = ty / factor;
                if (const QPixmap* parentPm = lookupOrDecodeTile(pz, px, py, false, darkMode)) {
                    const double subSize = 256.0 / factor;
                    const double sx = (wx % factor) * subSize;
                    const double sy = (ty % factor) * subSize;
                    p.drawPixmap(dstRect, *parentPm, QRectF(sx, sy, subSize, subSize));
                    drewFallback = true;
                    break;
                }
            }

            if (!drewFallback) {
                p.setPen(QPen(darkMode ? QColor(30, 58, 95, 70) : QColor(180, 195, 210, 110), 1.0));
                p.setBrush(Qt::NoBrush);
                p.drawRect(dstRect);
            }
        }
    }

    p.restore();
}

void FlightWeatherMapWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool lightBg = isLightMapBackground();
    const QColor bg = lightBg ? QColor("#dde6ef") : QColor("#071426");
    p.fillRect(rect(), bg);

    if (m_basemapStyle != MapBasemapStyle::TacticalOffline) {
        drawOsmTiles(p);
    }
    if (m_basemapStyle == MapBasemapStyle::TacticalOffline) {
        drawGraticule(p);
    }
    if (m_showForecast) drawForecast(p);
    if (showsRadar()) drawRadarWeatherCells(p);
    drawPlannedRoute(p);
    if (m_showParkingSpots) drawParkingSpots(p);
    drawFlownTrack(p);
    if (!m_flownRoutes.isEmpty()) drawFlownRoutes(p);
    if (m_showStations) drawWeatherStations(p);
    drawAircraftAndRings(p);
    drawHudOverlays(p);

    p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void FlightWeatherMapWidget::drawGraticule(QPainter& p) const {
    const double nmPx = currentNmPerPixel();
    const double viewSpanDeg = (height() * nmPx) / 60.0;
    double stepDeg = 0.5;
    if (viewSpanDeg > 25.0) stepDeg = 5.0;
    else if (viewSpanDeg > 10.0) stepDeg = 2.0;
    else if (viewSpanDeg > 4.0) stepDeg = 1.0;
    else if (viewSpanDeg < 1.2) stepDeg = 0.25;

    double topLat = 0.0, leftLon = 0.0, botLat = 0.0, rightLon = 0.0;
    screenToLatLon(QPointF(0, 0), topLat, leftLon);
    screenToLatLon(QPointF(width(), height()), botLat, rightLon);

    const QColor gridCol(26, 56, 92, 160);
    const QColor lblCol("#4e7399");
    p.setFont(mapMonoFont(8.0));

    const double firstLat = std::floor(botLat / stepDeg) * stepDeg;
    const int lats = static_cast<int>((topLat + stepDeg - firstLat) / stepDeg);
    for (int i = 0; i <= lats; ++i) {
        const double lat = firstLat + i * stepDeg;
        if (std::abs(lat) > 84.0) continue;
        const double y = latLonToScreen(lat, m_centerLon).y();
        p.setPen(QPen(gridCol, 1.0, Qt::DotLine));
        p.drawLine(QPointF(0, y), QPointF(width(), y));
        p.setPen(lblCol);
        p.drawText(QPointF(6, y - 3), QString("%1%2").arg(std::abs(lat), 0, 'f', stepDeg < 1.0 ? 2 : 0)
                                                     .arg(lat >= 0 ? "N" : "S"));
    }

    const double firstLon = std::floor(leftLon / stepDeg) * stepDeg;
    const int lons = static_cast<int>((rightLon + stepDeg - firstLon) / stepDeg);
    for (int i = 0; i <= lons; ++i) {
        const double lon = firstLon + i * stepDeg;
        if (std::abs(lon) > 180.0) continue;
        const double x = latLonToScreen(m_centerLat, lon).x();
        p.setPen(QPen(gridCol, 1.0, Qt::DotLine));
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
        p.setPen(lblCol);
        p.drawText(QPointF(x + 3, height() - 6),
                   QString("%1%2").arg(std::abs(lon), 0, 'f', stepDeg < 1.0 ? 2 : 0).arg(lon >= 0 ? "E" : "W"));
    }
}

QString FlightWeatherMapWidget::viewKey() const {
    return QString("%1 %2 %3 %4x%5@%6 %7")
        .arg(m_centerLat, 0, 'f', 7).arg(m_centerLon, 0, 'f', 7).arg(m_zoom, 0, 'f', 4)
        .arg(width()).arg(height()).arg(devicePixelRatioF()).arg(isLightMapBackground() ? 1 : 0);
}

QRectF FlightWeatherMapWidget::liveRadarArea() const {
    if (!showsRadar() || !m_aircraft.valid || m_linkState != XPlaneLinkState::Live) return {};
    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    const double halfLon = kRadarReachDeg / std::max(0.05, std::cos(geo::toRad(m_aircraft.latitude)));
    const double halfW = halfLon / 360.0 * worldSize;
    const double x = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude).x();
    const double top = latLonToScreen(std::min(85.0, m_aircraft.latitude + kRadarReachDeg), m_aircraft.longitude).y();
    const double bottom = latLonToScreen(std::max(-85.0, m_aircraft.latitude - kRadarReachDeg), m_aircraft.longitude).y();
    return QRectF(QPointF(x - halfW, top), QPointF(x + halfW, bottom));
}

void FlightWeatherMapWidget::paintRainAndClouds(QImage& image) const {
    const bool lightBg = isLightMapBackground();
    const bool withClouds = m_layerInfo->layer == WeatherLayer::RainAndClouds;
    const ForecastGrid& rainGrid = m_forecast->rainMmPerHour;
    const ForecastGrid& cloudGrid = m_forecast->cloudMaxPct;
    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    const double centerY = mercator::latToWorldPy(m_centerLat, 0.0) / 256.0 * worldSize;
    const int w = image.width();
    const int h = image.height();

    QList<ForecastGrid::Axis> rainCols(w), cloudCols(w);
    for (int x = 0; x < w; ++x) {
        const double lon = m_centerLon + (x + 0.5 - w * 0.5) / worldSize * 360.0;
        rainCols[x] = rainGrid.column(lon);
        cloudCols[x] = cloudGrid.column(lon);
    }
    for (int y = 0; y < h; ++y) {
        const double worldY = (centerY + y + 0.5 - h * 0.5) / worldSize * 256.0;
        if (worldY < 0.0 || worldY > 256.0) continue;
        const double lat = mercator::worldPyToLat(worldY, 0.0);
        const ForecastGrid::Axis rainRow = rainGrid.row(lat);
        const ForecastGrid::Axis cloudRow = cloudGrid.row(lat);
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const float rain = rainGrid.at(rainRow, rainCols[x]);
            if (rain >= kForecastRainMin) { // stripes: forecast, not a radar picture
                const QColor c = precipRadarColor(forecastRainRatio(rain), (x + y) % 8 < 4 ? 185 : 70);
                line[x] = qPremultiply(c.rgba());
                continue;
            }
            if (!withClouds) continue;
            const float cloud = cloudGrid.at(cloudRow, cloudCols[x]) / 100.0f;
            if (cloud < 0.10f) continue;
            const int alpha = 10 + static_cast<int>(std::min(1.0f, cloud) * 70);
            line[x] = qPremultiply(lightBg ? qRgba(71, 85, 105, alpha) : qRgba(148, 197, 255, alpha));
        }
    }
}

void FlightWeatherMapWidget::paintField(QImage& image) const {
    const ForecastGrid& grid = m_field->values;
    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    const double centerY = mercator::latToWorldPy(m_centerLat, 0.0) / 256.0 * worldSize;
    const int w = image.width();
    const int h = image.height();
    QList<ForecastGrid::Axis> cols(w);
    for (int x = 0; x < w; ++x) cols[x] = grid.column(m_centerLon + (x + 0.5 - w * 0.5) / worldSize * 360.0);
    for (int y = 0; y < h; ++y) {
        const double worldY = (centerY + y + 0.5 - h * 0.5) / worldSize * 256.0;
        if (worldY < 0.0 || worldY > 256.0) continue;
        const ForecastGrid::Axis row = grid.row(mercator::worldPyToLat(worldY, 0.0));
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const LayerBand* band = m_layerInfo->band(m_layerInfo->smooth ? grid.at(row, cols[x]) : grid.nearest(row, cols[x]));
            if (band) line[x] = qPremultiply(band->argb);
        }
    }
}

void FlightWeatherMapWidget::drawFieldWindBarbs(QPainter& p) const {
    constexpr int kSpacing = 72;
    const QColor color = isLightMapBackground() ? QColor("#0f172a") : QColor("#f8fafc");
    for (int y = kSpacing; y < height(); y += kSpacing) {
        for (int x = kSpacing / 2; x < width(); x += kSpacing) {
            double lat = 0.0, lon = 0.0;
            screenToLatLon(QPointF(x, y), lat, lon);
            const auto row = m_field->windEast.row(lat);
            const auto col = m_field->windEast.column(lon);
            const double east = m_field->windEast.at(row, col);
            const double north = m_field->windNorth.at(row, col);
            drawWindBarb(p, QPointF(x, y), static_cast<int>(std::lround(geo::toDeg(std::atan2(-east, -north)))),
                         static_cast<int>(std::lround(std::hypot(east, north))), color);
        }
    }
}

void FlightWeatherMapWidget::drawForecast(QPainter& p) {
    if (showsField() ? !m_field : !m_forecast) return;

    const bool lightBg = isLightMapBackground();
    const QString view = viewKey();
    if (view != m_forecastLayerView) {
        m_forecastLayerView = view;
        m_forecastLayer = QImage(size(), QImage::Format_ARGB32_Premultiplied);
        m_forecastLayer.fill(Qt::transparent);
        if (showsField()) paintField(m_forecastLayer);
        else paintRainAndClouds(m_forecastLayer);
    }
    if (showsField()) {
        p.drawImage(0, 0, m_forecastLayer);
        if (m_field->windEast.isValid()) drawFieldWindBarbs(p);
        return;
    }

    const QRectF radar = liveRadarArea();
    p.save();
    if (!radar.isEmpty()) p.setClipRegion(QRegion(rect()) - QRegion(radar.toAlignedRect().intersected(rect())));
    p.drawImage(0, 0, m_forecastLayer);
    p.restore();

    if (!radar.isEmpty()) {
        p.save();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(lightBg ? QColor("#0a246a") : QColor("#38bdf8"), 1.2, Qt::DashLine));
        p.drawRect(radar);
        p.setFont(mapMonoFont(7.5, true));
        if (radar.width() > 90.0) p.drawText(radar.topLeft() + QPointF(5, 12), "LIVE RADAR");
        p.restore();
    }
}

void FlightWeatherMapWidget::drawRadarWeatherCells(QPainter& p) {
    if (m_radarCells.isEmpty()) return;

    const bool lightBg = isLightMapBackground();
    const double dpr = devicePixelRatioF();
    const QString view = viewKey();
    if (view != m_radarLayerView) {
        m_radarLayerView = view;
        m_radarLayer = QImage(size() * dpr, QImage::Format_ARGB32_Premultiplied);
        m_radarLayer.fill(Qt::transparent);

        // Whole-pixel rectangles that replace what is below them: no seams and no darker overlaps.
        QPainter layer(&m_radarLayer);
        layer.setCompositionMode(QPainter::CompositionMode_Source);
        const double worldSize = 256.0 * std::pow(2.0, m_zoom) * dpr;
        const double centerY = mercator::latToWorldPy(m_centerLat, 0.0) / 256.0 * worldSize;
        const double midX = m_radarLayer.width() * 0.5;
        const double midY = m_radarLayer.height() * 0.5;
        auto cellRect = [&](const XPlaneRadarCell& c) {
            const double cosLat = std::max(0.05, std::cos(geo::toRad(c.latitude)));
            const double size = std::max(1.0, kRadarCellDeg / cosLat / 360.0 * worldSize * 1.04);
            const double x = midX + geo::angleDiffDeg(c.longitude, m_centerLon) / 360.0 * worldSize;
            const double y = midY + mercator::latToWorldPy(c.latitude, 0.0) / 256.0 * worldSize - centerY;
            return QRect(QPoint(qRound(x - size * 0.5), qRound(y - size * 0.5)),
                         QPoint(qRound(x + size * 0.5), qRound(y + size * 0.5)) - QPoint(1, 1));
        };
        const bool rainOnly = m_showForecast && m_layerInfo->layer == WeatherLayer::Rain;
        for (const bool rain : {false, true}) { // rain on top of cloud
            if (!rain && rainOnly) continue;
            for (const auto& c : m_radarCells) {
                if (rain ? c.precipRatio < 0.04 : c.cloudRatio < 0.10) continue;
                const QRect r = cellRect(c);
                if (!r.intersects(m_radarLayer.rect())) continue;
                if (rain) {
                    layer.fillRect(r, precipRadarColor(c.precipRatio, 120 + static_cast<int>(c.precipRatio * 90)));
                } else {
                    const int alpha = 22 + static_cast<int>(std::min(1.0, c.cloudRatio) * 88);
                    layer.fillRect(r, lightBg ? QColor(71, 85, 105, alpha) : QColor(148, 197, 255, alpha));
                }
            }
        }
        layer.end();
        m_radarLayer.setDevicePixelRatio(dpr);
    }
    p.drawImage(0, 0, m_radarLayer);
}

void FlightWeatherMapWidget::drawPlannedRoute(QPainter& p) const {
    if (m_routeNodes.isEmpty()) return;
    p.save();
    const bool lightBg = isLightMapBackground();

    // Alternate diversion leg (ARR -> ALT)
    if (m_alternateAirport.has_value()) {
        const QPolygonF leg = greatCircleOnScreen(m_routeNodes.last().latitude, m_routeNodes.last().longitude,
                                                  m_alternateAirport->latitude, m_alternateAirport->longitude);
        if (lightBg) {
            p.setPen(QPen(QColor(255, 255, 255, 200), 4.0));
            p.drawPolyline(leg);
        }
        p.setPen(QPen(lightBg ? QColor("#0369a1") : QColor("#38bdf8"), 2.0, Qt::DashLine));
        p.drawPolyline(leg);
    }

    // Main planned route segments (with contrast casing over OSM streets/terrain)
    for (int i = 0; i + 1 < m_routeNodes.size(); ++i) {
        const QPolygonF leg = greatCircleOnScreen(m_routeNodes[i].latitude, m_routeNodes[i].longitude,
                                                  m_routeNodes[i + 1].latitude, m_routeNodes[i + 1].longitude);
        const bool isActiveLeg = m_progress.hasAircraft && (i == m_progress.activeLegIndex);

        p.setPen(QPen(lightBg ? QColor(255, 255, 255, 220) : QColor(0, 0, 0, 160), isActiveLeg ? 5.2 : 4.2,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(leg);

        const QColor segCol = isActiveLeg
            ? (lightBg ? QColor("#d9048e") : QColor("#ff44cc"))
            : (lightBg ? QColor("#7e22ce") : QColor("#c026d3"));
        p.setPen(QPen(segCol, isActiveLeg ? 3.0 : 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(leg);
    }

    // Waypoint fixes & labels
    if (m_showWaypoints) {
        p.setFont(mapMonoFont(8.5, true));
        const QFontMetrics fm(p.font());
        for (int i = 0; i < m_routeNodes.size(); ++i) {
            const auto& n = m_routeNodes[i];
            const bool isEndpoint = (i == 0 || i == m_routeNodes.size() - 1);
            if (isEndpoint && m_showStations) continue;

            const QPointF pt = latLonToScreen(n.latitude, n.longitude);
            const bool isNextTo = m_progress.hasAircraft && (i == m_progress.activeLegIndex + 1);
            const QColor wpCol = isNextTo
                ? (lightBg ? QColor("#be185d") : QColor("#ff66dd"))
                : (lightBg ? QColor("#1e293b") : QColor("#e2e8f0"));

            QPolygonF tri;
            tri << QPointF(pt.x(), pt.y() - 5.5)
                << QPointF(pt.x() - 5.0, pt.y() + 4.2)
                << QPointF(pt.x() + 5.0, pt.y() + 4.2);
            p.setPen(QPen(lightBg ? Qt::white : QColor("#071426"), 1.5));
            p.setBrush(wpCol);
            p.drawPolygon(tri);

            const QRectF pill(pt.x() + 7.0, pt.y() - 7.0, fm.horizontalAdvance(n.ident) + 6.0, 14.0);
            p.setPen(Qt::NoPen);
            p.setBrush(lightBg ? QColor(255, 255, 255, 210) : QColor(7, 20, 38, 195));
            p.drawRoundedRect(pill, 2.0, 2.0);
            p.setPen(wpCol);
            p.drawText(QPointF(pill.left() + 3.0, pill.top() + 10.5), n.ident);
        }
    }

    p.restore();
}

void FlightWeatherMapWidget::drawWindBarb(
    QPainter& p,
    const QPointF& center,
    int windDirDeg,
    int windSpeedKts,
    const QColor& color
) const {
    if (windSpeedKts < 2) return;
    p.save();
    p.translate(center);
    p.rotate(windDirDeg);

    // Subtle white/dark halo so wind barbs stay crisp over busy OSM city labels
    const QColor halo = isLightMapBackground() ? QColor(255, 255, 255, 210) : QColor(0, 0, 0, 180);
    const double shaftLen = 24.0;

    auto drawBarbLines = [&](const QPen& pen, const QBrush& brush) {
        p.setPen(pen);
        p.setBrush(brush);
        p.drawLine(QPointF(0, 0), QPointF(0, -shaftLen));
        int rem = ((windSpeedKts + 2) / 5) * 5;
        double y = -shaftLen;
        while (rem >= 50) {
            QPolygonF flag;
            flag << QPointF(0, y) << QPointF(8.0, y + 2.5) << QPointF(0, y + 5.0);
            p.drawPolygon(flag);
            y += 6.0;
            rem -= 50;
        }
        while (rem >= 10) {
            p.drawLine(QPointF(0, y), QPointF(7.5, y - 2.5));
            y += 3.8;
            rem -= 10;
        }
        if (rem >= 5) {
            if (std::abs(y + shaftLen) < 0.5) y += 3.5;
            p.drawLine(QPointF(0, y), QPointF(4.2, y - 1.5));
        }
    };

    drawBarbLines(QPen(halo, 3.2, Qt::SolidLine, Qt::RoundCap), halo);
    drawBarbLines(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap), color);
    p.restore();
}

void FlightWeatherMapWidget::drawParkingSpots(QPainter& p) const {
    if (m_parkingSpots.isEmpty()) return;
    p.save();
    const bool lightBg = isLightMapBackground();
    const bool showAll = m_zoom >= 12.0;
    const bool showAllLabels = m_zoom >= 14.5;

    // Draw unselected spots first, then selected departure/arrival stands on top.
    for (int pass = 0; pass < 2; ++pass) {
        const bool wantSelected = (pass == 1);
        for (const MapParkingMarker& pm : m_parkingSpots) {
            if (pm.selected != wantSelected) continue;
            if (!wantSelected && !showAll) continue;

            const QPointF pt = latLonToScreen(pm.spot.latitude, pm.spot.longitude);
            if (pt.x() < -30 || pt.y() < -30 || pt.x() > width() + 30 || pt.y() > height() + 30) continue;

            const QColor fill = wantSelected
                ? (pm.isDeparture ? QColor("#16a34a") : QColor("#0284c7"))
                : (lightBg ? QColor("#475569") : QColor("#64748b"));
            const QColor stroke = wantSelected ? QColor("#ffffff") : (lightBg ? QColor("#ffffff") : QColor("#0f172a"));
            const double r = wantSelected ? 6.5 : 4.0;

            // Heading tick showing parked nose direction
            const double rad = geo::toRad(pm.spot.headingTrueDeg);
            const QPointF nose(pt.x() + std::sin(rad) * (r + 6.0), pt.y() - std::cos(rad) * (r + 6.0));
            p.setPen(QPen(fill, wantSelected ? 2.4 : 1.5));
            p.drawLine(pt, nose);

            p.setPen(QPen(stroke, wantSelected ? 2.0 : 1.1));
            p.setBrush(fill);
            p.drawEllipse(pt, r, r);

            if (wantSelected) {
                p.setFont(mapMonoFont(7.2, true));
                p.setPen(Qt::white);
                p.drawText(QRectF(pt.x() - r, pt.y() - r, 2 * r, 2 * r), Qt::AlignCenter, "P");
            }

            if (wantSelected || showAllLabels) {
                const QString tag = wantSelected
                    ? QString("%1 %2").arg(pm.isDeparture ? "DEP" : "ARR", pm.spot.name)
                    : pm.spot.name;
                p.setFont(mapMonoFont(wantSelected ? 8.2 : 7.2, wantSelected));
                const QFontMetrics fm(p.font());
                const int tw = fm.horizontalAdvance(tag) + 8;
                const int th = fm.height() + 3;
                const QRectF box(pt.x() + r + 4.0, pt.y() - th * 0.5, tw, th);
                p.setPen(QPen(fill, wantSelected ? 1.5 : 1.0));
                p.setBrush(lightBg ? QColor(255, 255, 255, 232) : QColor(8, 20, 38, 224));
                p.drawRoundedRect(box, 2.5, 2.5);
                p.setPen(wantSelected ? fill : (lightBg ? QColor("#1e293b") : QColor("#cbd5e1")));
                p.drawText(box, Qt::AlignCenter, tag);
            }
        }
    }
    p.restore();
}

void FlightWeatherMapWidget::drawWeatherStations(QPainter& p) const {
    if (m_stations.isEmpty()) return;
    p.save();

    const bool lightBg = isLightMapBackground();
    const double nmPx = currentNmPerPixel();
    const QFont titleFont = mapMonoFont(8.5, true);
    const QFont detailFont = mapMonoFont(8.5, false);

    // Labels already placed. Each station label takes the first side of its dot that is free and on the map.
    QList<QRectF> taken;
    if (m_aircraft.valid) {
        const QPointF acPt = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude);
        taken << aircraftTagRect() << QRectF(acPt.x() - 9, acPt.y() - 9, 18, 18);
    }

    for (const auto& st : m_stations) {
        const QPointF pt = latLonToScreen(st.latitude, st.longitude);
        if (pt.x() < -90 || pt.x() > width() + 90 || pt.y() < -60 || pt.y() > height() + 60) continue;

        const bool isKey = (st.role == "DEP" || st.role == "ARR" || st.role == "ALT");
        const bool isHi = (!m_highlightedIcao.isEmpty() && st.icao == m_highlightedIcao);
        const QColor catCol = flightCategoryColor(st.weather.flightCategory, lightBg);

        if (m_showWindBarbs && st.weather.windDirDegTrue.has_value() && st.weather.windSpeedKts >= 2) {
            drawWindBarb(p, pt, *st.weather.windDirDegTrue, st.weather.windSpeedKts,
                         lightBg ? QColor("#0f172a") : QColor("#e2e8f0"));
        }

        if (isHi) {
            p.setPen(QPen(QColor("#f59e0b"), 2.5));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(pt, 12.0, 12.0);
        } else if (isKey) {
            p.setPen(QPen(catCol, 1.8));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(pt, 9.2, 9.2);
        }

        p.setPen(QPen(Qt::white, 1.6));
        p.setBrush(catCol);
        const double r = isKey ? 6.0 : 4.8;
        p.drawEllipse(pt, r, r);

        QString line1 = st.icao;
        if (isKey) line1 += QString(" [%1]").arg(st.role);
        if (!st.weather.flightCategory.isEmpty()) line1 += " " + st.weather.flightCategory;

        QString line2;
        if (!st.weather.metarRaw.isEmpty() && (isKey || isHi || nmPx <= 1.35)) {
            QStringList wxBits;
            wxBits << formatWind(st.weather);
            if (st.weather.tempC.has_value()) wxBits << QString("%1C").arg(static_cast<int>(std::lround(*st.weather.tempC)));
            if (st.weather.qnhHpa.has_value()) wxBits << QString("Q%1").arg(static_cast<int>(std::lround(*st.weather.qnhHpa)));
            line2 = wxBits.join(" ");
        }

        const QFontMetrics fm1(titleFont);
        const QFontMetrics fm2(detailFont);
        const int boxW = std::max(fm1.horizontalAdvance(line1), line2.isEmpty() ? 0 : fm2.horizontalAdvance(line2)) + 10;
        const int boxH = line2.isEmpty() ? 16 : 28;
        QRectF tagRect(pt.x() + 10.0, pt.y() - boxH * 0.5, boxW, boxH);
        for (const QPointF& corner : {tagRect.topLeft(),
                                      QPointF(pt.x() - 10.0 - boxW, pt.y() - boxH * 0.5),
                                      QPointF(pt.x() - boxW * 0.5, pt.y() + 12.0),
                                      QPointF(pt.x() - boxW * 0.5, pt.y() - 12.0 - boxH)}) {
            const QRectF candidate(corner, tagRect.size());
            if (QRectF(rect()).contains(candidate) &&
                std::none_of(taken.cbegin(), taken.cend(),
                             [&candidate](const QRectF& r) { return r.intersects(candidate); })) {
                tagRect = candidate;
                break;
            }
        }
        taken << tagRect;

        p.setPen(QPen(isHi ? QColor("#d97706") : catCol, 1.2));
        p.setBrush(lightBg ? QColor(255, 255, 255, 238) : QColor(8, 22, 42, 225));
        p.drawRoundedRect(tagRect, 2.5, 2.5);

        p.setFont(titleFont);
        p.setPen(lightBg ? QColor("#0f172a") : QColor("#f8fafc"));
        p.drawText(QPointF(tagRect.left() + 5, tagRect.top() + 12), line1);

        if (!line2.isEmpty()) {
            p.setFont(detailFont);
            p.setPen(lightBg ? QColor("#0f172a") : QColor("#e2e8f0"));
            p.drawText(QPointF(tagRect.left() + 5, tagRect.top() + 24), line2);
        }
    }

    p.restore();
}

void FlightWeatherMapWidget::drawFlownRoutes(QPainter& p) const {
    p.save();
    const bool lightBg = isLightMapBackground();
    const QColor line = lightBg ? QColor("#0a56b8") : QColor("#6bb2ff");
    for (const FlownRoute& r : m_flownRoutes) {
        if (r.icaoA == r.icaoB) continue;
        const QPolygonF arc = greatCircleOnScreen(r.latA, r.lonA, r.latB, r.lonB);
        const double width = 1.6 + 0.5 * std::min(r.flights - 1, 8);
        p.setPen(QPen(lightBg ? QColor(255, 255, 255, 200) : QColor(0, 0, 0, 150), width + 2.0));
        p.drawPolyline(arc);
        p.setPen(QPen(line, width));
        p.drawPolyline(arc);
    }
    p.setFont(mapMonoFont(8.5, true));
    const QFontMetrics fm(p.font());
    p.setPen(QPen(lightBg ? QColor(Qt::white) : QColor("#071426"), 1.5));
    p.setBrush(line);
    for (const VisitedAirport& a : m_visited) p.drawEllipse(latLonToScreen(a.lat, a.lon), 4.5, 4.5);
    QList<QRectF> taken; // the busiest airports get their name first
    for (const VisitedAirport& a : m_visited) {
        const QPointF pt = latLonToScreen(a.lat, a.lon);
        const QRectF pill(pt.x() + 7.0, pt.y() - 7.0, fm.horizontalAdvance(a.icao) + 6.0, 14.0);
        if (std::any_of(taken.cbegin(), taken.cend(), [&](const QRectF& r) { return r.intersects(pill); })) continue;
        taken << pill;
        p.setPen(Qt::NoPen);
        p.setBrush(lightBg ? QColor(255, 255, 255, 220) : QColor(7, 20, 38, 205));
        p.drawRoundedRect(pill, 2.0, 2.0);
        p.setPen(lightBg ? QColor("#1e293b") : QColor("#e2e8f0"));
        p.drawText(QPointF(pill.left() + 3.0, pill.top() + 10.5), a.icao);
    }
    p.restore();
}

void FlightWeatherMapWidget::drawFlownTrack(QPainter& p) const {
    if (m_track.size() < 2) return;
    p.save();
    const bool lightBg = isLightMapBackground();

    const double worldSize = 256.0 * std::pow(2.0, m_zoom);
    QList<QPolygonF> segments;
    QPolygonF path;
    for (qsizetype i = 0; i < m_track.size(); ++i) {
        const auto& t = m_track[i];
        if (i > 0 && isTrackTeleportJump(m_track[i - 1], t.latitude, t.longitude, t.epochSec)) {
            if (path.size() >= 2) segments << path;
            path.clear();
        }
        QPointF pt = latLonToScreen(t.latitude, t.longitude);
        if (!path.isEmpty()) pt.rx() -= std::round((pt.x() - path.last().x()) / worldSize) * worldSize;
        path << pt;
    }
    if (path.size() >= 2) segments << path;

    p.setBrush(Qt::NoBrush);
    for (const QPolygonF& seg : std::as_const(segments)) {
        p.setPen(QPen(lightBg ? QColor(255, 255, 255, 210) : QColor(0, 0, 0, 150), 4.2, Qt::SolidLine, Qt::RoundCap));
        p.drawPolyline(seg);
        p.setPen(QPen(lightBg ? QColor("#059669") : QColor("#33ff66"), 2.4, Qt::SolidLine, Qt::RoundCap));
        p.drawPolyline(seg);
    }
    p.restore();
}

QStringList FlightWeatherMapWidget::aircraftTagLines() const {
    const int altFl = static_cast<int>(std::lround(m_aircraft.altitudeMslFt / 100.0));
    const QString altTxt = m_aircraft.altitudeMslFt >= 10000.0
        ? QString("FL%1").arg(altFl, 3, 10, QChar('0'))
        : QString("%1FT").arg(static_cast<int>(std::lround(m_aircraft.altitudeMslFt)));
    const QChar vsArrow = m_aircraft.verticalSpeedFpm > 150.0 ? '^'
                        : (m_aircraft.verticalSpeedFpm < -150.0 ? 'v' : '=');
    const QString name = m_aircraftLabel.isEmpty() ? "X-PLANE" : m_aircraftLabel;
    return {m_replay ? name : QString("%1 [%2]").arg(name, toString(m_progress.phase)),
            QString("%1%2 %3KT").arg(altTxt).arg(vsArrow)
                                .arg(static_cast<int>(std::lround(m_aircraft.groundSpeedKts)))};
}

QRectF FlightWeatherMapWidget::aircraftTagRect() const {
    const QPointF acPt = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude);
    const QFontMetrics fm(mapMonoFont(8.5, true));
    int textW = 0;
    for (const QString& line : aircraftTagLines()) textW = std::max(textW, fm.horizontalAdvance(line));
    return QRectF(acPt.x() + 14.0, acPt.y() - 26.0, textW + 12, 29.0);
}

void FlightWeatherMapWidget::drawAircraftAndRings(QPainter& p) const {
    if (!m_aircraft.valid) return;
    p.save();

    const bool lightBg = isLightMapBackground();
    const double nmPx = mercator::nmPerPixelAtLat(m_aircraft.latitude, m_zoom);
    const QPointF acPt = latLonToScreen(m_aircraft.latitude, m_aircraft.longitude);

    // Auto-scaled tactical range rings around aircraft
    const double targetRingPx = std::min(width(), height()) * 0.22;
    const double rawNm = targetRingPx * nmPx;
    int ringNm = 10;
    for (int candidate : {2, 5, 10, 20, 25, 50, 100, 150, 250}) {
        ringNm = candidate;
        if (candidate >= rawNm * 0.75) break;
    }

    p.setFont(mapMonoFont(8.0, true));
    const QColor ringCol = lightBg ? QColor(10, 36, 106, 115) : QColor(125, 211, 252, 95);
    for (int mult : {1, 2}) {
        const double rPx = (ringNm * mult) / nmPx;
        if (rPx < 28.0 || rPx > std::max(width(), height())) continue;
        p.setPen(QPen(ringCol, 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(acPt, rPx, rPx);
        p.setPen(lightBg ? QColor("#0a246a") : QColor("#7dd3fc"));
        p.drawText(QPointF(acPt.x() + 4, acPt.y() - rPx + 11), QString("%1 NM").arg(ringNm * mult));
    }

    // 2-minute ground-track velocity leader line
    if (m_aircraft.groundSpeedKts >= 20.0) {
        const double dist2MinNm = (m_aircraft.groundSpeedKts / 60.0) * 2.0;
        const double lenPx = std::clamp(dist2MinNm / nmPx, 18.0, 140.0);
        const double trkRad = geo::toRad(m_aircraft.trackTrueDeg);
        const QPointF tip(acPt.x() + std::sin(trkRad) * lenPx,
                          acPt.y() - std::cos(trkRad) * lenPx);
        p.setPen(QPen(lightBg ? QColor("#0a246a") : QColor("#38bdf8"), 1.8, Qt::DashLine));
        p.drawLine(acPt, tip);
    }

    // Rotated private-jet silhouette
    p.save();
    p.translate(acPt);
    p.rotate(m_aircraft.headingTrueDeg);

    QPolygonF jet;
    jet << QPointF(0.0, -12.0)
        << QPointF(2.2, -4.2)
        << QPointF(11.0, 2.0)
        << QPointF(11.0, 4.4)
        << QPointF(2.2, 1.8)
        << QPointF(1.7, 7.8)
        << QPointF(5.5, 10.4)
        << QPointF(5.5, 11.8)
        << QPointF(0.0, 10.0)
        << QPointF(-5.5, 11.8)
        << QPointF(-5.5, 10.4)
        << QPointF(-1.7, 7.8)
        << QPointF(-2.2, 1.8)
        << QPointF(-11.0, 4.4)
        << QPointF(-11.0, 2.0)
        << QPointF(-2.2, -4.2);

    p.setPen(QPen(lightBg ? Qt::white : QColor("#000000"), 1.6));
    p.setBrush(lightBg ? QColor("#0a246a") : QColor("#facc15"));
    p.drawPolygon(jet);
    p.restore();

    // ATC Radar Data Tag
    const QStringList tag = aircraftTagLines();
    const QRectF box = aircraftTagRect();
    p.setFont(mapMonoFont(8.5, true));

    p.setPen(QPen(QColor("#facc15"), 1.3));
    p.setBrush(QColor(5, 16, 32, 235));
    p.drawRoundedRect(box, 3.0, 3.0);
    p.setPen(QColor("#facc15"));
    p.drawText(QPointF(box.left() + 6, box.top() + 12), tag[0]);
    p.setPen(QColor("#33ff66"));
    p.drawText(QPointF(box.left() + 6, box.top() + 24), tag[1]);

    p.restore();
}

void FlightWeatherMapWidget::drawHudOverlays(QPainter& p) const {
    p.save();
    const bool lightBg = isLightMapBackground();
    const double nmPx = currentNmPerPixel();

    // Top-left Mission & X-Plane Weather Source HUD
    const QString hdr = m_missionLabel.isEmpty() ? QStringLiteral("NO MISSION SELECTED") : m_missionLabel;
    const QString sub = m_replay ? QString("RECORDED FLIGHT")
        : m_planning ? (m_weatherSourceLabel.isEmpty() ? QString("AIRPORT WEATHER NOT FETCHED") : m_weatherSourceLabel)
        : m_weatherSourceLabel.isEmpty()
        ? QString("X-PLANE: %1 | RADAR CELLS: %2").arg(toString(m_linkState)).arg(m_radarCells.size())
        : QString("%1 | RADAR CELLS: %2").arg(m_weatherSourceLabel).arg(m_radarCells.size());
    QString fcst, note;
    const QString layerName = m_layerInfo->fullName(m_layerLevel).toUpper();
    if (m_showForecast && m_forecast) {
        fcst = showsField() && !m_field
            ? "NO FILE FROM X-PLANE FOR: " + layerName
            : layerName + ", REAL-WORLD FORECAST FROM X-PLANE FOR " + m_forecast->validUtc.toString("dd MMM HH:mm").toUpper() + "Z";
        note = m_forecastNote;
    } else if (m_showForecast && !m_forecastNote.isEmpty()) {
        fcst = "NO FORECAST: " + m_forecastNote;
    }

    p.setFont(mapMonoFont(8.5, true));
    const QFontMetrics fmB(p.font());
    const QFont subFont = mapMonoFont(8.5, false);
    const QFontMetrics fmS(subFont);
    const int maxTextW = width() - 36;
    QStringList lines{sub};
    if (!fcst.isEmpty()) lines << fcst;
    if (!note.isEmpty()) { // behind the forecast, or below it on a narrow map
        if (fmS.horizontalAdvance(fcst + " | " + note) <= maxTextW) lines.last() += " | " + note;
        else lines << note;
    }
    int textW = fmB.horizontalAdvance(hdr);
    for (QString& line : lines) {
        line = fmS.elidedText(line, Qt::ElideRight, maxTextW);
        textW = std::max(textW, fmS.horizontalAdvance(line));
    }
    const QRectF hudRect(8, 8, std::min(maxTextW, textW) + 16, 21 + 13 * lines.size());

    p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1.0));
    p.setBrush(lightBg ? QColor(255, 255, 255, 236) : QColor(6, 18, 36, 222));
    p.drawRoundedRect(hudRect, 3.0, 3.0);

    p.setPen(lightBg ? QColor("#0a246a") : QColor("#f8fafc"));
    p.drawText(QPointF(hudRect.left() + 8, hudRect.top() + 14), hdr);
    p.setFont(subFont);
    p.setPen(lightBg ? QColor("#0f172a") : QColor("#e2e8f0"));
    for (int i = 0; i < lines.size(); ++i) p.drawText(QPointF(hudRect.left() + 8, hudRect.top() + 27 + 13 * i), lines[i]);

    // Top-right Live Aircraft Wind & Atmosphere Box
    if (m_aircraft.valid && !m_replay) {
        const QString w1 = QString("XP WIND %1/%2 KT")
                               .arg(static_cast<int>(std::lround(m_aircraft.windDirTrueDeg)), 3, 10, QChar('0'))
                               .arg(static_cast<int>(std::lround(m_aircraft.windSpeedKts)));
        const QString w2 = QString("OAT %1 C | Q%2")
                               .arg(m_aircraft.ambientTempC, 0, 'f', 1)
                               .arg(static_cast<int>(std::lround(m_aircraft.qnhHpa)));
        p.setFont(mapMonoFont(8.5, true));
        const int wBoxW = std::max(fmB.horizontalAdvance(w1), fmB.horizontalAdvance(w2)) + 42;
        const QRectF wRect(width() - wBoxW - 8, 8, wBoxW, 36);
        p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1.0));
        p.setBrush(lightBg ? QColor(255, 255, 255, 236) : QColor(6, 18, 36, 222));
        p.drawRoundedRect(wRect, 3.0, 3.0);

        const QPointF arrowCenter(wRect.left() + 18, wRect.center().y());
        p.save();
        p.translate(arrowCenter);
        p.rotate(m_aircraft.windDirTrueDeg + 180.0);
        p.setPen(QPen(lightBg ? QColor("#0a246a") : QColor("#38bdf8"), 2.0));
        p.drawLine(QPointF(0, 9), QPointF(0, -9));
        p.drawLine(QPointF(0, -9), QPointF(-4, -3));
        p.drawLine(QPointF(0, -9), QPointF(4, -3));
        p.restore();

        p.setPen(lightBg ? QColor("#0a246a") : QColor("#38bdf8"));
        p.drawText(QPointF(wRect.left() + 34, wRect.top() + 14), w1);
        p.setFont(subFont);
        p.setPen(lightBg ? QColor("#334155") : QColor("#e2e8f0"));
        p.drawText(QPointF(wRect.left() + 34, wRect.top() + 28), w2);
    }

    // Bottom-left NM Scale Bar + OpenStreetMap Attribution
    int barNm = 10;
    for (int candidate : {1, 2, 5, 10, 20, 50, 100, 200, 500}) {
        barNm = candidate;
        if (candidate / nmPx >= 55.0) break;
    }
    const double barPx = std::min(160.0, barNm / nmPx);
    const QRectF scalePill(8, height() - 30, barPx + 16, 22);
    p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1.0));
    p.setBrush(lightBg ? QColor(255, 255, 255, 230) : QColor(6, 18, 36, 215));
    p.drawRoundedRect(scalePill, 3.0, 3.0);

    const QPointF barOrigin(scalePill.left() + 8, scalePill.bottom() - 5);
    p.setPen(QPen(lightBg ? QColor("#0f172a") : QColor("#e2e8f0"), 1.8));
    p.drawLine(barOrigin, QPointF(barOrigin.x() + barPx, barOrigin.y()));
    p.drawLine(barOrigin, QPointF(barOrigin.x(), barOrigin.y() - 4));
    p.drawLine(QPointF(barOrigin.x() + barPx, barOrigin.y()), QPointF(barOrigin.x() + barPx, barOrigin.y() - 4));
    p.setFont(mapMonoFont(7.8, true));
    p.drawText(QPointF(barOrigin.x() + 3, barOrigin.y() - 5), QString("%1 NM").arg(barNm));

    double nextBottomLeftX = scalePill.right() + 6.0;
    if (m_basemapStyle != MapBasemapStyle::TacticalOffline) {
        const QString attr = QString(QChar(0x00A9)) + " OpenStreetMap contributors";
        p.setFont(mapMonoFont(7.5, false));
        const int attrW = QFontMetrics(p.font()).horizontalAdvance(attr) + 12;
        const QRectF attrRect(nextBottomLeftX, height() - 28, attrW, 20);
        p.setPen(QPen(lightBg ? QColor("#94a3b8") : QColor("#1e3a5f"), 1.0));
        p.setBrush(lightBg ? QColor(255, 255, 255, 225) : QColor(6, 18, 36, 215));
        p.drawRoundedRect(attrRect, 2.5, 2.5);
        p.setPen(lightBg ? QColor("#334155") : QColor("#94a3b8"));
        p.drawText(QPointF(attrRect.left() + 6, attrRect.top() + 13.5), attr);
        nextBottomLeftX = attrRect.right() + 6.0;
    }

    // Bottom-right legend: station flight categories (dots) and radar rain intensity (squares)
    struct LegendEntry { const char* label; QColor color; bool square; bool striped = false; };
    const LegendEntry entries[] = {
        {"VFR",  flightCategoryColor("VFR", lightBg), false},
        {"MVFR", flightCategoryColor("MVFR", lightBg), false},
        {"IFR",  flightCategoryColor("IFR", lightBg), false},
        {"LIFR", flightCategoryColor("LIFR", lightBg), false},
        {"RAIN LGT", precipRadarColor(0.10, 255), true},
        {"MOD", precipRadarColor(0.30, 255), true},
        {"HVY", precipRadarColor(0.60, 255), true},
        {"EXT", precipRadarColor(0.90, 255), true},
        {"FORECAST", precipRadarColor(0.10, 255), true, true},
    };
    p.setFont(mapMonoFont(7.8, true));
    const QFontMetrics legFm(p.font());
    double legW = 8.0;
    const auto shown = std::span(entries).first(showsField() ? 4 : std::size(entries)); // a field has its own legend
    for (const auto& en : shown) legW += 11.0 + legFm.horizontalAdvance(QString::fromLatin1(en.label)) + 8.0;
    QRectF legRect(width() - legW - 8.0, height() - 30, legW, 22);
    if (legRect.left() <= nextBottomLeftX + 8.0) legRect.translate(0, -28); // a narrow map: above the other boxes
    if (legRect.left() >= 8.0) {
        p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1.0));
        p.setBrush(lightBg ? QColor(255, 255, 255, 232) : QColor(6, 18, 36, 220));
        p.drawRoundedRect(legRect, 3.0, 3.0);

        double x = legRect.left() + 8;
        const double cy = legRect.center().y();
        for (const auto& en : shown) {
            const QString label = QString::fromLatin1(en.label);
            p.setPen(Qt::NoPen);
            p.setBrush(en.color);
            if (en.striped) { // same stripes as drawForecast()
                p.setOpacity(0.35);
                p.drawRect(QRectF(x, cy - 4.0, 8.0, 8.0));
                p.setOpacity(1.0);
                p.drawPolygon(QPolygonF({{x, cy + 4.0}, {x, cy}, {x + 4.0, cy - 4.0}, {x + 8.0, cy - 4.0}}));
            } else if (en.square) p.drawRect(QRectF(x, cy - 4.0, 8.0, 8.0));
            else p.drawEllipse(QPointF(x + 4, cy), 4.0, 4.0);
            p.setPen(lightBg ? QColor("#0f172a") : QColor("#e2e8f0"));
            p.drawText(QPointF(x + 11, cy + 3.5), label);
            x += 11.0 + legFm.horizontalAdvance(label) + 8.0;
        }
    }
    if (showsField() && m_field) drawFieldLegend(p, legRect.top() - 28.0);

    p.restore();
}

// Above the other boxes at the bottom right: name, unit and the colour of each range
void FlightWeatherMapWidget::drawFieldLegend(QPainter& p, double top) const {
    const bool lightBg = isLightMapBackground();
    const QString title = QString("%1 (%2)").arg(m_layerInfo->name, m_layerInfo->unit).toUpper();
    p.setFont(mapMonoFont(7.8, true));
    const QFontMetrics fm(p.font());
    double w = 8.0 + fm.horizontalAdvance(title) + 10.0;
    for (const LayerBand& b : m_layerInfo->bands) {
        if (b.argb) w += 15.0 + fm.horizontalAdvance(b.label.toUpper()) + 8.0;
    }
    const QRectF box(width() - w - 8.0, top, w, 22);
    p.setPen(QPen(lightBg ? QColor("#64748b") : QColor("#1e3a5f"), 1.0));
    p.setBrush(lightBg ? QColor(255, 255, 255, 232) : QColor(6, 18, 36, 220));
    p.drawRoundedRect(box, 3.0, 3.0);

    const QColor text = lightBg ? QColor("#0f172a") : QColor("#e2e8f0");
    const double cy = box.center().y();
    double x = box.left() + 8.0;
    p.setPen(text);
    p.drawText(QPointF(x, cy + 3.5), title);
    x += fm.horizontalAdvance(title) + 10.0;
    for (const LayerBand& b : m_layerInfo->bands) {
        if (!b.argb) continue;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor::fromRgb(b.argb));
        p.drawRect(QRectF(x, cy - 5.0, 12.0, 10.0));
        p.setPen(text);
        p.drawText(QPointF(x + 15.0, cy + 3.5), b.label.toUpper());
        x += 15.0 + fm.horizontalAdvance(b.label.toUpper()) + 8.0;
    }
}

QAction* addMapToggle(QMenu* menu, FlightWeatherMapWidget* map, const QString& text, void (FlightWeatherMapWidget::*setShown)(bool)) {
    QAction* action = menu->addAction(text);
    action->setCheckable(true);
    action->setChecked(true);
    QObject::connect(action, &QAction::toggled, map, setShown);
    return action;
}

void addMapToggles(QMenu* menu, FlightWeatherMapWidget* map) {
    addMapToggle(menu, map, "Weather Stations", &FlightWeatherMapWidget::setShowWeatherStations);
    addMapToggle(menu, map, "Wind Barbs", &FlightWeatherMapWidget::setShowWindBarbs);
    addMapToggle(menu, map, "Waypoints", &FlightWeatherMapWidget::setShowWaypoints);
}

void addMapStyles(QMenu* menu, FlightWeatherMapWidget* map) {
    auto* maps = new QActionGroup(menu);
    const std::pair<const char*, MapBasemapStyle> styles[] = {{"OpenStreetMap", MapBasemapStyle::OsmStandard},
                                                              {"OpenStreetMap, Dark", MapBasemapStyle::OsmDarkRadar},
                                                              {"Plain Grid (Offline)", MapBasemapStyle::TacticalOffline}};
    for (const auto& [name, style] : styles) {
        QAction* action = maps->addAction(menu->addAction(name));
        action->setCheckable(true);
        action->setChecked(style == map->basemapStyle());
        QObject::connect(action, &QAction::triggered, map, [map, style = style]() { map->setBasemapStyle(style); });
    }
}

} // namespace apron
