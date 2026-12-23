#pragma once

#include "domain/FlightTracking.h"
#include "domain/Models.h"
#include "domain/FlightStatistics.h"
#include "services/OsmTileProvider.h"
#include "services/XPlaneClient.h"
#include "services/XPlaneForecastReader.h"

#include <QCache>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <optional>

class QAction;
class QMenu;

namespace apron {

enum class MapBasemapStyle {
    OsmStandard = 0,
    OsmDarkRadar,
    TacticalOffline
};

struct MapParkingMarker {
    QString airportIcao;
    ParkingSpot spot;
    bool selected = false;
    bool isDeparture = false;
};

/**
 * Pure QPainter Web Mercator (EPSG:3857) OpenStreetMap moving map & X-Plane weather radar display.
 * Renders OpenStreetMap slippy tiles with progressive parent-tile fallback, X-Plane RADR volumetric
 * cloud/precipitation cells, the coarser world-wide forecast beyond them, route & vicinity METAR stations with flight categories and wind barbs,
 * planned route, alternate leg, flown track, and live aircraft.
 */
class FlightWeatherMapWidget : public QWidget {
    Q_OBJECT
public:
    explicit FlightWeatherMapWidget(OsmTileProvider* tileProvider, QWidget* parent = nullptr);

    void setMissionRoute(
        const QString& missionLabel,
        const QString& aircraftLabel,
        const QList<RouteNode>& routeNodes,
        const Airport* alternateAirport,
        const RouteProgress& progress
    );
    void setLinkStatus(XPlaneLinkState state, const QString& weatherSourceLabel);
    void setAircraftState(const XPlaneAircraftState& state);
    void setFlightTrack(const QList<TrackPoint>& track);
    // A recorded flight: without what the track does not hold (phase, temperature, pressure, radar).
    void setReplay(bool replay) { m_replay = replay; }
    // A flight being planned: without the link to X-Plane and the radar.
    void setPlanning(bool planning) { m_planning = planning; }
    void setRadarCells(const QList<XPlaneRadarCell>& cells);
    // Drawn everywhere the live radar does not reach. The note says why there is none, or warns about it.
    void setForecast(const WeatherForecastPtr& forecast, const QString& note = {});
    // What to draw from the forecast. The field holds the values of the layers that do not continue the
    // live radar; null when X-Plane has no file for it.
    void setWeatherLayer(WeatherLayer layer, int level = 0, const WeatherFieldPtr& field = {});
    void setWeatherStations(const QList<RouteWeatherStation>& stations);
    void setParkingSpots(const QList<MapParkingMarker>& spots);
    // All flown routes together, wider for more flights.
    void setFlownRoutes(const QList<FlownRoute>& routes);
    void setHighlightedStation(const QString& icao);

    void setFollowAircraft(bool follow);
    bool followAircraft() const { return m_followAircraft; }

    void setBasemapStyle(MapBasemapStyle style);
    MapBasemapStyle basemapStyle() const { return m_basemapStyle; }

    void setShowRadarLayer(bool show);
    void setShowForecast(bool show);
    void setShowWeatherStations(bool show);
    void setShowWindBarbs(bool show);
    void setShowWaypoints(bool show);
    void setShowParkingSpots(bool show);

    void fitToRoute();
    void centerOnLatLon(double latDeg, double lonDeg);
    void zoomIn();
    void zoomOut();

    QPointF latLonToScreen(double latDeg, double lonDeg) const;

signals:
    void followAircraftToggled(bool following);
    void stationClicked(const QString& icao);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    double currentNmPerPixel() const;
    QPolygonF greatCircleOnScreen(double latA, double lonA, double latB, double lonB) const;
    QStringList aircraftTagLines() const;
    QRectF aircraftTagRect() const;
    void screenToLatLon(const QPointF& pt, double& outLatDeg, double& outLonDeg) const;
    bool isLightMapBackground() const;

    const QPixmap* lookupOrDecodeTile(int z, int x, int y, bool requestNetwork, bool darkFilter);
    const QPixmap* cacheTile(int z, int x, int y, const QImage& img, bool darkFilter);
    void drawOsmTiles(QPainter& p);
    void drawGraticule(QPainter& p) const;
    void drawRadarWeatherCells(QPainter& p);
    void drawForecast(QPainter& p);
    void paintRainAndClouds(QImage& image) const;
    void paintField(QImage& image) const;
    void drawFieldWindBarbs(QPainter& p) const;
    void drawFieldLegend(QPainter& p, double top) const;
    bool showsField() const { return m_showForecast && !m_layerInfo->continuesRadar(); }
    bool showsRadar() const { return m_showRadar && !showsField(); }
    QRectF liveRadarArea() const; // on screen; empty without a live radar picture
    QString viewKey() const;      // changes whenever map layers must be redrawn
    void drawPlannedRoute(QPainter& p) const;
    void drawParkingSpots(QPainter& p) const;
    void drawWeatherStations(QPainter& p) const;
    void drawWindBarb(QPainter& p, const QPointF& center, int windDirDeg, int windSpeedKts, const QColor& color) const;
    void drawFlownTrack(QPainter& p) const;
    void drawFlownRoutes(QPainter& p) const;
    bool hasRoute() const { return !m_routeNodes.isEmpty() || !m_flownRoutes.isEmpty(); }
    void drawAircraftAndRings(QPainter& p) const;
    void drawHudOverlays(QPainter& p) const;
    QString buildHoverTooltip(const QPointF& pos) const;

    OsmTileProvider* m_tileProvider = nullptr;
    using TileKey = QPair<QPair<int, bool>, QPair<int, int>>; // zoom and dark, x and y
    QCache<TileKey, QPixmap> m_pixmapCache{256};              // 256 KB each; a 4K screen shows about 150

    QString m_missionLabel;
    QString m_aircraftLabel;
    QString m_weatherSourceLabel;
    XPlaneLinkState m_linkState = XPlaneLinkState::Disconnected;

    QList<RouteNode> m_routeNodes;
    std::optional<Airport> m_alternateAirport;
    RouteProgress m_progress;
    XPlaneAircraftState m_aircraft;
    QList<TrackPoint> m_track;
    bool m_replay = false;
    bool m_planning = false;
    QList<XPlaneRadarCell> m_radarCells;
    QImage m_radarLayer;      // rendered cells, reused until the cells or the view change
    QString m_radarLayerView;
    WeatherForecastPtr m_forecast;
    const WeatherLayerInfo* m_layerInfo = &weatherLayers().first();
    int m_layerLevel = 0;
    WeatherFieldPtr m_field;
    QString m_forecastNote;
    QImage m_forecastLayer;
    QString m_forecastLayerView;
    QList<RouteWeatherStation> m_stations;
    QList<MapParkingMarker> m_parkingSpots;
    struct VisitedAirport {
        QString icao;
        double lat = 0.0, lon = 0.0;
        int flights = 0; // that began or ended there
    };
    QList<FlownRoute> m_flownRoutes;
    QList<VisitedAirport> m_visited; // the most used first
    QString m_highlightedIcao;

    double m_centerLat = 48.8;
    double m_centerLon = 6.0;
    double m_zoom = 6.0; // Web Mercator zoom (2.0 .. 15.0)
    bool m_hasFittedInitial = false;

    MapBasemapStyle m_basemapStyle = MapBasemapStyle::OsmStandard;
    bool m_followAircraft = true;
    bool m_showRadar = true;
    bool m_showForecast = true;
    bool m_showStations = true;
    bool m_showWindBarbs = true;
    bool m_showWaypoints = true;
    bool m_showParkingSpots = true;

    bool m_dragging = false;
    QPoint m_lastDragPos;
    QPoint m_pressPos;
};

// Entries of a "Show on Map" menu: the airports with their weather, wind barbs and waypoints; the map styles.
void addMapToggles(QMenu* menu, FlightWeatherMapWidget* map);
void addMapStyles(QMenu* menu, FlightWeatherMapWidget* map);
QAction* addMapToggle(QMenu* menu, FlightWeatherMapWidget* map, const QString& text, void (FlightWeatherMapWidget::*setShown)(bool));

} // namespace apron
