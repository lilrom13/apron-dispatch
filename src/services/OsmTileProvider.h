#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace apron {

struct OsmTileKey {
    int z = 0;
    int x = 0;
    int y = 0;

    bool operator==(const OsmTileKey& o) const {
        return z == o.z && x == o.x && y == o.y;
    }
};

inline size_t qHash(const OsmTileKey& k, size_t seed = 0) noexcept {
    return ::qHash((static_cast<quint64>(k.z) << 44) ^
                   (static_cast<quint64>(k.x & 0x3FFFFF) << 22) ^
                   static_cast<quint64>(k.y & 0x3FFFFF), seed);
}

// ---- Pure Web Mercator (EPSG:3857) slippy-map projection math -------------------------------
namespace mercator {

constexpr int kMinZoom = 2;
constexpr int kMaxZoom = 15;
constexpr double kMaxLatDeg = 85.05112878;

double clampLat(double latDeg);
double normalizeLon(double lonDeg);

// Continuous world pixel coordinates at floating-point zoom (256 * 2^zoom world size).
double lonToWorldPx(double lonDeg, double zoom);
double latToWorldPy(double latDeg, double zoom);
double worldPxToLon(double px, double zoom);
double worldPyToLat(double py, double zoom);

// Slippy tile indices at integer zoom z (0 .. 2^z - 1).
int lonToTileX(double lonDeg, int z);
int latToTileY(double latDeg, int z);
int wrapTileX(int x, int z);

// Nautical miles per screen pixel at a given latitude and floating-point zoom.
double nmPerPixelAtLat(double latDeg, double zoom);
double zoomForNmPerPixel(double latDeg, double targetNmPerPixel);

} // namespace mercator

/**
 * OpenStreetMap slippy-tile downloader & persistent disk cache (tile.openstreetmap.org).
 * Complies with OSM's Tile Usage Policy:
 *  - Descriptive application User-Agent
 *  - Max 2 concurrent HTTP tile requests
 *  - Local persistent disk cache (>= 14-day freshness)
 * Pure QtCore + QtNetwork (zero QtGui/QtWidgets).
 */
class OsmTileProvider : public QObject {
    Q_OBJECT
public:
    explicit OsmTileProvider(const QString& cacheDirectory, QObject* parent = nullptr);

    QString cacheDirectory() const { return m_cacheDir; }
    void setNetworkEnabled(bool enabled) { m_networkEnabled = enabled; }
    bool isNetworkEnabled() const { return m_networkEnabled; }

    // Returns raw PNG bytes immediately if present in disk cache; otherwise queues an async fetch
    // (when network is enabled) and returns an empty QByteArray.
    QByteArray tileBytesOrRequest(int z, int x, int y);

    // Checks disk cache only without triggering a network download (used for parent-tile fallbacks).
    QByteArray cachedTileBytes(int z, int x, int y) const;

    QString tileCacheFilePath(int z, int x, int y) const;

signals:
    void tileReady(int z, int x, int y, const QByteArray& pngBytes);
    // Tiles that failed (e.g. no internet) may be requested again: repaint to do so.
    void retryPossible();

private:
    void pumpQueue();

    QString m_cacheDir;
    bool m_networkEnabled = true;
    QNetworkAccessManager* m_nam = nullptr;

    QList<OsmTileKey> m_queue;
    QSet<OsmTileKey> m_queuedSet;
    QHash<OsmTileKey, QPointer<QNetworkReply>> m_inFlight;
    QHash<OsmTileKey, qint64> m_retryAfterMs; // failed tiles, not requested again before this time
    QTimer* m_retryTimer = nullptr;
};

} // namespace apron
