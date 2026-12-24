#include "WeatherWebServer.h"
#include "DispatchController.h"
#include "KneeboardData.h"
#include "domain/ChartLink.h"
#include "domain/MissionStatus.h"
#include "domain/NavLog.h"
#include "domain/WeatherWords.h"
#include "domain/Language.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFont>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

// Outside the namespace, as Q_INIT_RESOURCE requires. The page is part of a static library.
static void initWebResources() { Q_INIT_RESOURCE(web); }

namespace apron {

namespace {

constexpr qint64 kWeatherRefreshMs = 10 * 1000;
constexpr qint64 kPeerActiveMs = 10 * 1000;
constexpr int kTileTimeoutMs = 12 * 1000;
constexpr int kMaxTrackPoints = 600;
constexpr qint64 kTrackEverySec = 10; // the page draws the last piece up to the aircraft itself
// Guessing the access code: after this many wrong ones a device has to wait.
constexpr int kMaxFailures = 10;
constexpr qint64 kFailureLockMs = 60 * 1000;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

HttpResponse plain(int status, const QString& text) {
    HttpResponse r;
    r.status = status;
    r.body = text.toUtf8();
    r.headers = {{"Cache-Control", "no-store"}};
    return r;
}

HttpResponse data(const QByteArray& contentType, const QByteArray& body, bool compressed = false) {
    HttpResponse r;
    r.contentType = contentType;
    r.body = body;
    r.headers = {{"Cache-Control", "no-store"}};
    if (compressed) r.headers.emplaceBack("Content-Encoding", "deflate");
    return r;
}

// zlib data as browsers expect it for "deflate": Qt puts the size in front.
QByteArray deflate(const QByteArray& raw) { return qCompress(raw, 3).mid(4); }

template <typename T>
QJsonValue optional(const std::optional<T>& v) { return v.has_value() ? QJsonValue(*v) : QJsonValue(); }

double rounded(double v, int decimals) {
    const double f = std::pow(10.0, decimals);
    return std::round(v * f) / f;
}

// The tablets ask every second, and a report stays for half an hour
QString inWords(const QString& raw) {
    static QHash<QString, QString> known;
    if (known.size() > 500) known.clear();
    auto it = known.constFind(raw);
    if (it == known.constEnd()) it = known.insert(raw, weatherInWords(raw).join('\n'));
    return *it;
}

QJsonObject weatherJson(const StationWeather& w) {
    return {{"category", w.flightCategory},
            {"metar", w.metarRaw},
            {"metarWords", inWords(w.metarRaw)},
            {"taf", w.tafRaw},
            {"tafWords", inWords(w.tafRaw)},
            {"observed", w.observedUtc},
            {"tempC", optional(w.tempC)},
            {"dewC", optional(w.dewpointC)},
            {"qnh", optional(w.qnhHpa)},
            {"windDir", optional(w.windDirDegTrue)},
            {"windVariable", w.windVariable},
            {"windKts", w.windSpeedKts},
            {"gustKts", optional(w.windGustKts)},
            {"visibility", w.visibility},
            {"ceilingFt", optional(w.ceilingFt)}};
}

QJsonObject gridJson(const ForecastGrid& g) {
    return {{"columns", g.columns}, {"rows", g.rows}, {"north", g.northLat}, {"west", g.westLon}, {"step", g.stepDeg}};
}

// Little-endian: float latitude, float longitude, uint16 base and top (100 ft), uint8 cloud and rain (0..255).
QByteArray radarBytes(const QList<XPlaneRadarCell>& cells) {
    QByteArray out;
    out.reserve(cells.size() * 14);
    const auto addFloat = [&out](double v) {
        const auto f = static_cast<float>(v);
        quint32 raw = 0;
        std::memcpy(&raw, &f, 4);
        raw = qToLittleEndian(raw);
        out.append(reinterpret_cast<const char*>(&raw), 4);
    };
    const auto addHundreds = [&out](double ft) {
        const quint16 raw = qToLittleEndian(static_cast<quint16>(std::clamp(ft / 100.0, 0.0, 65535.0)));
        out.append(reinterpret_cast<const char*>(&raw), 2);
    };
    const auto addRatio = [&out](double v) { out.append(static_cast<char>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0))); };
    for (const XPlaneRadarCell& c : cells) {
        addFloat(c.latitude);
        addFloat(c.longitude);
        addHundreds(c.cloudBaseFt);
        addHundreds(c.cloudTopFt);
        addRatio(c.cloudRatio);
        addRatio(c.precipRatio);
    }
    return out;
}

// Rain (0.1 mm/h per step, at most 25.5), then low, middle and high cloud in percent.
QByteArray forecastBytes(const WeatherForecast& f) {
    QByteArray out;
    const auto add = [&out](const ForecastGrid& grid, float scale) {
        for (const float v : grid.values) out.append(static_cast<char>(std::lround(std::clamp(v * scale, 0.0f, 255.0f))));
    };
    add(f.rainMmPerHour, 10.0f);
    add(f.cloudLowPct, 1.0f);
    add(f.cloudMidPct, 1.0f);
    add(f.cloudHighPct, 1.0f);
    return out;
}

QByteArray layersJson() {
    QJsonArray layers;
    for (const WeatherLayerInfo& info : weatherLayers()) {
        QJsonArray bands;
        for (const LayerBand& b : info.bands) {
            bands.append(QJsonObject{{"from", b.from}, {"label", b.label},
                                     {"color", QJsonArray{int(b.argb >> 16 & 255), int(b.argb >> 8 & 255),
                                                          int(b.argb & 255), int(b.argb >> 24)}}});
        }
        layers.append(QJsonObject{{"id", info.id}, {"name", info.name}, {"unit", info.unit},
                                  {"levels", QJsonArray::fromStringList(info.levels)}, {"defaultLevel", info.defaultLevel},
                                  {"smooth", info.smooth}, {"field", !info.continuesRadar()}, {"bands", bands}});
    }
    return QJsonDocument(layers).toJson(QJsonDocument::Compact);
}

constexpr qint16 kNoValue = -32768;

// Little-endian int16 of value * scale
void appendInt16(QByteArray& out, const ForecastGrid& grid, double scale) {
    const qsizetype start = out.size();
    out.resize(start + grid.values.size() * 2);
    char* to = out.data() + start;
    for (const float v : grid.values) {
        const qint16 n = std::isnan(v) ? kNoValue : static_cast<qint16>(std::lround(std::clamp(v * scale, -32767.0, 32767.0)));
        qToLittleEndian(n, to);
        to += 2;
    }
}

QByteArray hashOf(const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(16); }

QString forecastId(const WeatherForecast& f) { return f.validUtc.toString("yyyyMMddHHmm"); }

} // namespace

WeatherWebServer::WeatherWebServer(DispatchController* controller, QObject* parent)
    : QObject(parent),
      m_controller(controller),
      m_http(new LocalHttpServer([this](const HttpRequest& request, const LocalHttpServer::Reply& reply) {
          handle(request, reply);
      }, this)) {
    initWebResources();
    connect(m_controller->xplaneClient(), &XPlaneClient::radarCellsUpdated, this, [this]() { ++m_radarVersion; });
    connect(m_controller->osmTileProvider(), &OsmTileProvider::tileReady, this,
            [this](int z, int x, int y, const QByteArray& png) {
                answerTile(QString("%1/%2/%3").arg(z).arg(x).arg(y), png);
            });
}

bool WeatherWebServer::start(QString* errorOut) {
    const int port = m_controller->data().settings.webServerPort;
    return start(QHostAddress::AnyIPv4, static_cast<quint16>(port), errorOut);
}

bool WeatherWebServer::start(const QHostAddress& address, quint16 port, QString* errorOut) {
    m_code = m_controller->data().settings.webServerCode;
    if (m_code.isEmpty()) renewAccessCode();
    const bool ok = m_http->listen(address, port, errorOut);
    emit runningChanged(isRunning());
    return ok;
}

void WeatherWebServer::stop() {
    m_waitingTiles.clear();
    m_peers.clear();
    m_http->close();
    emit runningChanged(false);
}

void WeatherWebServer::saveAccessCode(const QString& code) {
    m_code = code;
    DispatchSettings settings = m_controller->data().settings;
    if (settings.webServerCode == code) return;
    settings.webServerCode = code; // kept, so the tablet does not ask again
    m_controller->saveSettings(m_controller->data().defaultCaptain, settings);
}

void WeatherWebServer::renewAccessCode() {
    const QString old = m_code;
    QString code;
    do {
        code = QString("%1").arg(QRandomGenerator::system()->bounded(1'000'000), 6, 10, QChar('0'));
    } while (code == old);
    m_peers.clear();
    saveAccessCode(code);
}

QStringList WeatherWebServer::urls() const {
    struct Candidate {
        int rank;
        QString url;
    };
    QList<Candidate> found;
    // The address this PC uses to reach other networks. "Connecting" UDP only looks up the route, nothing is sent.
    QUdpSocket route;
    route.connectToHost(QHostAddress("192.0.2.1"), 9);
    const QHostAddress mainAddress = route.localAddress();
    // Adapters of virtual machines and VPNs: a tablet cannot reach the PC through them.
    static const QRegularExpression virtualAdapter("vEthernet|VirtualBox|VMware|WSL|Hyper-V|Tailscale|ZeroTier|VPN|TAP",
                                                   QRegularExpression::CaseInsensitiveOption);
    for (const QNetworkInterface& nic : QNetworkInterface::allInterfaces()) {
        const auto flags = nic.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : nic.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || !ip.isPrivateUse()) continue;
            int rank = nic.humanReadableName().contains(virtualAdapter) ? 10 : 0;
            if (!ip.isEqual(mainAddress)) ++rank;
            found.append({rank, QString("http://%1:%2").arg(ip.toString()).arg(port())});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.rank < b.rank; });
    const bool haveReal = !found.isEmpty() && found.first().rank < 10;
    QStringList out;
    for (const Candidate& c : found) {
        if (!haveReal || c.rank < 10) out << c.url;
    }
    return out;
}

int WeatherWebServer::connectedDevices() const {
    const qint64 oldest = nowMs() - kPeerActiveMs;
    return static_cast<int>(std::count_if(m_peers.cbegin(), m_peers.cend(),
                                          [oldest](const Peer& p) { return p.lastSeenMs >= oldest; }));
}

bool WeatherWebServer::authorize(const HttpRequest& request, HttpResponse& denied) {
    Peer& peer = m_peers[request.peer.toString()];
    const qint64 now = nowMs();
    if (now - peer.lastFailureMs > kFailureLockMs) peer.failures = 0;
    if (peer.failures >= kMaxFailures) {
        denied = plain(429, tl("Too many wrong codes. Wait a minute."));
        return false;
    }
    const QString code = request.query.queryItemValue("code");
    if (code == m_code) {
        peer.failures = 0;
        peer.lastSeenMs = now;
        return true;
    }
    if (!code.isEmpty()) { // asking without a code is how the page finds out that it needs one
        ++peer.failures;
        peer.lastFailureMs = now;
    }
    denied = plain(403, tl("Access code needed."));
    return false;
}

void WeatherWebServer::handle(const HttpRequest& request, const LocalHttpServer::Reply& reply) {
    static const QHash<QString, QPair<QString, QByteArray>> pages = {
        {"/", {":/web/index.html", "text/html; charset=utf-8"}},
        {"/texts.js", {":/web/fr.json", "text/javascript; charset=utf-8"}}, // see below
        {"/app.js", {":/web/app.js", "text/javascript; charset=utf-8"}},
        {"/style.css", {":/web/style.css", "text/css; charset=utf-8"}},
        {"/icon.png", {":/web/icon.png", "image/png"}},
        {"/logo.png", {":/web/logo.png", "image/png"}},
    };
    if (const auto page = pages.constFind(request.path); page != pages.constEnd()) {
        QFile f(page->first);
        if (!f.open(QIODevice::ReadOnly)) return reply(plain(404, tl("Not found.")));
        const bool texts = request.path == "/texts.js";
        HttpResponse r = data(page->second, texts && language() == Language::English ? QByteArray("{}") : f.readAll());
        if (texts) r.body = "'use strict';\nconst LANGUAGE = '" + languageCode(language()).toLatin1() + "';\nconst TEXTS = " + r.body.trimmed() + ";\n";
        r.headers = {{"Cache-Control", "no-cache"}}; // may be kept, but asks each time whether it changed
        r.etag = hashOf(r.body);
        r.headers.emplaceBack("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; "
                                                     "img-src 'self' blob: data:; connect-src 'self'; "
                                                     "base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
        r.headers.emplaceBack("Referrer-Policy", "no-referrer");
        return reply(r);
    }

    const bool tile = request.path.startsWith("/tiles/");
    if (!tile && !request.path.startsWith("/api/")) return reply(plain(404, tl("Not found.")));
    HttpResponse denied;
    if (!authorize(request, denied)) return reply(denied);

    if (tile) return serveTile(request.path.mid(7), reply);
    if (request.path == "/api/state") {
        refreshWeather();
        return reply(data("application/json",
                          deflate(stateJson(request.query.queryItemValue("plan"), request.query.queryItemValue("track"))), true));
    }
    if (request.path == "/api/radar") {
        if (m_radarBytesVersion != m_radarVersion) {
            m_radarBytes = deflate(radarBytes(m_controller->xplaneClient()->radarCells()));
            m_radarBytesVersion = m_radarVersion;
        }
        return reply(data("application/octet-stream", m_radarBytes, true));
    }
    if (request.path == "/api/kneeboard") return reply(data("application/json", deflate(kneeboardBytes()), true));
    if (request.path == "/api/profile.png") return serveProfile(request, reply);
    if (request.path == "/api/layers") return reply(data("application/json", deflate(layersJson()), true));
    if (request.path == "/api/field") return serveField(request, reply);
    if (request.path == "/api/forecast") {
        refreshWeather();
        if (!m_forecast) return reply(plain(404, tl("No forecast.")));
        if (m_forecastOfBytes != m_forecast) {
            m_forecastBytes = deflate(forecastBytes(*m_forecast));
            m_forecastOfBytes = m_forecast;
        }
        // The page must not draw these bytes with the grid of another forecast
        HttpResponse r = data("application/octet-stream", m_forecastBytes, true);
        r.headers.emplaceBack("X-Forecast-Id", forecastId(*m_forecast).toLatin1());
        return reply(r);
    }
    reply(plain(404, tl("Not found.")));
}

// The weather along the route from the side, as large as the device asks for.
void WeatherWebServer::serveProfile(const HttpRequest& request, const LocalHttpServer::Reply& reply) {
    const auto mission = m_controller->findMission(m_controller->trackedMissionId());
    const RouteCrossSection section = mission ? m_controller->routeCrossSection(*mission) : RouteCrossSection{};
    if (!section.isValid()) return reply(plain(404, tl("No forecast for a route.")));
    const QSize size(std::clamp(request.query.queryItemValue("w").toInt(), 300, 2000), std::clamp(request.query.queryItemValue("h").toInt(), 200, 1200));
    const double scale = std::clamp(request.query.queryItemValue("scale").toDouble(), 1.0, 3.0);
    QImage image(size * scale, QImage::Format_RGB32);
    image.setDevicePixelRatio(scale);
    {
        QPainter p(&image);
        QFont font("Segoe UI");
        font.setPixelSize(13);
        p.setFont(font);
        RouteProfileView view = m_controller->routeProfileView(*mission, m_controller->computeMetrics(*mission));
        view.dark = true;
        paintRouteProfile(p, QRectF(QPointF(0, 0), size), section, view);
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    HttpResponse r = data("image/png", png);
    r.headers.emplaceBack("X-Valid", section.validUtc.toUTC().toString(Qt::ISODate).toLatin1());
    reply(r);
}

// Body: int16 values; east and north wind; or top, base and coverage of the storm clouds. The X-Field header says how to read them.
void WeatherWebServer::serveField(const HttpRequest& request, const LocalHttpServer::Reply& reply) {
    const QString id = request.query.queryItemValue("layer");
    bool ok = false;
    const int level = request.query.queryItemValue("level").toInt(&ok);
    const auto& layers = weatherLayers();
    const auto info = std::find_if(layers.cbegin(), layers.cend(), [&id](const WeatherLayerInfo& l) { return l.id == id; });
    if (!ok || info == layers.cend()) return reply(plain(404, tl("No such layer.")));
    const WeatherFieldPtr field = m_controller->xplaneWeatherField(info->layer, level);
    if (!field) return reply(plain(404, tl("No file from X-Plane for this layer.")));

    const bool altitude = info->layer == WeatherLayer::CloudTops || info->layer == WeatherLayer::CloudBase ||
                          info->layer == WeatherLayer::Storms;
    const double scale = altitude ? 0.1 : info->layer == WeatherLayer::Turbulence ? 1000.0 : 10.0;
    QByteArray body;
    if (info->layer == WeatherLayer::Wind) {
        appendInt16(body, field->windEast, scale);
        appendInt16(body, field->windNorth, scale);
    } else {
        appendInt16(body, field->values, scale);
    }
    if (info->layer == WeatherLayer::Storms) {
        appendInt16(body, field->stormBaseFt, scale);
        appendInt16(body, field->stormCoverPct, 10.0);
    }
    QJsonObject head = gridJson(field->values);
    head["id"] = field->validUtc.toString("yyyyMMddHHmm");
    head["scale"] = scale;
    HttpResponse r = data("application/octet-stream", deflate(body), true);
    r.headers.emplaceBack("X-Field", QJsonDocument(head).toJson(QJsonDocument::Compact));
    reply(r);
}

void WeatherWebServer::serveTile(const QString& path, const LocalHttpServer::Reply& reply) {
    static const QRegularExpression re("^(\\d{1,2})/(\\d{1,6})/(\\d{1,6})$");
    const auto m = re.match(path);
    const int z = m.captured(1).toInt();
    const int x = m.captured(2).toInt();
    const int y = m.captured(3).toInt();
    if (!m.hasMatch() || z < mercator::kMinZoom || z > mercator::kMaxZoom || x >= (1 << z) || y >= (1 << z)) {
        return reply(plain(404, tl("No such tile.")));
    }
    const QString key = QString("%1/%2/%3").arg(z).arg(x).arg(y);
    const QByteArray cached = m_controller->osmTileProvider()->tileBytesOrRequest(z, x, y);
    const quint64 number = ++m_lastTileNumber;
    m_waitingTiles[key].append({number, reply});
    if (!cached.isEmpty()) return answerTile(key, cached);
    // Offline, refused or pushed out of the download queue: the page asks again later. Only this
    // request gives up; newer ones for the same tile have their own time.
    QTimer::singleShot(kTileTimeoutMs, this, [this, key, number]() {
        const auto waiting = m_waitingTiles.find(key);
        if (waiting == m_waitingTiles.end()) return;
        const auto own = std::find_if(waiting->cbegin(), waiting->cend(), [number](const WaitingTile& w) { return w.number == number; });
        if (own == waiting->cend()) return;
        const LocalHttpServer::Reply reply = own->reply;
        waiting->erase(own);
        if (waiting->isEmpty()) m_waitingTiles.erase(waiting);
        reply(plain(503, tl("Tile not available yet.")));
    });
}

void WeatherWebServer::answerTile(const QString& key, const QByteArray& png) {
    HttpResponse r = data("image/png", png);
    r.headers = {{"Cache-Control", "private, max-age=604800"}};
    const QList<WaitingTile> waiting = m_waitingTiles.take(key);
    for (const WaitingTile& w : waiting) w.reply(r);
}

void WeatherWebServer::refreshWeather() {
    const XPlaneAircraftState& st = m_controller->xplaneClient()->aircraftState();
    const QString key = QString("%1 %2 %3 %4").arg(m_controller->trackedMissionId()).arg(st.valid)
                            .arg(st.weatherSource).arg(m_controller->xplaneWeatherTimeUtc().toSecsSinceEpoch() / 900);
    const qint64 now = nowMs();
    if (key == m_weatherKey && now - m_weatherReadMs < kWeatherRefreshMs) return;
    m_weatherKey = key;
    m_weatherReadMs = now;
    m_report = m_controller->resolveXPlaneRouteWeather(m_controller->trackedMissionId());
    m_forecast = m_controller->xplaneForecast(&m_forecastNote);
}

QJsonObject WeatherWebServer::planJson(const std::optional<Mission>& mission) const {
    const Airport* dep = mission ? m_controller->findAirport(mission->departureAirportId) : nullptr;
    const Airport* arr = mission ? m_controller->findAirport(mission->arrivalAirportId) : nullptr;
    const Airport* alt = mission ? m_controller->findAirport(mission->alternateAirportId) : nullptr;
    const Aircraft* ac = mission ? m_controller->findAircraft(mission->aircraftId) : nullptr;

    QJsonObject root;
    if (mission) {
        root["mission"] = QJsonObject{{"id", mission->id},
                                      {"code", mission->missionCode},
                                      {"status", statusText(mission->status)},
                                      {"dep", dep ? dep->icao : QString()},
                                      {"arr", arr ? arr->icao : QString()},
                                      {"alt", alt ? alt->icao : QString()},
                                      {"tail", ac ? ac->tailNumber : QString()}};
    }

    QJsonArray route;
    for (const RouteNode& n : buildRouteNodes(mission ? &*mission : nullptr, dep, arr)) {
        route.append(QJsonObject{{"ident", n.ident}, {"type", n.type}, {"lat", n.latitude}, {"lon", n.longitude}});
    }
    root["route"] = route;
    if (alt) root["alternate"] = QJsonObject{{"ident", alt->icao}, {"lat", alt->latitude}, {"lon", alt->longitude}};

    QJsonArray parkingSpots;
    auto appendParking = [&](const Airport* apt, const QString& chosenName, bool isDep) {
        if (!apt) return;
        for (const ParkingSpot& sp : apt->parkingSpots) {
            const bool sel = !chosenName.isEmpty() && sp.name.compare(chosenName, Qt::CaseInsensitive) == 0;
            parkingSpots.append(QJsonObject{
                {"icao", apt->icao},
                {"name", sp.name},
                {"lat", sp.latitude},
                {"lon", sp.longitude},
                {"hdg", sp.headingTrueDeg},
                {"type", sp.type},
                {"size", sp.sizeCode},
                {"selected", sel},
                {"dep", isDep}
            });
        }
    };
    if (mission) {
        appendParking(dep, mission->departureParking, true);
        if (arr && (!dep || arr->id != dep->id)) appendParking(arr, mission->arrivalParking, false);
    }
    root["parkingSpots"] = parkingSpots;

    // X-Plane's METARs, plus what the dispatcher fetched for the briefing (with TAF)
    QJsonArray stations;
    for (const RouteWeatherStation& s : m_report.stations) {
        stations.append(QJsonObject{{"icao", s.icao}, {"name", s.name}, {"role", s.role},
                                    {"lat", s.latitude}, {"lon", s.longitude}, {"weather", weatherJson(s.weather)}});
    }
    root["stations"] = stations;
    root["stationSource"] = m_report.sourceDescription;
    if (mission && !mission->weather.stations.isEmpty()) {
        QJsonArray briefing;
        for (const StationWeather& w : mission->weather.stations) {
            QJsonObject o = weatherJson(w);
            o["icao"] = w.icao;
            briefing.append(o);
        }
        root["briefing"] = QJsonObject{{"fetched", mission->weather.fetchedAtUtc}, {"stations", briefing}};
    }
    return root;
}

QByteArray WeatherWebServer::kneeboardBytes() const {
    const auto mission = m_controller->findMission(m_controller->trackedMissionId());
    QJsonObject root;
    if (mission) {
        const MissionInputs in = m_controller->inputsFor(*mission);
        const auto [checklists, whose] = m_controller->checklistsFor(in.ac);
        root = kneeboardJson(*mission, in, m_controller->computeMetrics(*mission), m_controller->data().settings.webServerBriefing, checklists, whose,
                             m_controller->liveNavLog(*mission).flown);
        QJsonArray charts;
        for (const Airport* a : {in.dep, in.arr, in.alt}) {
            const QUrl page = a ? chartLink(m_controller->data().settings.chartWebsite, a->icao) : QUrl();
            if (page.isValid()) charts.append(QJsonArray{a->icao, page.toString(QUrl::FullyEncoded)});
        }
        root["charts"] = charts;
        root["code"] = mission->missionCode;
        root["route"] = tl("%1 to %2").arg(in.dep ? in.dep->icao : "?", in.arr ? in.arr->icao : "?");
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray WeatherWebServer::stateJson(const QString& planOfDevice, const QString& trackOfDevice) {
    const XPlaneClient* xp = m_controller->xplaneClient();
    const XPlaneAircraftState& st = xp->aircraftState();
    const RouteProgress progress = m_controller->currentRouteProgress();
    const auto mission = m_controller->findMission(m_controller->trackedMissionId());
    QJsonObject root;
    root["time"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    root["live"] = xp->linkState() == XPlaneLinkState::Live;
    root["link"] = toString(xp->linkState());

    const QJsonObject plan = planJson(mission);
    const QString planVersion = QString::fromLatin1(hashOf(QJsonDocument(plan).toJson(QJsonDocument::Compact)));
    root["planVersion"] = planVersion;
    if (planVersion != planOfDevice) root["plan"] = plan;

    QJsonArray nearest;
    for (const NearbyAirport& a : m_controller->airportsAroundAircraft()) {
        QJsonObject o{{"icao", a.field.icao}, {"name", a.name}, {"nm", std::round(a.distanceNm)}, {"course", std::round(a.bearingTrueDeg)},
                      {"runwayFt", a.field.longestPavedFt}, {"category", a.weather.flightCategory}, {"metar", a.weather.metarRaw}};
        if (a.minutes > 0) o["minutes"] = a.minutes;
        if (a.fuelLeftLbs) o["fuelLeft"] = *a.fuelLeftLbs > 0 ? weightText(*a.fuelLeftLbs) : QString();
        nearest.append(o);
    }
    root["nearest"] = nearest;

    if (const auto problems = m_controller->departureProblems()) root["departure"] = QJsonArray::fromStringList(*problems);

    if (progress.hasRoute) {
        root["progress"] = QJsonObject{{"phase", toString(progress.phase)},
                                       {"from", progress.fromIdent},
                                       {"to", progress.toIdent},
                                       {"leg", progress.activeLegIndex},
                                       {"totalNm", rounded(progress.totalRouteNm, 1)},
                                       {"remainingNm", rounded(progress.distanceRemainingNm, 1)},
                                       {"crossTrackNm", rounded(progress.crossTrackErrorNm, 1)},
                                       {"eteMin", progress.eteRemainingMin},
                                       {"eta", progress.etaUtc.isValid() ? progress.etaUtc.toUTC().toString("HH:mm") : QString()}};
        const MissionMetrics* plan = mission ? m_controller->metricsFor(mission->id) : nullptr;
        if (const auto fuel = plan ? fuelOutlook(*plan, progress, st) : std::nullopt) {
            root["fuel"] = describeFuelOutlook(*fuel);
        }
        if (const auto arrival = m_controller->arrivalBrief(progress)) {
            root["arrival"] = QJsonObject{{"descent", describeDescent(*arrival)}, {"landing", describeLanding(*arrival)}};
        }
        if (const auto onTime = m_controller->arrivalOutlook(progress)) {
            root["onTime"] = QJsonObject{{"delay", lateOrEarly(onTime->delayMin)}, {"next", onTime->next}};
        }
    }

    if (st.valid) {
        QJsonArray clouds;
        for (int i = 0; i < 3; ++i) {
            if (st.cloudCoverageRatio[i] < 0.05) continue;
            clouds.append(QJsonObject{{"cover", rounded(st.cloudCoverageRatio[i], 2)},
                                      {"baseFt", std::round(st.cloudBaseMslFt[i])},
                                      {"topFt", std::round(st.cloudTopMslFt[i])}});
        }
        root["aircraft"] = QJsonObject{{"lat", rounded(st.latitude, 5)},
                                       {"lon", rounded(st.longitude, 5)},
                                       {"altFt", std::round(st.altitudeMslFt)},
                                       {"headingTrue", std::round(st.headingTrueDeg)},
                                       {"gsKts", std::round(st.groundSpeedKts)},
                                       {"iasKts", std::round(st.iasKts)},
                                       {"vsFpm", std::round(st.verticalSpeedFpm)},
                                       {"onGround", st.onGround},
                                       {"paused", st.simPaused},
                                       {"replay", st.simReplay}};
        const auto turbulenceForecast = m_controller->forecastTurbulenceAtAircraft();
        root["weather"] = QJsonObject{{"tempC", rounded(st.ambientTempC, 1)},
                                      {"windDir", std::round(st.windDirTrueDeg)},
                                      {"windKts", std::round(st.windSpeedKts)},
                                      {"qnh", rounded(st.qnhHpa, 1)},
                                      {"visibilitySm", rounded(st.visibilitySm, 1)},
                                      {"turbulence", st.bumpG ? describeBumps(*st.bumpG) : QString()},
                                      {"turbulenceForecast", turbulenceForecast ? describeTurbulence(*turbulenceForecast) : QString()},
                                      {"precipitation", rounded(st.precipOnAircraftRatio, 2)},
                                      {"icing", rounded(st.icingRatio, 2)},
                                      {"clouds", clouds}};
    }

    const QList<TrackPoint>& track = m_controller->flightTrack();
    const QString trackVersion = track.isEmpty() ? QString("0")
        : QString("%1-%2").arg(track.first().epochSec).arg(track.last().epochSec / kTrackEverySec);
    root["trackVersion"] = trackVersion;
    if (trackVersion != trackOfDevice) {
        QJsonArray trackJson;
        const qsizetype stride = track.size() / kMaxTrackPoints + 1;
        for (qsizetype i = 0; i < track.size(); i += stride) {
            trackJson.append(QJsonArray{rounded(track[i].latitude, 4), rounded(track[i].longitude, 4)});
        }
        root["track"] = trackJson;
    }

    root["radar"] = QJsonObject{{"version", m_radarVersion}, {"cells", static_cast<int>(xp->radarCells().size())}};
    if (m_forecast) {
        root["forecast"] = QJsonObject{{"id", forecastId(*m_forecast)},
                                       {"valid", m_forecast->validUtc.toString(Qt::ISODate)},
                                       {"rain", gridJson(m_forecast->rainMmPerHour)},
                                       {"cloud", gridJson(m_forecast->cloudLowPct)}};
    }
    root["forecastNote"] = m_forecastNote;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

} // namespace apron
