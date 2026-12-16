#include "OsmTileProvider.h"
#include "domain/AppInfo.h"
#include "domain/Geo.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace apron {

namespace mercator {

double clampLat(double latDeg) {
    return std::clamp(latDeg, -kMaxLatDeg, kMaxLatDeg);
}

double normalizeLon(double lonDeg) {
    double lon = std::fmod(lonDeg + 180.0, 360.0);
    if (lon < 0.0) lon += 360.0;
    return lon - 180.0;
}

double lonToWorldPx(double lonDeg, double zoom) {
    const double worldSize = 256.0 * std::pow(2.0, zoom);
    return ((normalizeLon(lonDeg) + 180.0) / 360.0) * worldSize;
}

double latToWorldPy(double latDeg, double zoom) {
    const double latRad = geo::toRad(clampLat(latDeg));
    const double worldSize = 256.0 * std::pow(2.0, zoom);
    const double mercY = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / geo::kPi) * 0.5;
    return mercY * worldSize;
}

double worldPxToLon(double px, double zoom) {
    const double worldSize = 256.0 * std::pow(2.0, zoom);
    return normalizeLon((px / worldSize) * 360.0 - 180.0);
}

double worldPyToLat(double py, double zoom) {
    const double worldSize = 256.0 * std::pow(2.0, zoom);
    const double n = geo::kPi - (2.0 * geo::kPi * py) / worldSize;
    const double latRad = std::atan(0.5 * (std::exp(n) - std::exp(-n)));
    return clampLat(geo::toDeg(latRad));
}

int wrapTileX(int x, int z) {
    const int n = 1 << std::clamp(z, 0, 20);
    int r = x % n;
    if (r < 0) r += n;
    return r;
}

int lonToTileX(double lonDeg, int z) {
    const int n = 1 << std::clamp(z, 0, 20);
    const int x = static_cast<int>(std::floor(((normalizeLon(lonDeg) + 180.0) / 360.0) * n));
    return std::clamp(x, 0, n - 1);
}

int latToTileY(double latDeg, int z) {
    const int n = 1 << std::clamp(z, 0, 20);
    const double latRad = geo::toRad(clampLat(latDeg));
    const double yFrac = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / geo::kPi) * 0.5;
    const int y = static_cast<int>(std::floor(yFrac * n));
    return std::clamp(y, 0, n - 1);
}

double nmPerPixelAtLat(double latDeg, double zoom) {
    const double cosLat = std::max(0.05, std::cos(geo::toRad(clampLat(latDeg))));
    const double worldSize = 256.0 * std::pow(2.0, zoom);
    // Earth equatorial circumference = 360 * 60 = 21600 NM
    return (21600.0 * cosLat) / worldSize;
}

double zoomForNmPerPixel(double latDeg, double targetNmPerPixel) {
    const double cosLat = std::max(0.05, std::cos(geo::toRad(clampLat(latDeg))));
    const double nmPx = std::max(0.005, targetNmPerPixel);
    const double worldSize = (21600.0 * cosLat) / nmPx;
    const double z = std::log2(std::max(256.0, worldSize) / 256.0);
    return std::clamp(z, static_cast<double>(kMinZoom), static_cast<double>(kMaxZoom));
}

} // namespace mercator

namespace {
constexpr int kMaxConcurrentRequests = 2; // OSM Tile Usage Policy max 2 connections
constexpr int kMaxQueueDepth = 64;
constexpr qint64 kCacheFreshDays = 21;
constexpr int kRetryAfterNetworkErrorMs = 20 * 1000;
constexpr int kRetryAfterServerRefusalMs = 10 * 60 * 1000; // be gentle with the volunteer-run servers
} // namespace

OsmTileProvider::OsmTileProvider(const QString& cacheDirectory, QObject* parent)
    : QObject(parent),
      m_cacheDir(cacheDirectory),
      m_networkEnabled(qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("offscreen")),
      m_nam(new QNetworkAccessManager(this)),
      m_retryTimer(new QTimer(this)) {
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &OsmTileProvider::retryPossible);
    if (!m_cacheDir.isEmpty()) {
        QDir().mkpath(m_cacheDir);
    }
}

QString OsmTileProvider::tileCacheFilePath(int z, int x, int y) const {
    return QString("%1/%2/%3/%4.png").arg(m_cacheDir).arg(z).arg(x).arg(y);
}

QByteArray OsmTileProvider::cachedTileBytes(int z, int x, int y) const {
    if (m_cacheDir.isEmpty() || z < mercator::kMinZoom || z > mercator::kMaxZoom) return {};
    const int n = 1 << z;
    if (y < 0 || y >= n) return {};
    const int wx = mercator::wrapTileX(x, z);

    const QString path = tileCacheFilePath(z, wx, y);
    QFile f(path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return {};
    const QByteArray data = f.readAll();
    // Basic PNG signature check (\x89PNG)
    if (data.size() < 64 || !data.startsWith("\x89PNG")) return {};
    return data;
}

QByteArray OsmTileProvider::tileBytesOrRequest(int z, int x, int y) {
    if (z < mercator::kMinZoom || z > mercator::kMaxZoom) return {};
    const int n = 1 << z;
    if (y < 0 || y >= n) return {};
    const int wx = mercator::wrapTileX(x, z);

    const QString path = tileCacheFilePath(z, wx, y);
    const QFileInfo fi(path);
    QByteArray existing;
    if (fi.exists() && fi.size() >= 64) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            existing = f.readAll();
            if (!existing.startsWith("\x89PNG")) existing.clear();
        }
        const qint64 ageDays = fi.lastModified().daysTo(QDateTime::currentDateTimeUtc());
        if (!existing.isEmpty() && ageDays < kCacheFreshDays) {
            return existing;
        }
    }

    if (!m_networkEnabled) return existing;

    const OsmTileKey key{z, wx, y};
    if (m_inFlight.contains(key) || m_queuedSet.contains(key)) return existing;
    if (const auto it = m_retryAfterMs.constFind(key); it != m_retryAfterMs.constEnd()) {
        if (QDateTime::currentMSecsSinceEpoch() < *it) return existing;
        m_retryAfterMs.erase(it);
    }

    // Push newest requested tiles to front of queue (LIFO viewport priority) and cap queue size
    m_queue.prepend(key);
    m_queuedSet.insert(key);
    while (m_queue.size() > kMaxQueueDepth) {
        const OsmTileKey dropped = m_queue.takeLast();
        m_queuedSet.remove(dropped);
    }

    pumpQueue();
    return existing;
}

void OsmTileProvider::pumpQueue() {
    if (!m_networkEnabled) return;

    while (m_inFlight.size() < kMaxConcurrentRequests && !m_queue.isEmpty()) {
        const OsmTileKey key = m_queue.takeFirst();
        m_queuedSet.remove(key);

        const QUrl url(QString("https://tile.openstreetmap.org/%1/%2/%3.png")
                           .arg(key.z).arg(key.x).arg(key.y));
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      kUserAgent);
        req.setRawHeader("Accept", "image/png");
        req.setTransferTimeout(15000);

        QNetworkReply* reply = m_nam->get(req);
        m_inFlight.insert(key, reply);

        connect(reply, &QNetworkReply::finished, this, [this, key, reply]() {
            m_inFlight.remove(key);
            reply->deleteLater();

            if (reply->error() == QNetworkReply::NoError) {
                const QByteArray body = reply->readAll();
                if (body.size() >= 64 && body.startsWith("\x89PNG")) {
                    if (!m_cacheDir.isEmpty()) {
                        const QString filePath = tileCacheFilePath(key.z, key.x, key.y);
                        QDir().mkpath(QFileInfo(filePath).absolutePath());
                        QSaveFile sf(filePath);
                        if (sf.open(QIODevice::WriteOnly)) {
                            sf.write(body);
                            sf.commit();
                        }
                    }
                    emit tileReady(key.z, key.x, key.y, body);
                } else {
                    m_retryAfterMs.insert(key, QDateTime::currentMSecsSinceEpoch() + kRetryAfterServerRefusalMs);
                }
            } else {
                // An HTTP status means the server refused; anything else (offline, timeout) is transient.
                const bool refused = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
                m_retryAfterMs.insert(key, QDateTime::currentMSecsSinceEpoch() +
                                               (refused ? kRetryAfterServerRefusalMs : kRetryAfterNetworkErrorMs));
                if (!refused && !m_retryTimer->isActive()) m_retryTimer->start(kRetryAfterNetworkErrorMs + 500);
            }

            pumpQueue();
        });
    }
}

} // namespace apron
