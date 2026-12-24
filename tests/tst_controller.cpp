// Unit tests for DispatchController: mission validation, lifecycle and sign-off rules,
// release invalidation, post-flight completion, directory integrity and runway import.
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "domain/Geo.h"
#include "services/JsonDataStore.h"
#include "services/TrackFile.h"
#include "services/WeatherService.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QDir>
#include <QHash>
#include <QLocale>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <QUrl>
#include <QtTest>

#include "GribSample.h"
#include "SimBriefSample.h"
#include <memory>

using namespace apron;

namespace {

const QByteArray kRunwaysCsv =
    "\"id\",\"airport_ref\",\"airport_ident\",\"length_ft\",\"width_ft\",\"surface\",\"lighted\",\"closed\","
    "\"le_ident\",\"le_latitude_deg\",\"le_longitude_deg\",\"le_elevation_ft\",\"le_heading_degT\",\"le_displaced_threshold_ft\","
    "\"he_ident\",\"he_latitude_deg\",\"he_longitude_deg\",\"he_elevation_ft\",\"he_heading_degT\",\"he_displaced_threshold_ft\"\n"
    "235906,4183,\"LFPB\",9843,148,\"PEM\",1,0,\"07\",48.963799,2.42029,148,69,985,\"25\",48.973999,2.45825,186,249,2953\n";

// Answers the app's subscriptions like X-Plane does.
class FakeSimulator : public QObject {
public:
    QHash<QString, float> values;

    FakeSimulator() {
        m_socket.bind(QHostAddress::LocalHost, 0);
        connect(&m_socket, &QUdpSocket::readyRead, this, [this]() {
            while (m_socket.hasPendingDatagrams()) {
                QByteArray d(m_socket.pendingDatagramSize(), '\0');
                m_socket.readDatagram(d.data(), d.size(), &m_app, &m_appPort);
                if (d.startsWith("RREF")) m_ids[QString::fromLatin1(d.constData() + 13)] = d.mid(9, 4);
            }
        });
        connect(&m_timer, &QTimer::timeout, this, [this]() {
            QByteArray reply("RREF,");
            for (auto it = values.cbegin(); it != values.cend(); ++it) {
                if (!m_ids.contains(it.key())) continue;
                char v[4];
                qToLittleEndian<float>(it.value(), v);
                reply += m_ids.value(it.key()) + QByteArray(v, 4);
            }
            if (reply.size() > 5) m_socket.writeDatagram(reply, m_app, m_appPort);
        });
        m_timer.start(20);
    }
    int port() const { return m_socket.localPort(); }

private:
    QUdpSocket m_socket;
    QTimer m_timer;
    QHostAddress m_app;
    quint16 m_appPort = 0;
    QHash<QString, QByteArray> m_ids;
};

} // namespace

class ControllerTest : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<DispatchController> m_ctl;

    Mission newMission(const QString& code) const {
        const AppData& d = m_ctl->data();
        Mission m;
        m.missionCode = code;
        m.status = MissionStatus::Scheduled;
        m.departureAirportId = d.airports.at(0).id;
        m.arrivalAirportId = d.airports.at(1).id;
        m.aircraftId = d.aircraft.at(0).id;
        m.captainName = "Capt. Test";
        m.departureDateTimeUtc = "2026-12-20T09:00";
        return m;
    }

    std::optional<Mission> releasedMission(const QString& code) {
        setDispatcher("D. Spatcher");
        const auto m = m_ctl->saveMission(newMission(code));
        if (!m || !m_ctl->transitionMissionStatus(m->id, MissionStatus::Briefed)) return std::nullopt;
        return m_ctl->transitionMissionStatus(m->id, MissionStatus::Released);
    }

    void followIn(FakeSimulator& sim, const QString& missionId) {
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        m_ctl->saveSettings(m_ctl->data().defaultCaptain, s);
        m_ctl->setTrackedMissionId(missionId);
        m_ctl->connectXPlane();
    }

    // Taxis at the departure and takes off.
    bool takeOff(FakeSimulator& sim, const Mission& m) {
        const Airport* dep = m_ctl->findAirport(m.departureAirportId);
        sim.values = {{"sim/flightmodel/position/latitude", static_cast<float>(dep->latitude)},
                      {"sim/flightmodel/position/longitude", static_cast<float>(dep->longitude)},
                      {"sim/flightmodel/position/elevation", 100.0f}, {"sim/flightmodel/position/y_agl", 0.0f},
                      {"sim/flightmodel/position/groundspeed", 10.0f}, {"sim/flightmodel/failures/onground_any", 1.0f},
                      {"sim/flightmodel/engine/ENGN_running[0]", 1.0f}, {"sim/cockpit2/controls/parking_brake_ratio", 0.0f},
                      {"sim/flightmodel/weight/m_fuel_total", 1000.0f}};
        followIn(sim, m.id);
        if (!QTest::qWaitFor([this]() { return !m_ctl->flightTrack().isEmpty(); })) return false;
        sim.values["sim/flightmodel/failures/onground_any"] = 0.0f;
        sim.values["sim/flightmodel/position/y_agl"] = 900.0f;
        sim.values["sim/flightmodel/position/groundspeed"] = 100.0f;
        return QTest::qWaitFor([this]() { return m_ctl->flightMilestones().airborneSeen; });
    }

    static void parkAt(FakeSimulator& sim, const Airport& airport) {
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(airport.latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(airport.longitude);
        sim.values["sim/flightmodel/position/y_agl"] = 0.0f;
        sim.values["sim/flightmodel/position/groundspeed"] = 0.0f;
        sim.values["sim/flightmodel/failures/onground_any"] = 1.0f;
        sim.values["sim/flightmodel/engine/ENGN_running[0]"] = 0.0f;
        sim.values["sim/cockpit2/controls/parking_brake_ratio"] = 1.0f;
    }

    void setDispatcher(const QString& name) {
        DispatchSettings s = m_ctl->data().settings;
        s.dispatcherName = name;
        s.dispatcherLicense = name.isEmpty() ? QString() : "LIC-1";
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
    }

    // Automatic runways: downloads come from a local file, never from the network.
    QUrl writeRunwaySource(const QByteArray& csv = kRunwaysCsv) {
        QFile f(m_dir->filePath("source.csv"));
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(csv);
        return QUrl::fromLocalFile(f.fileName());
    }

    struct WebReply {
        int status = 0;
        QByteArray body;
        QByteArray type;
    };
    WebReply webGet(const WeatherWebServer& server, const QString& pathAndQuery) {
        QNetworkAccessManager nam;
        QNetworkReply* r = nam.get(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1%2").arg(server.port()).arg(pathAndQuery))));
        QSignalSpy done(r, &QNetworkReply::finished);
        if (!r->isFinished()) done.wait(15000);
        return {r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll(),
                r->header(QNetworkRequest::ContentTypeHeader).toByteArray()};
    }

private slots:
    void cockpitListHasTheNextFlightsFirst() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto add = [&](const QString& code, int hours) {
            Mission m = newMission(code);
            m.departureDateTimeUtc = now.addSecs(hours * 3600).toString(Qt::ISODate);
            return m_ctl->saveMission(m)->id;
        };
        for (int i = 0; i < 70; ++i) add(QString("VA-FAR-%1").arg(i), 100 + i);
        const QString next = add("VA-NEXT", 1), over = add("VA-OVER", 2);
        QVERIFY(m_ctl->transitionMissionStatus(over, MissionStatus::Cancelled));
        const auto ids = [this] {
            QStringList out;
            for (const PluginMissionItem& i : m_ctl->pluginLinkServer()->missionList()) out << i.id;
            return out;
        };
        m_ctl->setTrackedMissionId(next);
        QVERIFY(ids().size() == 60 && ids().first() == next && !ids().contains(over));
        m_ctl->setTrackedMissionId(over); // chosen in the app: the cockpit shows it too
        QCOMPARE(ids().mid(0, 2), QStringList({over, next}));
        // Whatever the names are, the plugin can read the line
        QVERIFY(PluginLinkServer::encodeMissions(m_ctl->pluginLinkServer()->missionList(), next).size() < 16 * 1024);
    }

    void theCockpitGetsTheFlightPlan() {
        QVERIFY(m_ctl->startPluginLink(0));
        QTcpSocket cockpit;
        cockpit.connectToHost(QHostAddress::LocalHost, m_ctl->pluginLinkServer()->port());
        QVERIFY(cockpit.waitForConnected(2000));
        QTRY_VERIFY(m_ctl->pluginLinkServer()->isPluginConnected());
        QJsonObject config;
        const auto ask = [&](const QString& id) {
            QJsonObject answer;
            cockpit.write("{\"type\":\"request_flight_plan\",\"id\":\"" + id.toLatin1() + "\"}\n");
            (void)QTest::qWaitFor([&] {
                while (cockpit.canReadLine()) {
                    const QJsonObject o = QJsonDocument::fromJson(cockpit.readLine()).object();
                    if (o["type"] == "flight_plan") answer = o;
                    if (o["type"] == "aircraft_config") config = o;
                }
                return !answer.isEmpty();
            });
            return answer;
        };
        Mission m = newMission("VA-2612-007");
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        QVERIFY(ask(saved->id)["message"].toString().contains("no route"));
        QVERIFY(!ask("unknown").value("ok").toBool(true));

        const Airport dep = *m_ctl->findAirport(saved->departureAirportId), arr = *m_ctl->findAirport(saved->arrivalAirportId);
        const auto end = [](const Airport& a) {
            RouteWaypoint w;
            w.ident = a.icao;
            w.type = "AIRPORT";
            w.latitude = a.latitude;
            w.longitude = a.longitude;
            return w;
        };
        m = *saved;
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.departureIdent = dep.icao;
        m.proposedRoute.destinationIdent = arr.icao;
        m.proposedRoute.waypoints = {end(dep), end(arr)};
        const auto others = m_ctl->data().airports;
        const auto alternate = std::find_if(others.begin(), others.end(), [&](const Airport& a) { return a.id != dep.id && a.id != arr.id; });
        QVERIFY(alternate != others.end());
        m.alternateAirportId = alternate->id;
        QVERIFY(m_ctl->saveMission(m));
        m_ctl->setTrackedMissionId(m.id);
        const QJsonObject plan = ask(m.id);
        QCOMPARE(config["missionId"].toString(), m.id);
        QCOMPARE(config["alternateIcao"].toString(), alternate->icao); // for X-Plane's flight plan form
        QVERIFY(plan["ok"].toBool());
        QCOMPARE(plan["name"].toString(), QString("VA2612007"));
        QCOMPARE(plan["lines"].toArray().at(1).toString(), QString("1100 Version"));
        QVERIFY(plan["lines"].toArray().contains("ADES " + arr.icao));

        // A route that was made for another destination does not go into the FMS
        m.proposedRoute.destinationIdent = "ZZZZ";
        m.proposedRoute.waypoints.last().ident = "ZZZZ";
        m.proposedRoute.waypoints.last().latitude += 5.0;
        QVERIFY(m_ctl->saveMission(m));
        const QJsonObject other = ask(m.id);
        QVERIFY(!other["ok"].toBool() && other["message"].toString().contains("other airports"));
    }

    void aReplayDoesNotTouchTheRecordedFlight() {
        const auto saved = m_ctl->saveMission(newMission("VA-REPLAY"));
        QVERIFY(saved);
        const Airport dep = *m_ctl->findAirport(saved->departureAirportId);
        FakeSimulator sim;
        const auto put = [&sim](double lat, double lon, bool onGround, float feet) {
            sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(lat);
            sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(lon);
            sim.values["sim/flightmodel/failures/onground_any"] = onGround ? 1.0f : 0.0f;
            sim.values["sim/flightmodel/position/elevation"] = feet / 3.28f;
            sim.values["sim/flightmodel/position/y_agl"] = onGround ? 0.0f : feet / 3.28f;
            sim.values["sim/flightmodel/position/groundspeed"] = 80.0f;
        };
        sim.values["sim/time/is_in_replay"] = 0.0f;
        put(dep.latitude + 0.05, dep.longitude, false, 3000.0f);
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        m_ctl->setTrackedMissionId(saved->id);
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen && !m_ctl->flightTrack().isEmpty());
        const qsizetype points = m_ctl->flightTrack().size();

        sim.values["sim/time/is_in_replay"] = 1.0f;
        QTRY_VERIFY(m_ctl->xplaneClient()->aircraftState().simReplay);
        put(dep.latitude + 1.0, dep.longitude + 1.0, true, 0.0f);
        QTRY_VERIFY(m_ctl->xplaneClient()->aircraftState().onGround && m_ctl->xplaneClient()->aircraftState().latitude > dep.latitude + 0.9);
        QTest::qWait(500);
        QVERIFY(m_ctl->flightMilestones().airborneSeen && m_ctl->flightMilestones().landingUtc.isEmpty());
        QCOMPARE(m_ctl->flightTrack().size(), points);

        put(dep.latitude + 0.05, dep.longitude, false, 3000.0f);
        QTRY_VERIFY(!m_ctl->xplaneClient()->aircraftState().onGround);
        sim.values["sim/time/is_in_replay"] = 0.0f;
        QTRY_VERIFY(!m_ctl->xplaneClient()->aircraftState().simReplay);
        QTest::qWait(500);
        QVERIFY(m_ctl->flightMilestones().airborneSeen && m_ctl->flightMilestones().landings == 0);
        m_ctl->disconnectXPlane();
    }

    void weatherComesFromXPlaneWhileConnected() {
        // The simulator's clock is five hours behind, and its real weather follows it
        const QDateTime simTime = QDateTime::currentDateTimeUtc().addSecs(-5 * 3600);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QString dep = m_ctl->data().airports.at(0).icao;
        const auto writeMetar = [&](const QDateTime& t, const char* wind) {
            const QString folder = m_dir->filePath("xp/Output/real weather");
            QDir().mkpath(folder);
            QFile f(folder + "/metar-" + t.toString("yyyy-MM-dd-HH.mm") + ".txt");
            return f.open(QIODevice::WriteOnly) &&
                   f.write((dep + " " + t.toString("ddHHmm") + "Z " + wind + " 9999 BKN020 10/05 Q1013\n").toLatin1()) > 0;
        };
        QVERIFY(writeMetar(now, "36033KT"));

        FakeSimulator sim;
        const float seconds = static_cast<float>(QTime(0, 0).secsTo(simTime.time()));
        sim.values = {{"sim/flightmodel/position/latitude", 48.9f}, {"sim/flightmodel/position/longitude", 0.0f},
                      {"sim/weather/region/weather_source", 1.0f}, {"sim/weather/region/rwx_time_source", 1.0f},
                      {"sim/time/zulu_time_sec", seconds}, {"sim/time/local_time_sec", seconds},
                      {"sim/time/local_date_days", static_cast<float>(simTime.date().dayOfYear() - 1)}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        s.xplaneFolder = m_dir->filePath("xp");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        Mission m = newMission("VA-WX-1");
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->isXPlaneConnected() && m_ctl->xplaneClient()->aircraftState().simLocalDayOfYear >= 0 &&
                    m_ctl->xplaneClient()->aircraftState().simLocalSec >= 0 &&
                    m_ctl->xplaneClient()->aircraftState().weatherSource == 1 &&
                    m_ctl->xplaneClient()->aircraftState().weatherFollowsSimTime);
        QVERIFY(std::abs(m_ctl->xplaneWeatherTimeUtc().secsTo(simTime)) < 60);

        // X-Plane has not downloaded that time yet: no weather, and above all not today's
        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        QSignalSpy failed(m_ctl.get(), &DispatchController::weatherFailed);
        m_ctl->fetchWeather(saved->id);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(updated.size(), 0);
        QVERIFY(m_ctl->findMission(saved->id)->weather.stations.isEmpty());

        QVERIFY(writeMetar(simTime.addSecs(-600), "18007KT"));
        m_ctl->fetchWeather(saved->id);
        QCOMPARE(updated.size(), 1);
        const WeatherBriefing wx = m_ctl->findMission(saved->id)->weather;
        QVERIFY(wx.source.startsWith("X-Plane real weather, "));
        QCOMPARE(wx.stations.size(), 2);
        QCOMPARE(wx.find(dep)->windSpeedKts, 7);
        QVERIFY(wx.find(dep)->tafRaw.isEmpty());
        QCOMPARE(m_ctl->resolveXPlaneRouteWeather(saved->id).stations.first().weather.windSpeedKts, 7);

        sim.values["sim/flightmodel/position/elevation"] = 6000.0f;
        QTRY_VERIFY(m_ctl->xplaneClient()->aircraftState().altitudeMslFt > 19000.0);
        QVERIFY(!m_ctl->forecastTurbulenceAtAircraft()); // no forecast file

        // Preset weather: the real reports no longer apply
        sim.values["sim/weather/region/weather_source"] = 0.0f;
        sim.values["sim/weather/region/wind_speed_msc[0]"] = 10.0f;
        sim.values["sim/weather/region/wind_direction_degt[0]"] = 90.0f;
        QTRY_COMPARE(m_ctl->xplaneClient()->aircraftState().weatherSource, 0);
        QTRY_VERIFY(m_ctl->xplaneClient()->aircraftState().lowWindsKnown);
        m_ctl->fetchWeather(saved->id);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(m_ctl->findMission(saved->id)->weather.find(dep)->windSpeedKts, 19);
        m_ctl->disconnectXPlane();
        QVERIFY(!m_ctl->isXPlaneConnected());
    }

    // Fetch Weather finds the simulator by itself: with its clock set back, today's weather would be the wrong one.
    void weatherFollowsTheSimulatorWithoutConnectingFirst() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDateTime simTime = now.addSecs(-8 * 3600);
        const QString dep = m_ctl->data().airports.at(0).icao;
        const auto writeMetar = [&](const QDateTime& t, const QByteArray& station, const char* wind) {
            const QString folder = m_dir->filePath("xp/Output/real weather");
            QDir().mkpath(folder);
            QFile f(folder + "/metar-" + t.toString("yyyy-MM-dd-HH.mm") + ".txt");
            return f.open(QIODevice::WriteOnly) &&
                   f.write(station + " " + t.toString("ddHHmm").toLatin1() + "Z " + wind + " 9999 BKN020 10/05 Q1013\n") > 0;
        };
        QVERIFY(writeMetar(now, dep.toLatin1(), "36033KT"));
        QVERIFY(writeMetar(simTime.addSecs(-600), dep.toLatin1(), "18007KT"));

        FakeSimulator sim;
        const float seconds = static_cast<float>(QTime(0, 0).secsTo(simTime.time()));
        sim.values = {{"sim/flightmodel/position/latitude", 48.9f}, {"sim/flightmodel/position/longitude", 0.0f},
                      {"sim/time/zulu_time_sec", seconds}, {"sim/time/local_time_sec", seconds},
                      {"sim/time/local_date_days", static_cast<float>(simTime.date().dayOfYear() - 1)}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        s.xplaneFolder = m_dir->filePath("xp");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        const auto saved = m_ctl->saveMission(newMission("VA-WX-2"));
        QVERIFY(saved);

        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        QSignalSpy failed(m_ctl.get(), &DispatchController::weatherFailed);
        QVERIFY(!m_ctl->isXPlaneConnected());
        m_ctl->fetchWeather(saved->id);
        m_ctl->fetchWeather(saved->id); // a second click changes nothing
        // The position comes first: the weather must wait for the clock and the weather setting
        QTRY_VERIFY(m_ctl->isXPlaneConnected());
        QTest::qWait(300);
        QCOMPARE(updated.size(), 0);
        sim.values["sim/weather/region/weather_source"] = 1.0f;
        sim.values["sim/weather/region/rwx_time_source"] = 1.0f;
        QTRY_COMPARE(updated.size(), 1);
        WeatherBriefing wx = m_ctl->findMission(saved->id)->weather;
        QVERIFY(wx.source.startsWith("X-Plane real weather, "));
        QCOMPARE(wx.find(dep)->windSpeedKts, 7);

        // Neither airport publishes reports: the file of the time is there, so nothing is worth waiting for
        QVERIFY(writeMetar(simTime.addSecs(-600), "XXXX", "18007KT"));
        QFile changed(m_dir->filePath("xp/Output/real weather/metar-" + simTime.addSecs(-600).toString("yyyy-MM-dd-HH.mm") + ".txt"));
        QVERIFY(changed.open(QIODevice::ReadWrite));
        QVERIFY(changed.setFileTime(now.addSecs(60), QFileDevice::FileModificationTime)); // the reader keeps files by their time
        changed.close();
        m_ctl->fetchWeather(saved->id);
        QCOMPARE(updated.size(), 2);
        QCOMPARE(failed.size(), 0);
        QVERIFY(updated.last().at(1).toString().contains("no report in X-Plane for " + dep));
        QVERIFY(!updated.last().at(1).toString().contains("nearest")); // no station has one

        // A neighbour of the directory does: it is named, and its weather is not taken for the airport's
        Airport neighbour = m_ctl->data().airports.at(0);
        neighbour.id.clear();
        neighbour.icao = "LFZZ";
        neighbour.latitude += 0.25;
        QVERIFY(m_ctl->saveAirport(neighbour));
        QVERIFY(writeMetar(simTime.addSecs(-300), "LFZZ", "29015KT"));
        m_ctl->fetchWeather(saved->id);
        QCOMPARE(updated.size(), 3);
        QVERIFY(updated.last().at(1).toString().contains(dep + " (nearest: LFZZ 15 NM, 290/15KT)"));
        wx = m_ctl->findMission(saved->id)->weather;
        QVERIFY(wx.source.startsWith("X-Plane real weather, "));
        QVERIFY(wx.find(dep)->metarRaw.isEmpty());
        m_ctl->disconnectXPlane();
    }

    void weatherFromTheInternetSaysSo() {
        QUdpSocket silent; // a port where nothing answers
        QVERIFY(silent.bind(QHostAddress::LocalHost, 0));
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = silent.localPort();
        s.xplaneFolder = m_dir->filePath("xp"); // not the X-Plane of this computer
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        const auto saved = m_ctl->saveMission(newMission("VA-WX-3"));
        QVERIFY(saved);
        // No test uses the network: a proxy that refuses every request
        const auto proxy = qScopeGuard([before = QNetworkProxy::applicationProxy()] { QNetworkProxy::setApplicationProxy(before); });
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));

        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        QSignalSpy failed(m_ctl.get(), &DispatchController::weatherFailed);
        m_ctl->fetchWeather(saved->id);
        QVERIFY(m_ctl->xplaneClient()->linkState() == XPlaneLinkState::WaitingForSim);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 20000); // it went on to the internet
        QVERIFY(m_ctl->xplaneClient()->linkState() == XPlaneLinkState::Disconnected); // as it was before

        WeatherBriefing online;
        online.fetchedAtUtc = "2026-12-21T20:07:12Z";
        auto* client = m_ctl->findChild<WeatherApiClient*>();
        QVERIFY(client);
        emit client->weatherReady(saved->id, online, "No METAR available for LFMA");
        QCOMPARE(updated.size(), 1);
        QCOMPARE(updated.first().at(1).toString(),
                 QString("No METAR available for LFMA; Latest weather from the internet: X-Plane did not answer and has no weather files for the departure time"));
    }

    // Fetch Real-World Weather: aviationweather.gov at once, even with X-Plane's files there, and said so.
    void realWorldWeatherSkipsXPlane() {
        QUdpSocket silent;
        QVERIFY(silent.bind(QHostAddress::LocalHost, 0));
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = silent.localPort();
        s.xplaneFolder = m_dir->filePath("xp3");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        const Mission m = newMission("VA-WX-6"); // departs 2026-12-20 09:00Z
        const QString dep = m_ctl->findAirport(m.departureAirportId)->icao;
        const QString folder = m_dir->filePath("xp3/Output/real weather");
        QDir().mkpath(folder);
        QFile f(folder + "/metar-2026-12-20-08.45.txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write((dep + " 200845Z 27012KT 9999 BKN020 10/05 Q1013\n").toLatin1()) > 0);
        f.close();
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        const auto proxy = qScopeGuard([before = QNetworkProxy::applicationProxy()] { QNetworkProxy::setApplicationProxy(before); });
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));

        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        QSignalSpy failed(m_ctl.get(), &DispatchController::weatherFailed);
        m_ctl->fetchRealWorldWeather(saved->id);
        QVERIFY(m_ctl->xplaneClient()->linkState() == XPlaneLinkState::Disconnected); // X-Plane is not asked
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 20000); // the proxy refuses: online, not the files
        QCOMPARE(updated.size(), 0);

        m_ctl->fetchRealWorldWeather(saved->id);
        WeatherBriefing online;
        online.fetchedAtUtc = "2026-12-22T14:05:00Z";
        auto* client = m_ctl->findChild<WeatherApiClient*>();
        QVERIFY(client);
        client->cancel(saved->id);
        emit client->weatherReady(saved->id, online, {});
        QCOMPARE(updated.size(), 1);
        QCOMPARE(updated.first().at(1).toString(), QString("Real-world weather, as asked"));

        // The next X-Plane fetch is not taken for a real-world one
        m_ctl->fetchWeather(saved->id);
        QTRY_VERIFY_WITH_TIMEOUT(updated.size() == 2, 20000);
        QVERIFY2(updated.last().at(1).toString().startsWith("X-Plane did not answer"), qPrintable(updated.last().at(1).toString()));
    }

    // X-Plane open at its menu (or not started): its weather files for the departure time, not today's online weather.
    void weatherFromXPlaneFilesWhenItDoesNotAnswer() {
        QUdpSocket silent;
        QVERIFY(silent.bind(QHostAddress::LocalHost, 0));
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = silent.localPort();
        s.xplaneFolder = m_dir->filePath("xp"); // not the X-Plane of this computer
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        const Mission m = newMission("VA-WX-4"); // departs 2026-12-20 09:00Z
        const QString dep = m_ctl->findAirport(m.departureAirportId)->icao;
        const QDateTime fileTime(QDate(2026, 12, 20), QTime(8, 45), QTimeZone::utc());
        const QString folder = m_dir->filePath("xp/Output/real weather");
        QDir().mkpath(folder);
        QFile f(folder + "/metar-" + fileTime.toString("yyyy-MM-dd-HH.mm") + ".txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write((dep + " 200845Z 27012KT 9999 BKN020 10/05 Q1013\n").toLatin1()) > 0);
        f.close();
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        const auto proxy = qScopeGuard([before = QNetworkProxy::applicationProxy()] { QNetworkProxy::setApplicationProxy(before); });
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));

        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        m_ctl->fetchWeather(saved->id);
        QTRY_COMPARE_WITH_TIMEOUT(updated.size(), 1, 20000);
        QVERIFY2(updated.first().at(1).toString().startsWith("X-Plane did not answer: from its weather files for the departure time"),
                 qPrintable(updated.first().at(1).toString()));
        const WeatherBriefing wx = m_ctl->findMission(saved->id)->weather;
        QVERIFY2(wx.source.startsWith("X-Plane real weather, "), qPrintable(wx.source));
        QVERIFY(wx.find(dep)->metarRaw.contains("27012KT"));
    }

    // A departure later today: X-Plane has no file for it yet, so its newest one is used.
    void laterDepartureTakesXPlanesNewestFile() {
        QUdpSocket silent;
        QVERIFY(silent.bind(QHostAddress::LocalHost, 0));
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = silent.localPort();
        s.xplaneFolder = m_dir->filePath("xp2");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        const QDateTime now = QDateTime::currentDateTimeUtc();
        Mission m = newMission("VA-WX-5");
        m.departureDateTimeUtc = now.addSecs(3 * 3600).toString("yyyy-MM-ddTHH:mm");
        const QString dep = m_ctl->findAirport(m.departureAirportId)->icao;
        const QDateTime fileTime = now.addSecs(-1800);
        const QString folder = m_dir->filePath("xp2/Output/real weather");
        QDir().mkpath(folder);
        QFile f(folder + "/metar-" + fileTime.toString("yyyy-MM-dd-HH.mm") + ".txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        QVERIFY(f.write((dep + " " + fileTime.toString("ddHHmm") + "Z 09008KT 9999 FEW030 12/04 Q1020\n").toLatin1()) > 0);
        f.close();
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        const auto proxy = qScopeGuard([before = QNetworkProxy::applicationProxy()] { QNetworkProxy::setApplicationProxy(before); });
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));

        QSignalSpy updated(m_ctl.get(), &DispatchController::weatherUpdated);
        m_ctl->fetchWeather(saved->id);
        QTRY_VERIFY_WITH_TIMEOUT(updated.size() >= 1, 20000);
        const WeatherBriefing wx = m_ctl->findMission(saved->id)->weather;
        QVERIFY2(wx.source.startsWith("X-Plane real weather, "), qPrintable(updated.first().at(1).toString()));
        QVERIFY(wx.find(dep)->metarRaw.contains("09008KT"));
    }

    void webViewServesWeatherWithTheCodeOnly() {
        Mission m = newMission("VA-WEB-1");
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        m_ctl->setTrackedMissionId(saved->id);

        WeatherWebServer server(m_ctl.get());
        QVERIFY(server.start(QHostAddress::LocalHost, 0));
        const QString code = server.accessCode();
        QCOMPARE(code.size(), 6);
        QCOMPARE(m_ctl->data().settings.webServerCode, code); // the same code next time

        const WebReply page = webGet(server, "/");
        QCOMPARE(page.status, 200);
        QVERIFY(page.type.startsWith("text/html") && page.body.contains("app.js") && !page.body.contains(code.toLatin1()));
        QCOMPARE(webGet(server, "/app.js").status, 200);
        QCOMPARE(webGet(server, "/style.css").status, 200);
        QCOMPARE(webGet(server, "/../apron-dispatch-data.json?code=" + code).status, 404);
        QCOMPARE(webGet(server, "/api/state").status, 403);
        QCOMPARE(webGet(server, "/tiles/3/1/1").status, 403);
        QCOMPARE(server.connectedDevices(), 0);

        const WebReply state = webGet(server, "/api/state?code=" + code);
        QCOMPARE(state.status, 200);
        const QJsonObject o = QJsonDocument::fromJson(state.body).object();
        const QJsonObject plan = o["plan"].toObject();
        QCOMPARE(plan["mission"].toObject()["code"].toString(), QString("VA-WEB-1"));
        QCOMPARE(plan["route"].toArray().size(), 2);
        // The next answer is short: the tablet has the plan and the track already
        const auto next = [&]() {
            return QJsonDocument::fromJson(webGet(server, QString("/api/state?plan=%1&track=%2&code=%3")
                                                              .arg(o["planVersion"].toString(), o["trackVersion"].toString(), code)).body).object();
        };
        QVERIFY(!next().contains("plan") && !next().contains("track"));
        Mission changed = *saved;
        changed.arrivalAirportId = m_ctl->data().airports.at(2).id;
        QVERIFY(m_ctl->saveMission(changed));
        QVERIFY(next().contains("plan"));

        // Names only with the dispatcher's permission
        const auto board = [&]() { return webGet(server, "/api/kneeboard?code=" + code).body; };
        QVERIFY(QJsonDocument::fromJson(board()).object()["cards"].toArray().size() >= 2);
        QVERIFY(!board().contains("Capt. Test") && !board().contains("sheet"));
        // Checklists: the standard ones, those of the same type, its own
        const auto checklists = [&]() { return QJsonDocument::fromJson(board()).object(); };
        const auto firstTitle = [&]() { return checklists()["checklists"].toArray().first().toObject()["title"].toString(); };
        QCOMPARE(firstTitle(), QString("Before start"));
        QVERIFY(!board().contains("{FUEL}"));
        Aircraft own = *m_ctl->findAircraft(saved->aircraftId), twin = own;
        own.icaoType = twin.icaoType = "TWIN";
        twin.id.clear();
        twin.tailNumber = "F-TWIN";
        twin.checklists = "# Of the twin\nBattery ... ON";
        QVERIFY(m_ctl->saveAircraft(own) && m_ctl->saveAircraft(twin));
        QCOMPARE(firstTitle(), QString("Of the twin"));
        QVERIFY(checklists()["checklistNote"].toString().contains("F-TWIN"));
        own.checklists = "# Mine\nBattery ... ON";
        QVERIFY(m_ctl->saveAircraft(own));
        QCOMPARE(firstTitle(), QString("Mine"));
        QVERIFY(!checklists().contains("checklistNote"));
        // Emergency procedures: none without any, then those of the same type, then its own
        QVERIFY(!checklists().contains("emergencies"));
        const auto firstEmergency = [&]() { return checklists()["emergencies"].toArray().first().toObject()["title"].toString(); };
        twin.id = m_ctl->data().aircraft.last().id;
        twin.emergencyChecklists = "# Of the twin\nAlarm ... SILENCE";
        QVERIFY(m_ctl->saveAircraft(twin));
        QCOMPARE(firstEmergency(), QString("Of the twin"));
        QVERIFY(checklists()["emergencyNote"].toString().contains("F-TWIN"));
        own.emergencyChecklists = "# Mine\nAlarm ... SILENCE";
        QVERIFY(m_ctl->saveAircraft(own));
        QCOMPARE(firstEmergency(), QString("Mine"));
        QVERIFY(!checklists().contains("emergencyNote"));
        DispatchSettings settings = m_ctl->data().settings;
        settings.webServerBriefing = true;
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, settings));
        QVERIFY(QString::fromUtf8(board()).contains("CAPT. TEST", Qt::CaseInsensitive));
        QCOMPARE(webGet(server, "/api/kneeboard").status, 403);
        QCOMPARE(webGet(server, "/icon.png").type, QByteArray("image/png"));
        QCOMPARE(webGet(server, "/logo.png").type, QByteArray("image/png"));
        QVERIFY(!state.body.contains("Capt. Test")); // crew and passengers stay on the PC
        QCOMPARE(server.connectedDevices(), 1);
        QCOMPARE(webGet(server, "/api/radar?code=" + code).status, 200);
        QCOMPARE(webGet(server, "/tiles/3/9/1?code=" + code).status, 404); // outside the map
        const QJsonArray layers = QJsonDocument::fromJson(webGet(server, "/api/layers?code=" + code).body).array();
        QCOMPARE(layers.size(), weatherLayers().size());
        QCOMPARE(layers[2].toObject()["levels"].toArray().size(), 4);
        QCOMPARE(webGet(server, "/api/field?layer=nothing&level=0&code=" + code).status, 404);
        QCOMPARE(webGet(server, "/api/field?layer=wind&level=99&code=" + code).status, 404);
        QCOMPARE(webGet(server, "/api/field?layer=wind&level=0").status, 403);

        // Guessing is stopped, even with the right code afterwards
        const QString wrong = code == "000000" ? "000001" : "000000";
        for (int i = 0; i < 10; ++i) QCOMPARE(webGet(server, "/api/state?code=" + wrong).status, 403);
        QCOMPARE(webGet(server, "/api/state?code=" + code).status, 429);
        server.renewAccessCode();
        QVERIFY(server.accessCode() != code);
        QCOMPARE(webGet(server, "/api/state?code=" + code).status, 403);
        QCOMPARE(webGet(server, "/api/state?code=" + server.accessCode()).status, 200);
        QCOMPARE(m_ctl->data().settings.webServerCode, server.accessCode());
        server.stop();
        QVERIFY(!server.isRunning());
    }

    void init() {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_ctl = std::make_unique<DispatchController>(
            std::make_unique<JsonDataStore>(m_dir->filePath("data.json")));
        QVERIFY(m_ctl->data().airports.size() >= 3);
        QVERIFY(!m_ctl->data().aircraft.isEmpty());
    }

    void cleanup() {
        m_ctl.reset();
        m_dir.reset();
    }

    void missionCodesAreUnique() {
        const QString code = m_ctl->nextMissionCode();
        QVERIFY(!m_ctl->isMissionCodeTaken(code));
        QString err;
        const auto first = m_ctl->saveMission(newMission(code), &err);
        QVERIFY2(first.has_value(), qPrintable(err));
        QVERIFY(m_ctl->isMissionCodeTaken(code));
        QVERIFY(!m_ctl->isMissionCodeTaken(code, first->id));
        QVERIFY(m_ctl->nextMissionCode() != code);

        QVERIFY(!m_ctl->saveMission(newMission(code.toLower()), &err).has_value());
        QVERIFY(err.contains("already used"));
    }

    void newMissionsCannotStartSigned() {
        Mission m = newMission("VA-T-001");
        m.status = MissionStatus::Released;
        QString err;
        QVERIFY(!m_ctl->saveMission(m, &err).has_value());
        QVERIFY(!err.isEmpty());
    }

    void unknownReferencesAreRejected() {
        Mission m = newMission("VA-T-002");
        m.arrivalAirportId = "apt-does-not-exist";
        QString err;
        QVERIFY(!m_ctl->saveMission(m, &err).has_value());
        QVERIFY(err.contains("arrival"));
    }

    void briefingRequiresDispatcher() {
        setDispatcher("");
        const auto saved = m_ctl->saveMission(newMission("VA-T-003"));
        QVERIFY(saved);
        QString err;
        QVERIFY(!m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed, &err).has_value());
        QVERIFY(err.contains("dispatcher", Qt::CaseInsensitive));

        setDispatcher("D. Ispatcher");
        const auto briefed = m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed, &err);
        QVERIFY2(briefed.has_value(), qPrintable(err));
        QCOMPARE(briefed->dispatcherName, QString("D. Ispatcher"));
        QCOMPARE(briefed->picSignature, QString("Capt. Test"));
        QVERIFY(!briefed->briefedAtUtc.isEmpty());
        QVERIFY(!briefed->dispatchReleaseCode.isEmpty());
        QCOMPARE(briefed->signedFingerprint, dispatchFingerprint(*briefed));
    }

    void lifecycleCannotSkipSteps() {
        setDispatcher("D. Ispatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-T-004"));
        QVERIFY(saved);
        QString err;
        QVERIFY(!m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released, &err).has_value());
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed, &err).has_value());
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released, &err).has_value());
        // Completion only through post-flight records.
        QVERIFY(!m_ctl->transitionMissionStatus(saved->id, MissionStatus::Completed, &err).has_value());
        QVERIFY(m_ctl->allowedTransitionsFor(saved->id).contains(MissionStatus::InFlight));
    }

    void editingAReleasedPlanWithdrawsTheRelease() {
        setDispatcher("D. Ispatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-T-005"));
        QVERIFY(saved);
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed));
        auto released = m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released);
        QVERIFY(released);

        // Cosmetic edit (title is not covered by the release): status stays.
        Mission cosmetic = *released;
        cosmetic.title = "New title";
        auto after = m_ctl->saveMission(cosmetic);
        QVERIFY(after);
        QVERIFY((after->status) == (MissionStatus::Released));

        // Planning edit: back to Scheduled, sign-off cleared.
        Mission edited = *after;
        edited.arrivalAirportId = m_ctl->data().airports.at(2).id;
        after = m_ctl->saveMission(edited);
        QVERIFY(after);
        QVERIFY((after->status) == (MissionStatus::Scheduled));
        QVERIFY(after->briefedAtUtc.isEmpty());
        QVERIFY(after->dispatcherName.isEmpty());
    }

    void editsCannotOverwriteControllerOwnedFields() {
        setDispatcher("D. Ispatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-T-006"));
        QVERIFY(saved);
        const auto briefed = m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed);
        QVERIFY(briefed);
        Mission forged = *briefed;
        forged.dispatcherName = "Forged";
        forged.dispatchReleaseCode = "REL-FAKE";
        const auto after = m_ctl->saveMission(forged);
        QVERIFY(after);
        QCOMPARE(after->dispatcherName, QString("D. Ispatcher"));
        QCOMPARE(after->dispatchReleaseCode, briefed->dispatchReleaseCode);
    }

    void postFlightCompletesTheMission() {
        setDispatcher("D. Ispatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-T-007"));
        QVERIFY(saved);
        PostFlightRecord rec;
        rec.offBlockUtc = "2026-12-20T09:00";
        rec.takeoffUtc = "2026-12-20T09:10";
        rec.landingUtc = "2026-12-20T10:10";
        rec.onBlockUtc = "2026-12-20T10:15";
        rec.fuelOutLbs = 2000;
        rec.fuelInLbs = 900;
        rec.actualPic = "Capt. Test";
        QString err;
        QVERIFY(!m_ctl->recordPostFlight(saved->id, rec, &err).has_value()); // not released yet

        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released));
        PostFlightRecord bad = rec;
        bad.fuelInLbs = 5000;
        QVERIFY(!m_ctl->recordPostFlight(saved->id, bad, &err).has_value());

        const auto done = m_ctl->recordPostFlight(saved->id, rec, &err);
        QVERIFY2(done.has_value(), qPrintable(err));
        QVERIFY((done->status) == (MissionStatus::Completed));
        QVERIFY(done->postFlight.recorded);

        bool inLog = false;
        for (const auto& e : m_ctl->logbook()) inLog = inLog || e.missionId == saved->id;
        QVERIFY(inLog);
        QVERIFY(m_ctl->airframeTotalsFor(saved->aircraftId).trackedFlights >= 1);
    }

    void alternateAirportsCannotBeDeleted() {
        Mission m = newMission("VA-T-008");
        const QString altId = m_ctl->data().airports.last().id;
        m.alternateAirportId = altId;
        QVERIFY(m_ctl->saveMission(m));
        const DeleteResult res = m_ctl->deleteAirport(altId);
        QVERIFY(!res.ok);
        QVERIFY(m_ctl->findAirport(altId));
    }

    void duplicateIcaoAndTailAreRejected() {
        Airport copy = m_ctl->data().airports.first();
        copy.id.clear();
        QString err;
        QVERIFY(!m_ctl->saveAirport(copy, &err).has_value());
        QVERIFY(err.contains("already"));

        Aircraft ac = m_ctl->data().aircraft.first();
        ac.id.clear();
        ac.tailNumber = ac.tailNumber.toLower();
        QVERIFY(!m_ctl->saveAircraft(ac, &err).has_value());
        QVERIFY(err.contains("already"));
    }

    void pendingLnmAirportsAreSavedOnlyWhenUsed() {
        Airport used;
        used.id = QString(kPendingAirportPrefix) + "EGLF";
        used.icao = "EGLF";
        used.name = "Farnborough";
        used.city = "Farnborough";
        used.country = "United Kingdom";
        Airport unused = used;
        unused.id = QString(kPendingAirportPrefix) + "EGKB";
        unused.icao = "EGKB";

        Mission m = newMission("VA-T-009");
        m.arrivalAirportId = used.id;
        QString err;
        const auto saved = m_ctl->saveMissionWithAirports(m, {used, unused}, &err);
        QVERIFY2(saved.has_value(), qPrintable(err));
        const Airport* eglf = m_ctl->findAirportByIcao("EGLF");
        QVERIFY(eglf);
        QCOMPARE(saved->arrivalAirportId, eglf->id);
        QVERIFY(!eglf->id.startsWith(kPendingAirportPrefix));
        QVERIFY(!m_ctl->findAirportByIcao("EGKB"));
    }

    void runwayImportFillsDirectoryAirports() {
        QVERIFY(m_ctl->findAirportByIcao("LFPB"));
        const RunwayImportResult res = m_ctl->importRunwayDatabase(kRunwaysCsv, true);
        QVERIFY2(res.ok, qPrintable(res.error));
        QVERIFY(res.airportsUpdated >= 1);
        const Airport* lfpb = m_ctl->findAirportByIcao("LFPB");
        QCOMPARE(lfpb->runways.size(), 1);
        QCOMPARE(lfpb->runways.first().lengthFt, 9843);
        QVERIFY(m_ctl->hasRunwayCache());
    }

    void automaticRunwaysFillExistingAirports() {
        QVERIFY(m_ctl->findAirportByIcao("LFPB")->runways.isEmpty());
        QSignalSpy dialogs(m_ctl.get(), &DispatchController::runwayDownloadFinished);
        m_ctl->enableAutomaticRunways(writeRunwaySource());
        QTRY_COMPARE(m_ctl->findAirportByIcao("LFPB")->runways.size(), 1);
        QVERIFY(m_ctl->hasRunwayCache());
        QCOMPARE(dialogs.count(), 0); // background work must not pop up a result dialog
    }

    void automaticRunwaysFillAddedAirport() {
        // Start with every airport complete, so nothing is downloaded until one is added.
        Runway own;
        own.leIdent = "01";
        own.heIdent = "19";
        own.lengthFt = 1234;
        const QList<Airport> airports = m_ctl->data().airports;
        for (Airport a : airports) {
            a.runways = {own};
            QVERIFY(m_ctl->saveAirport(a));
        }
        m_ctl->enableAutomaticRunways(writeRunwaySource(QByteArray(kRunwaysCsv).replace("LFPB", "LFPN")));
        QTest::qWait(50);
        QVERIFY(!m_ctl->hasRunwayCache());

        Airport added;
        added.icao = "lfpn";
        added.name = "Toussus";
        QVERIFY(m_ctl->saveAirport(added));
        QTRY_COMPARE(m_ctl->findAirportByIcao("LFPN")->runways.size(), 1);
        QCOMPARE(m_ctl->findAirportByIcao("LFPN")->runways.first().lengthFt, 9843);
        // Existing (hand-edited) runways survive the automatic import.
        QCOMPARE(m_ctl->findAirportByIcao("LFPB")->runways.first().lengthFt, 1234);
    }

    void automaticRunwaysUseFreshCacheWithoutDownloading() {
        QFile cache(m_ctl->runwayCachePath());
        QVERIFY(cache.open(QIODevice::WriteOnly));
        cache.write(kRunwaysCsv);
        cache.close();
        QSignalSpy messages(m_ctl.get(), &DispatchController::statusMessage);
        m_ctl->enableAutomaticRunways(writeRunwaySource());
        QCOMPARE(m_ctl->findAirportByIcao("LFPB")->runways.size(), 1);
        // Other airports are not in the list; a fresh cache means asking again is pointless.
        for (const auto& m : messages) QVERIFY(!m.first().toString().startsWith("DOWNLOADING"));
    }

    void airportsNearComeFromTheListAndTheDirectory() {
        const Airport paris = *m_ctl->findAirportByIcao("LFPB");
        NearbyRequest request;
        request.latitude = paris.latitude;
        request.longitude = paris.longitude;
        const auto codes = [&]() {
            QStringList out;
            for (const NearbyAirport& a : m_ctl->airportsNear(request, nullptr)) out << a.field.icao;
            return out;
        };
        QCOMPARE(codes().value(0), QString("LFPB")); // of the directory, without a list
        QVERIFY(!codes().contains("LFAT"));
        QFile cache(m_ctl->runwayCachePath());
        QVERIFY(cache.open(QIODevice::WriteOnly));
        const QByteArray header = kRunwaysCsv.left(kRunwaysCsv.indexOf('\n') + 1);
        cache.write(header + "9,9,\"LFAT\",6070,130,\"ASP\",1,0,\"13\",50.52,1.61,36,133,,\"31\",50.51,1.63,36,313,\n");
        cache.close();
        QVERIFY(codes().contains("LFAT"));
        request.minRunwayFt = 7000;
        QVERIFY(!codes().contains("LFAT"));
        QVERIFY(m_ctl->airportsAroundAircraft().isEmpty()); // X-Plane is not connected
    }

    void automaticRunwaysRetryAfterFailure() {
        QSignalSpy dialogs(m_ctl.get(), &DispatchController::runwayDownloadFinished);
        QSignalSpy messages(m_ctl.get(), &DispatchController::statusMessage);
        m_ctl->enableAutomaticRunways(QUrl::fromLocalFile(m_dir->filePath("source.csv"))); // not there yet
        QTRY_VERIFY(!messages.isEmpty() &&
                    messages.last().first().toString().startsWith("AUTOMATIC RUNWAY DOWNLOAD FAILED"));
        QCOMPARE(dialogs.count(), 0);
        writeRunwaySource();
        QVERIFY(m_ctl->saveAirport(*m_ctl->findAirportByIcao("LFPB")).has_value());
        QTRY_COMPARE(m_ctl->findAirportByIcao("LFPB")->runways.size(), 1);
    }

    // An airport brings its stands with it, whichever way it is added
    void automaticStandsFillAirports() {
        const QString scenery = m_dir->filePath("xp/Global Scenery/Global Airports/Earth nav data");
        QVERIFY(QDir().mkpath(scenery));
        const auto writeStands = [&](const QByteArray& airports) {
            QFile f(scenery + "/apt.dat");
            return f.open(QIODevice::WriteOnly) && f.write("I\n1200 Version\n\n" + airports + "99\n") > 0;
        };
        QVERIFY(writeStands("1 218 0 0 LFPB Le Bourget\n1050 120000 ATIS\n1300 48.94 2.43 114 tie_down jets Alpha 1\n1300 48.95 2.44 206 gate jets Alpha 2\n"
                            "1 538 0 0 LFPN Toussus\n1300 48.75 2.11 70 tie_down props Grass 1\n"
                            "1 600 0 0 LFPK Coulommiers\n1300 48.83 3.01 90 tie_down props Ramp K\n"));
        const auto stands = [&](const QString& icao) {
            const Airport* a = m_ctl->findAirportByIcao(icao);
            return a ? static_cast<int>(a->parkingSpots.size()) : -1;
        };
        const auto added = [](const QString& icao) {
            Airport a;
            a.icao = icao;
            a.name = icao;
            return a;
        };
        QSignalSpy messages(m_ctl.get(), &DispatchController::statusMessage);
        const auto said = [&](const QString& text) {
            return std::any_of(messages.cbegin(), messages.cend(), [&](const auto& m) { return m.first().toString().contains(text); });
        };
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneFolder = m_dir->filePath("xp");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        QCOMPARE(stands("LFPB"), 0); // nothing is read before it is turned on

        // Airports that are in the directory already, but not over stands of the user's own
        Airport own = added("LFPK");
        ParkingSpot mine;
        mine.name = "MY HANGAR";
        own.parkingSpots = {mine};
        QVERIFY(m_ctl->saveAirport(own));
        m_ctl->enableAutomaticStands();
        QVERIFY(m_ctl->saveAirport(added("lfpn"))); // while the search is running
        QTRY_COMPARE(stands("LFPB"), 2);
        QTRY_COMPARE(stands("LFPN"), 1);
        QCOMPARE(m_ctl->findAirportByIcao("LFPK")->parkingSpots.first().name, QString("MY HANGAR"));
        QVERIFY(said("2 PARKING STANDS ADDED TO 1 AIRPORT(S), RADIO FREQUENCIES ADDED TO 1"));
        QCOMPARE(m_ctl->findAirportByIcao("LFPB")->frequencies.size(), 1);

        // Deleted and brought back, or added by a lookup
        QVERIFY(m_ctl->deleteAirport(m_ctl->findAirportByIcao("LFPN")->id).ok);
        QCOMPARE(m_ctl->importAirportsFromApi({added("LFPN")}).added, 1);
        QTRY_COMPARE(stands("LFPN"), 1);

        // Not known to X-Plane: no stands, until the settings are saved with new scenery
        QVERIFY(m_ctl->saveAirport(added("LFZZ")));
        QTest::qWait(200);
        QCOMPARE(stands("LFZZ"), 0);
        QVERIFY(writeStands("1 100 0 0 LFZZ Strip\n1300 48.0 2.0 70 tie_down props Strip 1\n"));
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        QTRY_COMPARE(stands("LFZZ"), 1);

        // Closing the program does not wait for a search, nor crash on one
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        m_ctl.reset();
    }

    void planningUsesTheForecastOfTheFlight() {
        const QString wx = m_dir->filePath("xp") + "/Output/real weather";
        QVERIFY(QDir().mkpath(wx));
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDateTime hour(now.date(), QTime(now.time().hour(), 0), QTimeZone::utc());
        const auto writeForecast = [&](const QDateTime& valid) {
            const QString name = wx + "/GRIB-" + valid.toString("yyyy-MM-dd-HH.mm") + "-ZULU-";
            const auto dated = [&](QByteArray message) { // the sample is for a fixed day
                message[28] = static_cast<char>(valid.date().year() >> 8);
                message[29] = static_cast<char>(valid.date().year() & 0xFF);
                message[30] = static_cast<char>(valid.date().month());
                message[31] = static_cast<char>(valid.date().day());
                message[32] = static_cast<char>(valid.time().hour());
                return message;
            };
            const QList<qint64> v(12, 0);
            const auto write = [](const QString& path, const QByteArray& bytes) {
                QFile f(path);
                return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
            };
            return write(name + "ccov.grib", dated(gribMessage(6, 3, 0, v)) + dated(gribMessage(6, 4, 0, v)) + dated(gribMessage(6, 5, 0, v))) &&
                   write(name + "prcp.grib", dated(gribMessage(1, 7, 0, v)));
        };
        const QDateTime later = hour.addSecs(12 * 3600);
        QVERIFY(writeForecast(hour) && writeForecast(later));
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneFolder = m_dir->filePath("xp");
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        QCOMPARE(m_ctl->xplaneForecastTimes(), (QList<QDateTime>{hour, later}));
        QVERIFY(m_ctl->xplaneForecast());
        QCOMPARE(m_ctl->xplaneForecast()->validUtc, hour);
        QCOMPARE(m_ctl->xplaneForecast(nullptr, later)->validUtc, later);

        Mission m = newMission("VA-FCST");
        m.arrivalAirportId = m.departureAirportId; // short: the middle of the flight is near its departure
        const auto usedFor = [&](const QDateTime& departure) {
            m.departureDateTimeUtc = departure.toString("yyyy-MM-ddTHH:mm");
            const WeatherForecastPtr f = m_ctl->xplaneForecast(nullptr, m_ctl->forecastTimeFor(m));
            return f ? f->validUtc : QDateTime();
        };
        QCOMPARE(usedFor(later.addSecs(-1800)), later);
        QCOMPARE(usedFor(hour.addSecs(7200)), hour);
        QCOMPARE(usedFor(later.addDays(3)), hour);  // no file for then
        QCOMPARE(usedFor(hour.addDays(-3)), hour);  // in the past: flown now, if at all
    }

    void metricsCacheFollowsChanges() {
        const auto saved = m_ctl->saveMission(newMission("VA-T-010"));
        QVERIFY(saved);
        const MissionMetrics* met = m_ctl->metricsFor(saved->id);
        QVERIFY(met);
        const int before = met->distanceNm;
        Mission edited = *saved;
        edited.arrivalAirportId = m_ctl->data().airports.at(2).id;
        QVERIFY(m_ctl->saveMission(edited));
        met = m_ctl->metricsFor(saved->id);
        QVERIFY(met);
        QVERIFY(met->distanceNm != before);
    }

    // ---- Aircraft files --------------------------------------------------------------------------
    void aircraftFileGivesTheFleetItsTables() {
        QTemporaryDir dir;
        const QString example = QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json";
        Aircraft jet;
        jet.tailNumber = "F-TEST";
        jet.icaoType = "EXLJ";
        jet.model = "Example Light Jet";
        {
            DispatchController ctl(std::make_unique<JsonDataStore>(dir.filePath("data.json")));
            const auto saved = ctl.saveAircraft(jet);
            QVERIFY(saved);
            QVERIFY(!ctl.performanceTablesFor(&*saved));
            QString err;
            QVERIFY(!ctl.importAircraftFile(dir.filePath("data.json"), &err));
            QVERIFY(err.contains("not an aircraft file"));
            QVERIFY(!QFile::exists(ctl.aircraftFilesFolder()));

            QSignalSpy changed(&ctl, &DispatchController::dataChanged);
            const auto added = ctl.importAircraftFile(example, &err);
            QVERIFY2(added, qPrintable(err));
            QCOMPARE(changed.count(), 1);
            QVERIFY(ctl.performanceTablesFor(ctl.findAircraft(saved->id)));
            QVERIFY(ctl.importAircraftFile(ctl.aircraftFilesFolder() + "/example-light-jet.json", &err)); // the same file
            QCOMPARE(ctl.aircraftFiles().types.size(), 1);

            Mission m = ctl.data().missions.first();
            m.aircraftId = saved->id;
            QVERIFY(ctl.computeMetrics(m).flightProfile.has_value());
        }
        DispatchController again(std::make_unique<JsonDataStore>(dir.filePath("data.json")));
        QCOMPARE(again.aircraftFiles().types.size(), 1);
        QVERIFY(again.aircraftFiles().problems.isEmpty());
    }

    void aircraftFilesAreReadWhileTheProgramRuns() {
        QFile in(QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json");
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QByteArray example = in.readAll();
        const auto put = [](const QString& path, const QByteArray& json) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(json) == json.size();
        };
        Aircraft jet = m_ctl->data().aircraft.first();
        jet.icaoType = "EXLJ";
        QVERIFY(m_ctl->saveAircraft(jet));
        const auto tables = [&] { return m_ctl->performanceTablesFor(m_ctl->findAircraft(jet.id)); };
        const QString ownFolder = m_ctl->aircraftFilesFolder();
        const QString documents = m_dir->filePath("Documents/Apron Dispatch/Aircraft Files");
        QVERIFY(!QFile::exists(documents));
        m_ctl->watchAircraftFiles(documents);
        QVERIFY(QFile::exists(documents)); // so that it can be found
        QCOMPARE(m_ctl->aircraftFilesFolder(), documents);
        QVERIFY(!tables());

        QSignalSpy changed(m_ctl.get(), &DispatchController::aircraftFilesChanged);
        QSignalSpy status(m_ctl.get(), &DispatchController::statusMessage);
        const QString file = documents + "/jet.json";
        QVERIFY(put(file, example));
        QTRY_COMPARE(changed.count(), 1);
        QVERIFY(tables());
        QCOMPARE(status.last().first().toString(), QString("AIRCRAFT FILE LOADED: EXAMPLE LIGHT JET"));

        QVERIFY(put(file, QByteArray(example).replace("\"mtowLbs\": 12500", "\"mtowLbs\": 12400"))); // edited
        QTRY_COMPARE(changed.count(), 2);
        QCOMPARE(tables()->weights.mtowLbs, 12400);

        QVERIFY(put(file, example.left(example.size() / 2))); // a mistake, or half of a slow copy
        QTRY_COMPARE(changed.count(), 3);
        QVERIFY(!tables());
        QCOMPARE(m_ctl->aircraftFiles().problems.size(), 1);
        QVERIFY(status.last().first().toString().startsWith("AIRCRAFT FILE NOT USED: jet.json"));
        QVERIFY(put(file, example));
        QTRY_COMPARE(changed.count(), 4);
        QVERIFY(tables());
        QVERIFY(m_ctl->aircraftFiles().problems.isEmpty());

        QVERIFY(QFile::remove(file));
        QTRY_COMPARE(changed.count(), 5);
        QVERIFY(!tables());
        QCOMPARE(status.last().first().toString(), QString("AIRCRAFT FILE REMOVED: EXAMPLE LIGHT JET"));

        // The folder next to the data file still counts, also when it is made later.
        QVERIFY(QDir().mkpath(ownFolder));
        QVERIFY(put(ownFolder + "/example-light-jet.json", example));
        m_ctl->reloadAircraftFiles();
        QVERIFY(tables());
        QCOMPARE(m_ctl->aircraftFileTarget("C:/x/example-light-jet.json"), ownFolder + "/example-light-jet.json");
        QCOMPARE(m_ctl->aircraftFileTarget("C:/x/other.json"), documents + "/other.json");

        // A file added from the menu is loaded at once, and not a second time when the folder reports it.
        QVERIFY(QFile::remove(ownFolder + "/example-light-jet.json"));
        QTRY_COMPARE(changed.count(), 6);
        QVERIFY(m_ctl->importAircraftFile(in.fileName()));
        QVERIFY(QFile::exists(documents + "/example-light-jet.json"));
        QVERIFY(tables());
        QTest::qWait(1200);
        QCOMPARE(changed.count(), 6);
    }

    void aircraftFolderThatCannotBeMadeIsLeftOut() {
        const QString own = m_ctl->aircraftFilesFolder();
        QFile blocker(m_dir->filePath("blocked"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        QSignalSpy status(m_ctl.get(), &DispatchController::statusMessage);
        m_ctl->watchAircraftFiles(m_dir->filePath("blocked/Aircraft Files"));
        QCOMPARE(m_ctl->aircraftFilesFolder(), own);
        QVERIFY(status.first().first().toString().startsWith("COULD NOT CREATE "));
    }

    void simBriefPlanStartsAMission() {
        Aircraft ac = m_ctl->data().aircraft.first();
        ac.id.clear();
        ac.tailNumber = "F-TEST";
        const auto saved = m_ctl->saveAircraft(ac);
        QVERIFY(saved);
        const auto plan = parseSimBriefPlan(simBriefSample());
        QVERIFY(plan);
        const PlanDraft draft = m_ctl->buildDraftMissionFromSimBrief(*plan);
        QCOMPARE(draft.mission.aircraftId, saved->id);
        QCOMPARE(draft.mission.departureDateTimeUtc, QString("2026-12-20T09:00"));
        QVERIFY(draft.mission.operationalNotes.startsWith("SIMBRIEF TST42: "));
        for (const Airport& a : draft.pendingAirports) QVERIFY(a.country == "Imported (SimBrief)");
        QString err;
        const auto mission = m_ctl->saveMissionWithAirports(draft.mission, draft.pendingAirports, &err);
        QVERIFY2(mission, qPrintable(err));
        QCOMPARE(m_ctl->findAirport(mission->alternateAirportId)->icao, QString("EGHH"));
        const MissionMetrics met = m_ctl->computeMetrics(*mission);
        QCOMPARE(met.distanceNm, 583);
        QCOMPARE(met.cruiseAltitudeFt, 36000);
    }

    void changedAircraftFileIsReportedAfterSigning() {
        const QString example = QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json";
        QVERIFY(m_ctl->importAircraftFile(example));
        Aircraft jet = m_ctl->data().aircraft.first();
        jet.icaoType = "EXLJ";
        QVERIFY(m_ctl->saveAircraft(jet));
        setDispatcher("D. Ispatcher");
        Mission m = newMission("VA-T-AF");
        m.aircraftId = jet.id;
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        const auto briefed = m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed);
        QVERIFY(briefed);
        QVERIFY(briefed->signedAircraftFile.startsWith("Example Light Jet, revision 2 ["));
        const auto reported = [&] {
            const auto& alerts = m_ctl->metricsFor(saved->id)->alerts;
            return std::any_of(alerts.begin(), alerts.end(), [](const MissionAlert& a) { return a.title == "AIRCRAFT FILE CHANGED"; });
        };
        QVERIFY(!reported());

        QFile in(example);
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QString changed = m_dir->filePath("example-light-jet.json");
        QFile out(changed);
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write(in.readAll().replace("\"mtowLbs\": 12500", "\"mtowLbs\": 12400")) > 0);
        out.close();
        QVERIFY(m_ctl->importAircraftFile(changed)); // same name and revision, other figures
        QVERIFY(reported());
        QVERIFY(m_ctl->saveMission(*m_ctl->findMission(saved->id))); // saving without a change signs nothing
        QVERIFY(reported());
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released));
        QVERIFY(!reported());
    }

    void trackIsKeptWithThePostFlightRecord() {
        setDispatcher("D. Spatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-TRK-1"));
        QVERIFY(saved);
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released));
        const Airport* dep = m_ctl->findAirport(saved->departureAirportId);
        QVERIFY(dep);
        const float depLat = static_cast<float>(dep->latitude);
        const float depLon = static_cast<float>(dep->longitude);
        FakeSimulator sim;
        sim.values = {{"sim/flightmodel/position/latitude", depLat}, {"sim/flightmodel/position/longitude", depLon},
                      {"sim/flightmodel/position/elevation", 100.0f}, {"sim/flightmodel/position/y_agl", 0.0f},
                      {"sim/flightmodel/position/groundspeed", 0.0f}, {"sim/flightmodel/failures/onground_any", 1.0f}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        m_ctl->setTrackedMissionId(saved->id);
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->isXPlaneConnected() && !m_ctl->flightTrack().isEmpty());

        sim.values["sim/flightmodel/failures/onground_any"] = 0.0f;
        sim.values["sim/flightmodel/position/y_agl"] = 900.0f;
        sim.values["sim/flightmodel/position/elevation"] = 1000.0f;
        sim.values["sim/flightmodel/position/groundspeed"] = 120.0f;
        sim.values["sim/flightmodel/position/latitude"] = depLat + 0.01f;
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen);
        sim.values["sim/flightmodel/position/latitude"] = depLat + 0.02f;
        QTRY_VERIFY(m_ctl->flightTrack().size() >= 3);
        QVERIFY(!m_ctl->hasSavedTrack(saved->id));

        PostFlightRecord rec;
        rec.offBlockUtc = "2026-12-20T09:00";
        rec.takeoffUtc = "2026-12-20T09:10";
        rec.landingUtc = "2026-12-20T10:00";
        rec.onBlockUtc = "2026-12-20T10:10";
        rec.fuelOutLbs = 2000;
        rec.fuelInLbs = 1000;
        rec.actualPic = "Capt. Test";
        rec.landings = 1;
        QString err;
        QVERIFY2(m_ctl->recordPostFlight(saved->id, rec, &err), qPrintable(err));
        QVERIFY(m_ctl->hasSavedTrack(saved->id));
        const auto track = m_ctl->savedTrack(saved->id);
        QCOMPARE(track.size(), m_ctl->flightTrack().size());
        QVERIFY(std::abs(track.last().latitude - (dep->latitude + 0.02)) < 1e-4);
        QVERIFY(!m_ctl->hasSavedTrack("../apron-dispatch-data")); // an id is never a path
        m_ctl->disconnectXPlane();
        // The track goes with its mission, but only when the program closes: the deletion can be undone
        QVERIFY(m_ctl->deleteMission(saved->id) && m_ctl->undo());
        QVERIFY(m_ctl->hasSavedTrack(saved->id));
        const QString file = QFileInfo(m_ctl->storageLocation()).absolutePath() + "/tracks/" + saved->id + ".json";
        QVERIFY(QFile::exists(file));
        QVERIFY(m_ctl->deleteMission(saved->id));
        m_ctl.reset();
        QVERIFY(!QFile::exists(file));
    }

    // Closing the program, or a crash, in the middle of a flight must not lose its times and its track.
    void flightRecordingSurvivesARestart() {
        setDispatcher("D. Spatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-LIVE-1"));
        QVERIFY(saved);
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released));
        const Airport* dep = m_ctl->findAirport(saved->departureAirportId);
        QVERIFY(dep);
        const float depLat = static_cast<float>(dep->latitude);
        const float depLon = static_cast<float>(dep->longitude);
        FakeSimulator sim;
        sim.values = {{"sim/flightmodel/position/latitude", depLat}, {"sim/flightmodel/position/longitude", depLon},
                      {"sim/flightmodel/position/elevation", 100.0f}, {"sim/flightmodel/position/y_agl", 0.0f},
                      {"sim/flightmodel/position/groundspeed", 10.0f}, {"sim/flightmodel/failures/onground_any", 1.0f}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        m_ctl->setTrackedMissionId(saved->id);
        m_ctl->connectXPlane();
        QTRY_VERIFY(!m_ctl->flightMilestones().offBlockUtc.isEmpty());
        sim.values["sim/flightmodel/failures/onground_any"] = 0.0f;
        sim.values["sim/flightmodel/position/y_agl"] = 900.0f;
        sim.values["sim/flightmodel/position/latitude"] = depLat + 0.01f;
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen && m_ctl->flightTrack().size() >= 2);
        const LiveFlightMilestones before = m_ctl->flightMilestones();
        const qsizetype points = m_ctl->flightTrack().size();

        const QString data = m_dir->filePath("data.json");
        const QString live = m_dir->filePath("live-flight.json");
        QVERIFY(QFile::exists(live)); // written at the takeoff already: a crash asks nobody
        const auto restart = [&]() {
            m_ctl.reset();
            m_ctl = std::make_unique<DispatchController>(std::make_unique<JsonDataStore>(data));
        };
        restart();
        QCOMPARE(m_ctl->trackedMissionId(), saved->id);
        QVERIFY(m_ctl->flightMilestones().airborneSeen);
        QCOMPARE(m_ctl->flightMilestones().offBlockUtc, before.offBlockUtc);
        QCOMPARE(m_ctl->flightMilestones().takeoffUtc, before.takeoffUtc);
        QVERIFY(m_ctl->flightTrack().size() >= points);

        // It goes on where it stopped
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->isXPlaneConnected());
        sim.values["sim/flightmodel/position/local_vy"] = -1.5f; // 295 fpm down
        sim.values["sim/flightmodel/position/latitude"] = depLat + 0.03f;
        QTRY_VERIFY(m_ctl->flightTrack().last().latitude > depLat + 0.025);
        sim.values["sim/flightmodel/failures/onground_any"] = 1.0f;
        QTRY_VERIFY(!m_ctl->flightMilestones().landingUtc.isEmpty());
        QCOMPARE(m_ctl->flightMilestones().landings, 1);
        QCOMPARE(m_ctl->flightMilestones().takeoffUtc, before.takeoffUtc);
        m_ctl->disconnectXPlane();

        // A second copy of the program neither shows nor touches it
        {
            DispatchController second(std::make_unique<JsonDataStore>(data));
            QVERIFY(second.isReadOnly());
            second.clearFlightTrackAndMilestones();
        }
        QVERIFY(QFile::exists(live));

        // A finished flight is not brought back
        PostFlightRecord rec;
        rec.offBlockUtc = "2026-12-20T09:00";
        rec.takeoffUtc = "2026-12-20T09:10";
        rec.landingUtc = "2026-12-20T10:00";
        rec.onBlockUtc = "2026-12-20T10:10";
        rec.fuelOutLbs = 2000;
        rec.fuelInLbs = 1000;
        rec.actualPic = "Capt. Test";
        rec.landings = 1;
        QString err;
        QVERIFY2(m_ctl->recordPostFlight(saved->id, rec, &err), qPrintable(err));
        QVERIFY(m_ctl->hasSavedTrack(saved->id));
        QVERIFY(!QFile::exists(live));
        const Debrief debrief = m_ctl->debriefOf(saved->id);
        QVERIFY(debrief.available && debrief.measured);
        QVERIFY2(debrief.headline.contains("LANDING 295 FPM, NORMAL"), qPrintable(debrief.headline));
        restart();
        QVERIFY(!m_ctl->flightMilestones().hasAnyMilestone() && m_ctl->flightTrack().isEmpty());
    }

    void oldUnfinishedRecordingIsNotRestored() {
        const QString id = m_ctl->saveMission(newMission("VA-LIVE-2"))->id;
        const auto restored = [&](int hoursAgo, bool airborne, const QString& landing) {
            m_ctl.reset();
            LiveRecording r;
            r.savedUtc = QDateTime::currentDateTimeUtc().addSecs(-hoursAgo * 3600);
            r.milestones.missionId = id;
            r.milestones.offBlockUtc = "2026-12-20T09:00";
            r.milestones.airborneSeen = airborne;
            r.milestones.landingUtc = landing;
            if (!saveLiveRecording(m_dir->filePath("live-flight.json"), r)) return false;
            m_ctl = std::make_unique<DispatchController>(std::make_unique<JsonDataStore>(m_dir->filePath("data.json")));
            return m_ctl->flightMilestones().hasAnyMilestone();
        };
        QVERIFY(restored(0, false, {}));
        QVERIFY(!restored(2, false, {})); // a taxi that led nowhere
        QVERIFY(restored(2, true, {}));
        QVERIFY(!restored(30, true, {}));
        QVERIFY(restored(30, true, "2026-12-20T10:00")); // only its post-flight record is missing
    }

    void linkLostOverTheLandingKeepsTheFlight() {
        const auto m = releasedMission("VA-GAP-1");
        QVERIFY(m);
        FakeSimulator sim;
        QVERIFY(takeOff(sim, *m));
        const QString takeoff = m_ctl->flightMilestones().takeoffUtc;
        // Away from the departure first
        const float lat = sim.values["sim/flightmodel/position/latitude"];
        for (int i = 1; i <= 6; ++i) {
            sim.values["sim/flightmodel/position/latitude"] = lat + i * 0.03f; // steps of 1.8 NM: no jump
            QTRY_VERIFY(m_ctl->flightTrack().last().latitude > lat + i * 0.03 - 0.005);
        }
        m_ctl->disconnectXPlane();
        sim.values["sim/flightmodel/position/latitude"] = lat + 0.22f; // 2.4 NM further
        sim.values["sim/flightmodel/failures/onground_any"] = 1.0f;
        QTest::qWait(6200);
        m_ctl->connectXPlane();
        QTRY_VERIFY(!m_ctl->flightMilestones().landingUtc.isEmpty());
        QCOMPARE(m_ctl->flightMilestones().landings, 1);
        QCOMPARE(m_ctl->flightMilestones().takeoffUtc, takeoff);
        QVERIFY(m_ctl->flightTrack().size() > 6);
    }

    void landingWhileTheProgramWasClosedCompletesTheMission() {
        const auto m = releasedMission("VA-GAP-2");
        QVERIFY(m);
        QVERIFY(m_ctl->transitionMissionStatus(m->id, MissionStatus::InFlight));
        const Airport arr = *m_ctl->findAirport(m->arrivalAirportId);
        const Airport dep = *m_ctl->findAirport(m->departureAirportId);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto stamp = [](const QDateTime& t) { return t.toString("yyyy-MM-ddTHH:mm"); };
        FakeSimulator sim;
        // Closed 20 minutes ago, 60 NM from the arrival at 360 kt
        const auto restoreAndConnect = [&](const Airport& parkedAt) {
            m_ctl.reset();
            LiveRecording r;
            r.savedUtc = now.addSecs(-1200);
            r.milestones.missionId = m->id;
            r.milestones.airborneSeen = true;
            r.milestones.offBlockUtc = stamp(now.addSecs(-4000));
            r.milestones.takeoffUtc = stamp(now.addSecs(-3600));
            r.milestones.fuelOutLbs = 5000;
            for (int i = 0; i < 3; ++i) {
                TrackPoint p;
                p.latitude = arr.latitude + 1.04 - i * 0.02;
                p.longitude = arr.longitude;
                p.groundSpeedKts = 360.0;
                p.epochSec = now.toSecsSinceEpoch() - 1224 + i * 12;
                r.track << p;
            }
            if (!saveLiveRecording(m_dir->filePath("live-flight.json"), r)) return false;
            m_ctl = std::make_unique<DispatchController>(std::make_unique<JsonDataStore>(m_dir->filePath("data.json")));
            parkAt(sim, parkedAt);
            sim.values["sim/flightmodel/weight/m_fuel_total"] = 1000.0f;
            DispatchSettings s = m_ctl->data().settings;
            s.xplaneHost = "127.0.0.1";
            s.xplaneUdpPort = sim.port();
            m_ctl->saveSettings(m_ctl->data().defaultCaptain, s);
            m_ctl->connectXPlane();
            return QTest::qWaitFor([this]() { return m_ctl->isXPlaneConnected(); });
        };

        // Started again at the departure: that is no landing
        QVERIFY(restoreAndConnect(dep));
        QTRY_VERIFY(!m_ctl->flightMilestones().airborneSeen);
        QVERIFY(m_ctl->flightMilestones().landingUtc.isEmpty());
        QVERIFY(m_ctl->findMission(m->id)->status == MissionStatus::InFlight);

        QVERIFY(restoreAndConnect(arr));
        QTRY_VERIFY(m_ctl->findMission(m->id)->status == MissionStatus::Completed);
        const PostFlightRecord rec = m_ctl->findMission(m->id)->postFlight;
        const qint64 landedAgo = parseUtcDateTime(rec.landingUtc).secsTo(now);
        QVERIFY2(landedAgo > 480 && landedAgo < 720, qPrintable(rec.landingUtc)); // 60 NM at 360 kt after it was closed
        QVERIFY(rec.remarks.contains("an estimate"));
    }

    void flownFlightsTellTheRealFuelBurn() {
        // Three flights, each with 20 % more trip fuel than its plan
        QStringList ids;
        const auto alertsOf = [&](const Mission& m) {
            QStringList titles;
            for (const MissionAlert& a : m_ctl->metricsFor(m.id)->alerts) titles << a.title;
            return titles;
        };
        for (int i = 0; i < 3; ++i) {
            const auto m = releasedMission(QString("VA-BURN-%1").arg(i));
            QVERIFY(m);
            QVERIFY(!alertsOf(*m).contains("BURNS MORE FUEL THAN PLANNED"));
            const FuelPlan plan = m_ctl->metricsFor(m->id)->fuel;
            QVERIFY(plan.tripFuelLbs > 100);
            PostFlightRecord r;
            r.recorded = true;
            const QString day = QString("2026-12-1%1T").arg(i);
            r.offBlockUtc = day + "09:00";
            r.takeoffUtc = day + "09:10";
            r.landingUtc = day + "10:50";
            r.onBlockUtc = day + "11:00";
            r.actualPic = "P. Ilot";
            r.fuelOutLbs = plan.totalRequiredLbs + plan.tripFuelLbs;
            r.fuelInLbs = r.fuelOutLbs - plan.taxiFuelLbs - qRound(plan.tripFuelLbs * 1.2);
            r.landings = 1;
            QString err;
            QVERIFY2(m_ctl->recordPostFlight(m->id, r, &err), qPrintable(err));
            ids << m->id;
        }
        const QString tail = m_ctl->findMission(ids.first())->aircraftId;
        const BurnHistory burn = m_ctl->burnHistoryOf(tail);
        QCOMPARE(burn.flights.size(), 3);
        QCOMPARE(burn.measuredPct, 20);
        QCOMPARE(describeBurn(burn), QString("The last 3 flights burned 20 % more than the plan says without a correction."));

        const auto next = releasedMission("VA-BURN-9");
        QVERIFY(next && alertsOf(*next).contains("BURNS MORE FUEL THAN PLANNED"));
        const FuelPlan before = m_ctl->metricsFor(next->id)->fuel, flown = m_ctl->metricsFor(ids.first())->fuel;
        Aircraft ac = *m_ctl->findAircraft(tail);
        ac.burnCorrectionPct = burn.measuredPct;
        QVERIFY(m_ctl->saveAircraft(ac));
        const FuelPlan after = m_ctl->metricsFor(next->id)->fuel;
        QVERIFY2(std::abs(after.tripFuelLbs - before.tripFuelLbs * 1.2) <= before.tripFuelLbs * 0.01, qPrintable(QString::number(after.tripFuelLbs)));
        QVERIFY(after.reserveFuelLbs > before.reserveFuelLbs && after.sourceLabel.endsWith(" +20 %"));
        QCOMPARE(after.taxiFuelLbs, before.taxiFuelLbs);
        QVERIFY(!alertsOf(*next).contains("BURNS MORE FUEL THAN PLANNED"));
        // The flown flights keep their plan, and say the same as before
        QCOMPARE(m_ctl->metricsFor(ids.first())->fuel.tripFuelLbs, flown.tripFuelLbs);
        QCOMPARE(m_ctl->burnHistoryOf(tail).measuredPct, 20);
    }

    void offersSuitTheFleet() {
        OfferRequest wanted;
        wanted.nowUtc = QDateTime(QDate(2027, 3, 1), QTime(8, 7), QTimeZone::utc());
        wanted.seed = 7;
        QString why;
        // Every aircraft is based at the first airport of the directory
        const Airport base = m_ctl->data().airports.first();
        const QList<Aircraft> fleet = m_ctl->data().aircraft;
        for (Aircraft ac : fleet) {
            ac.homeBaseIcao = base.icao;
            ac.charterPricePerHour = 2000;
            QVERIFY(m_ctl->saveAircraft(ac));
        }
        const QList<FlightOffer> offers = m_ctl->flightOffers(wanted, &why);
        QVERIFY2(!offers.isEmpty(), qPrintable(why));
        QHash<QString, QString> from;
        for (const FlightOffer& o : offers) {
            const Mission& m = o.mission;
            QVERIFY(m.id.isEmpty() && !m.title.isEmpty());
            QVERIFY(m.departureAirportId != m.arrivalAirportId);
            QVERIFY(m.departureDateTimeUtc >= "2027-03-01T09:00" && m.departureDateTimeUtc.right(2).toInt() % 15 == 0);
            QVERIFY(!o.money && m.agreedPrice == 0);
            for (const MissionAlert& a : o.metrics.alerts) QVERIFY2(a.level != AlertLevel::Danger, qPrintable(a.title));
            if (from.contains(m.aircraftId)) QCOMPARE(m.departureAirportId, from[m.aircraftId]);
            from[m.aircraftId] = m.departureAirportId;
        }
        QCOMPARE(m_ctl->flightOffers(wanted).first().mission.title, offers.first().mission.title); // the same seed
        wanted.maxMinutes = 60;
        for (const FlightOffer& o : m_ctl->flightOffers(wanted)) QVERIFY(o.metrics.estimatedMinutes <= 60);
        wanted.maxMinutes = 0;

        DispatchSettings settings = m_ctl->data().settings;
        settings.economy.enabled = true;
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, settings));
        for (const FlightOffer& o : m_ctl->flightOffers(wanted)) {
            QVERIFY(o.money.has_value());
            QCOMPARE(o.money->income, o.mission.agreedPrice);
        }

        Aircraft lost = fleet.first();
        lost.id.clear();
        lost.tailNumber = "N0HOME";
        lost.homeBaseIcao = "ZZZZ";
        const auto saved = m_ctl->saveAircraft(lost);
        QVERIFY(saved);
        wanted.aircraftId = saved->id;
        QVERIFY(m_ctl->flightOffers(wanted, &why).isEmpty() && why.contains("N0HOME"));
    }

    void aFuelStopMakesTwoLegs() {
        Airport from, middle, to;
        from.icao = "EQAA"; middle.icao = "EQBB"; to.icao = "EQCC";
        int lon = 0;
        for (Airport* a : {&from, &middle, &to}) {
            a->name = a->icao;
            a->longitude = lon++ * 10.0;
            a->longestRunwayFt = 9000;
            QVERIFY(m_ctl->saveAirport(*a));
        }
        Mission m;
        m.missionCode = "FAR-1";
        m.departureAirportId = m_ctl->findAirportByIcao("EQAA")->id;
        m.arrivalAirportId = m_ctl->findAirportByIcao("EQCC")->id;
        m.aircraftId = m_ctl->data().aircraft.first().id;
        m.departureDateTimeUtc = "2027-04-01T08:00";
        QString error;
        const auto saved = m_ctl->saveMission(m, &error);
        QVERIFY2(saved, qPrintable(error));
        const QList<FuelStop> stops = m_ctl->fuelStops(*saved, 40);
        QCOMPARE(stops.size(), 1);
        QCOMPARE(stops.first().place.field.icao, QString("EQBB"));
        QCOMPARE(stops.first().first.distanceNm, stops.first().second.distanceNm);
        QCOMPARE(stops.first().totalMinutes, stops.first().first.estimatedMinutes + 40 + stops.first().second.estimatedMinutes);

        const qsizetype before = m_ctl->data().missions.size();
        const auto second = m_ctl->addFuelStop(saved->id, stops.first(), 40, &error);
        QVERIFY2(second, qPrintable(error));
        QCOMPARE(m_ctl->data().missions.size(), before + 1);
        const Mission first = *m_ctl->findMission(saved->id);
        QCOMPARE(first.arrivalAirportId, m_ctl->findAirportByIcao("EQBB")->id);
        QCOMPARE(second->departureAirportId, first.arrivalAirportId);
        QCOMPARE(second->arrivalAirportId, m.arrivalAirportId);
        QCOMPARE(tripKey(*second), first.id);
        const qint64 ground = m_ctl->metricsFor(first.id)->etaUtc.secsTo(parseUtcDateTime(second->departureDateTimeUtc)) / 60;
        QVERIFY2(ground >= 40 && ground < 45, qPrintable(QString::number(ground)));
        QVERIFY(m_ctl->fuelStops(Mission{}, 40).isEmpty());
        m_ctl->undo(); // one step
        QCOMPARE(m_ctl->data().missions.size(), before);
        QCOMPARE(m_ctl->findMission(saved->id)->arrivalAirportId, m.arrivalAirportId);
    }

    void tripLegsStayTogether() {
        const QList<Airport> airports = m_ctl->data().airports;
        const QString a = airports[0].icao, b = airports[1].icao;
        TripRequest wanted;
        wanted.airports = {a};
        wanted.departureUtc = QDateTime(QDate(2027, 3, 1), QTime(8, 0), QTimeZone::utc());
        QString error;
        QVERIFY(m_ctl->planTrip(wanted, &error).isEmpty());
        wanted.airports = {a, "ZZZZ", b, "ZZZZ"};
        QVERIFY(m_ctl->planTrip(wanted, &error).isEmpty());
        QCOMPARE(error, QString("Not in the airport directory: ZZZZ."));
        wanted.airports = {a, a};
        QVERIFY(m_ctl->planTrip(wanted, &error).isEmpty() && error.contains("twice"));

        const qsizetype before = m_ctl->data().missions.size();
        wanted.airports = {a, b, a.toLower(), b};
        wanted.turnaroundMin = 60;
        wanted.aircraftId = m_ctl->data().aircraft.first().id;
        wanted.title = "Roadshow";
        QCOMPARE(m_ctl->planTrip(wanted).size(), 3);
        QCOMPARE(m_ctl->data().missions.size(), before); // only planned
        const auto first = m_ctl->createTrip(wanted, &error);
        QVERIFY2(first, qPrintable(error));
        QCOMPARE(m_ctl->data().missions.size(), before + 3);
        const QList<TripLeg> trip = m_ctl->inputsFor(*first).trip;
        QCOMPARE(trip.size(), 3);
        QCOMPARE(trip[0].missionId, first->id);
        QCOMPARE(tripPlace(trip, trip[1].missionId), QString("LEG 2 OF 3"));
        QVERIFY(tripPlace(trip, "other").isEmpty());
        QVERIFY(tripSummary(trip).startsWith("3 legs, ") && tripSummary(trip).contains("2027-03-01 08:00Z to "));
        for (int i = 1; i < 3; ++i) {
            QCOMPARE(trip[i].departureIcao, trip[i - 1].arrivalIcao);
            const qint64 ground = trip[i - 1].to.secsTo(trip[i].from) / 60;
            QVERIFY2(ground >= 60 && ground < 65, qPrintable(QString::number(ground)));
        }
        const Mission second = *m_ctl->findMission(trip[1].missionId);
        QCOMPARE(second.title, QString("Roadshow"));
        const QString text = buildPlainTextBriefing(second, m_ctl->inputsFor(second), m_ctl->computeMetrics(second));
        QVERIFY(text.contains("TRIP         : LEG 2 OF 3"));

        // The first leg is moved, the others follow
        Mission moved = *first;
        moved.departureDateTimeUtc = "2027-03-01T08:45";
        QVERIFY(m_ctl->saveMission(moved));
        QCOMPARE(m_ctl->laterLegs(*first).size(), 2);
        QCOMPARE(m_ctl->laterLegs(second).size(), 1);
        QCOMPARE(m_ctl->moveMissions(m_ctl->laterLegs(*first), 45), 2);
        const QList<TripLeg> later = m_ctl->inputsFor(moved).trip;
        for (int i = 0; i < 3; ++i) QCOMPARE(trip[i].from.secsTo(later[i].from), 45 * 60);

        // Another leg joins, a copy does not, a cancelled one leaves
        Mission next = *m_ctl->buildNextLeg(trip[2].missionId);
        next.missionCode = m_ctl->nextMissionCode();
        next.arrivalAirportId = m_ctl->findAirportByIcao(a)->id;
        QVERIFY(m_ctl->saveMission(next));
        QCOMPARE(m_ctl->inputsFor(second).trip.size(), 4);
        const auto copy = m_ctl->duplicateMission(second.id);
        QVERIFY(copy && m_ctl->inputsFor(*copy).trip.isEmpty());
        QVERIFY(m_ctl->transitionMissionStatus(second.id, MissionStatus::Cancelled));
        QCOMPARE(m_ctl->inputsFor(moved).trip.size(), 3);
        // Without the first one the rest is still a trip
        QVERIFY(m_ctl->deleteMission(first->id));
        QCOMPARE(m_ctl->inputsFor(*m_ctl->findMission(trip[2].missionId)).trip.size(), 2);
        const MissionTableModel* model = m_ctl->missionModel();
        QStringList titles;
        for (int row = 0; row < model->rowCount(); ++row) titles << model->index(row, MissionTableModel::ColTitle).data().toString();
        QVERIFY(titles.contains("Leg 1/2  Roadshow"));
    }

    void diversionIsRecordedWhereItLanded() {
        auto m = releasedMission("VA-DIV-1");
        QVERIFY(m);
        Airport other; // nobody plans to go there
        other.icao = "LFLL";
        other.name = "Lyon";
        other.latitude = 45.7256;
        other.longitude = 5.0811;
        QVERIFY(m_ctl->saveAirport(other));
        other = *m_ctl->findAirportByIcao("LFLL");
        FakeSimulator sim;
        QVERIFY(takeOff(sim, *m));
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(other.latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(other.longitude);
        QTRY_VERIFY(!m_ctl->flightTrack().isEmpty() && std::abs(m_ctl->flightTrack().last().latitude - other.latitude) < 0.01);
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen);
        parkAt(sim, other);
        QTRY_VERIFY(m_ctl->currentMissionEndCheck().canCompleteHere());
        QTest::qWait(300);
        const MissionEndCheck check = m_ctl->currentMissionEndCheck();
        QVERIFY(check.diverted() && !check.shouldComplete() && check.landedIcao == "LFLL");
        QVERIFY(check.statusSummary().contains("At LFLL, not at"));
        QVERIFY(m_ctl->findMission(m->id)->status == MissionStatus::InFlight); // it may only be a stop on the way

        emit m_ctl->pluginLinkServer()->missionCompleteRequested(m->id);
        const Mission done = *m_ctl->findMission(m->id);
        QVERIFY(done.status == MissionStatus::Completed && isDiverted(done));
        QCOMPARE(endAirportId(done), other.id);
        QVERIFY(done.postFlight.remarks.contains("LFLL (diverted from "));
        QCOMPARE(m_ctl->logbook().first().arrivalIcao, QString("LFLL"));
        QVERIFY(!m_ctl->logbook().first().plannedArrivalIcao.isEmpty());
        QCOMPARE(m_ctl->buildNextLeg(m->id)->departureAirportId, other.id);
        QCOMPARE(m_ctl->inputsFor(done).landedIcao, QString("LFLL"));
        QVERIFY(!m_ctl->deleteAirport(other.id).ok); // a flight ended there
        const Debrief d = m_ctl->debriefOf(m->id);
        QVERIFY(d.headline.contains("-> LFLL") && d.headline.contains("DIVERTED FROM") && !d.arrivalDelayMin);
    }

    void landingAtTheAlternateCompletesTheMission() {
        auto m = releasedMission("VA-DIV-2");
        QVERIFY(m);
        const Airport alt = *std::find_if(m_ctl->data().airports.cbegin(), m_ctl->data().airports.cend(), [&](const Airport& a) {
            return a.id != m->departureAirportId && a.id != m->arrivalAirportId;
        });
        m->alternateAirportId = alt.id;
        MissionEndCheck check;
        LiveFlightMilestones ms;
        ms.airborneSeen = true;
        ms.landingUtc = "2026-12-20T10:00";
        XPlaneAircraftState st;
        st.valid = true;
        st.onGround = true;
        st.parkingBrakeSet = true;
        st.latitude = alt.latitude;
        st.longitude = alt.longitude;
        check = evaluateMissionEnd(*m, m_ctl->findAirport(m->arrivalAirportId), ms, st, m_ctl->data().airports);
        QVERIFY(check.atAlternate && check.shouldComplete());
        QCOMPARE(check.landedAirportId, alt.id);
        st.latitude = 10.0; // nowhere
        check = evaluateMissionEnd(*m, m_ctl->findAirport(m->arrivalAirportId), ms, st, m_ctl->data().airports);
        QVERIFY(!check.diverted() && !check.canCompleteHere());
    }

    void undoneAutomaticCompletionStaysUndone() {
        const auto m = releasedMission("VA-AUTO-1");
        QVERIFY(m);
        FakeSimulator sim;
        const Airport arr = *m_ctl->findAirport(m->arrivalAirportId);
        QVERIFY(takeOff(sim, *m));
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(arr.latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(arr.longitude);
        QTRY_VERIFY(!m_ctl->flightTrack().isEmpty() && std::abs(m_ctl->flightTrack().last().latitude - arr.latitude) < 0.01);
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen);
        QSignalSpy done(m_ctl.get(), &DispatchController::missionAutoCompleted);
        parkAt(sim, arr);
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(m_ctl->undo());
        QTest::qWait(600);
        QCOMPARE(done.size(), 1);
        QVERIFY(m_ctl->findMission(m->id)->status == MissionStatus::InFlight);
        // Asked for in the cockpit, it is completed again
        emit m_ctl->pluginLinkServer()->missionCompleteRequested(m->id);
        QVERIFY(m_ctl->findMission(m->id)->status == MissionStatus::Completed);
    }

    void endingAnotherMissionKeepsTheRecording() {
        const auto other = releasedMission("VA-END-1");
        const auto flown = releasedMission("VA-END-2");
        QVERIFY(other && flown);
        FakeSimulator sim;
        QVERIFY(takeOff(sim, *flown));
        const LiveFlightMilestones before = m_ctl->flightMilestones();
        emit m_ctl->pluginLinkServer()->missionEndRequested(other->id);
        QCOMPARE(m_ctl->flightMilestones().takeoffUtc, before.takeoffUtc);
        QVERIFY(m_ctl->flightMilestones().airborneSeen && !m_ctl->flightTrack().isEmpty());
        m_ctl->disconnectXPlane();
        emit m_ctl->pluginLinkServer()->missionEndRequested(flown->id);
        QVERIFY(!m_ctl->flightMilestones().hasAnyMilestone() && m_ctl->flightTrack().isEmpty());
    }

    void pathIsNotRecordedBeforeDepartureAirportOrAcrossTeleport() {
        setDispatcher("D. Spatcher");
        const auto saved = m_ctl->saveMission(newMission("VA-GATE-1"));
        QVERIFY(saved);
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(saved->id, MissionStatus::Released));

        const Airport* dep = m_ctl->findAirport(saved->departureAirportId);
        const Airport* arr = m_ctl->findAirport(saved->arrivalAirportId);
        QVERIFY(dep && arr);
        const QString data = m_dir->filePath("data.json");
        const QString live = m_dir->filePath("live-flight.json");

        // 1. Simulator starts parked at an unrelated airport far from departure, even with engine running & rolling:
        //    must NOT record any path or off-block milestone.
        FakeSimulator sim;
        sim.values = {{"sim/flightmodel/position/latitude", 40.47f}, {"sim/flightmodel/position/longitude", -3.56f},
                      {"sim/flightmodel/position/elevation", 200.0f}, {"sim/flightmodel/position/y_agl", 0.0f},
                      {"sim/flightmodel/position/groundspeed", 12.0f}, {"sim/flightmodel/failures/onground_any", 1.0f},
                      {"sim/flightmodel/engine/ENGN_running[0]", 1.0f}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));
        m_ctl->setTrackedMissionId(saved->id);
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->isXPlaneConnected());
        QTest::qWait(150);
        QVERIFY(m_ctl->flightTrack().isEmpty());
        QVERIFY(!m_ctl->flightMilestones().hasAnyMilestone());
        QVERIFY(!QFile::exists(live));

        // 2. Teleport to the destination airport -> still not at departure, so still no path recorded!
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(arr->latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(arr->longitude);
        QTest::qWait(150);
        QVERIFY(m_ctl->flightTrack().isEmpty());
        QVERIFY(!m_ctl->flightMilestones().hasAnyMilestone());

        // 3. Teleport onto the briefed departure airport -> path starts cleanly at departure with no jump line!
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(dep->latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(dep->longitude);
        QTRY_COMPARE(m_ctl->flightTrack().size(), 1);
        QVERIFY(geo::greatCircleNm(m_ctl->flightTrack().first().latitude, m_ctl->flightTrack().first().longitude,
                                   dep->latitude, dep->longitude) < 1.0);
        QTRY_VERIFY(!m_ctl->flightMilestones().offBlockUtc.isEmpty());

        // Roll slightly on departure ramp, then teleport back to the unrelated airport -> pre-teleport track is cleared!
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(dep->latitude + 0.01);
        QTRY_COMPARE(m_ctl->flightTrack().size(), 2);

        sim.values["sim/flightmodel/position/latitude"] = 40.47f;
        sim.values["sim/flightmodel/position/longitude"] = -3.56f;
        QTRY_VERIFY(m_ctl->flightTrack().isEmpty());
        QVERIFY(!m_ctl->flightMilestones().hasAnyMilestone());
        QVERIFY(!QFile::exists(live));

        // 4. Move to departure, taxi slightly (!airborneSeen), then restart app -> path is NOT restored on the map.
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(dep->latitude);
        sim.values["sim/flightmodel/position/longitude"] = static_cast<float>(dep->longitude);
        QTRY_COMPARE(m_ctl->flightTrack().size(), 1);
        sim.values["sim/flightmodel/position/latitude"] = static_cast<float>(dep->latitude + 0.01);
        QTRY_COMPARE(m_ctl->flightTrack().size(), 2);
        m_ctl->disconnectXPlane();

        m_ctl.reset();
        m_ctl = std::make_unique<DispatchController>(std::make_unique<JsonDataStore>(data));
        QVERIFY(m_ctl->flightTrack().isEmpty());
    }

    void plannedFlightsUseUpTheHoursBeforeAnInspection() {
        while (!m_ctl->data().missions.isEmpty()) QVERIFY(m_ctl->deleteMission(m_ctl->data().missions.first().id)); // the samples fly too
        Aircraft ac = m_ctl->data().aircraft.first();
        MaintenanceItem item;
        item.name = "Phase 1";
        item.intervalHours = 100.0;
        item.lastDoneHours = m_ctl->airframeTotalsFor(ac.id).hours - 97.0; // 3 hours left
        ac.maintenance = {item};
        QVERIFY(m_ctl->saveAircraft(ac));
        const auto add = [&](const QString& code, const QString& departure, MissionStatus status) {
            Mission m = newMission(code);
            m.departureDateTimeUtc = departure;
            m.estimatedFlightMinutes = 80;
            m.status = status;
            return m_ctl->saveMission(m)->id;
        };
        const QString first = add("VA-MX-1", "2026-12-20T08:00", MissionStatus::Scheduled);
        const QString second = add("VA-MX-2", "2026-12-20T11:00", MissionStatus::Scheduled);
        const QString draft = add("VA-MX-3", "2026-12-20T13:00", MissionStatus::Draft);
        const QString third = add("VA-MX-4", "2026-12-20T15:00", MissionStatus::Scheduled);
        const auto due = [&](const QString& id) {
            for (const MissionAlert& a : m_ctl->metricsFor(id)->alerts) {
                if (a.title.startsWith("MAINTENANCE DUE BEFORE ARRIVAL")) return a.detail;
            }
            return QString();
        };
        QVERIFY(due(first).isEmpty());
        QVERIFY2(due(second).isEmpty(), qPrintable(due(second))); // 2 h 40 of 3 hours
        QVERIFY2(due(third).contains("2 planned flight(s)"), qPrintable(due(third))); // the draft does not count
        QVERIFY(!due(draft).isEmpty()); // but it is checked itself
        // The mission form asks for a mission that is not saved yet
        bool found = false;
        for (const MissionAlert& a : m_ctl->computeMetrics(*m_ctl->findMission(third)).alerts) found |= a.title.startsWith("MAINTENANCE DUE BEFORE");
        QVERIFY(found);
        QVERIFY(m_ctl->transitionMissionStatus(second, MissionStatus::Cancelled));
        QVERIFY(due(third).isEmpty());
    }

    void changesCanBeUndone() {
        QVERIFY(m_ctl->undoText().isEmpty() && !m_ctl->undo());
        setDispatcher("D. Spatcher");
        const auto added = m_ctl->saveMission(newMission("VA-UN-1"));
        QVERIFY(added);
        const QString id = added->id;
        QVERIFY(m_ctl->transitionMissionStatus(id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(id, MissionStatus::Released));
        const QString release = m_ctl->findMission(id)->dispatchReleaseCode;

        // An edit by mistake withdrew the release: undo brings it back, signature and all
        Mission edited = *m_ctl->findMission(id);
        edited.arrivalAirportId = m_ctl->data().airports.at(2).id;
        QVERIFY(m_ctl->saveMission(edited));
        QVERIFY(m_ctl->findMission(id)->status == MissionStatus::Scheduled);
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->findMission(id)->status == MissionStatus::Released);
        QCOMPARE(m_ctl->findMission(id)->dispatchReleaseCode, release);
        QVERIFY(m_ctl->redo());
        QCOMPARE(m_ctl->findMission(id)->arrivalAirportId, edited.arrivalAirportId);
        QVERIFY(m_ctl->undo());

        const int count = m_ctl->data().missions.size();
        QVERIFY(m_ctl->deleteMission(id));
        QCOMPARE(m_ctl->undoText(), QString("Delete VA-UN-1"));
        QVERIFY(m_ctl->undo());
        QCOMPARE(m_ctl->data().missions.size(), count);
        QVERIFY(m_ctl->findMission(id)->status == MissionStatus::Released); // under the same id
        QCOMPARE(m_ctl->redoText(), QString("Delete VA-UN-1"));

        // Back to before it was added, and all of it again
        while (!m_ctl->undoText().isEmpty()) QVERIFY(m_ctl->undo());
        QVERIFY(!m_ctl->findMission(id));
        while (!m_ctl->redoText().isEmpty()) QVERIFY(m_ctl->redo());
        QVERIFY(!m_ctl->findMission(id)); // the deletion was the last change
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->findMission(id));
    }

    void noticesAreKeptWithTheAirport() {
        const Airport first = m_ctl->data().airports.first();
        const int before = static_cast<int>(m_ctl->data().airports.size());
        AirportNotice n;
        n.number = "A1/31";
        n.text = "AD CLSD";
        n.closes = kClosesAirport;
        n.untilUtc = "2099-01-01T00:00";
        QCOMPARE(m_ctl->addNotices({{first.icao, n}, {"ZZZZ", n}}), 1); // one airport is not in the directory
        QCOMPARE(m_ctl->findAirport(first.id)->notices.size(), 1);
        QCOMPARE(m_ctl->addNotices({{first.icao, n}}), 1); // known already
        QCOMPARE(m_ctl->findAirport(first.id)->notices.size(), 1);
        QCOMPARE(m_ctl->data().airports.size(), before);

        // Saved, and a flight there has the alert
        AppData read;
        QVERIFY(JsonDataStore::deserialize(JsonDataStore::serialize(m_ctl->data()), read, nullptr));
        const auto same = std::find_if(read.airports.cbegin(), read.airports.cend(), [&](const Airport& a) { return a.id == first.id; });
        QVERIFY(same != read.airports.cend() && same->notices.size() == 1 && same->notices.first().closes == kClosesAirport);
        Mission m = newMission("VA-NTC-1");
        m.departureAirportId = first.id;
        const MissionMetrics met = m_ctl->computeMetrics(m);
        QVERIFY(std::any_of(met.alerts.cbegin(), met.alerts.cend(), [](const MissionAlert& a) { return a.title.startsWith("DEPARTURE AIRPORT CLOSED"); }));
        m_ctl->saveNotices({{first.icao, {}}});
        QVERIFY(m_ctl->findAirport(first.id)->notices.isEmpty());
        m_ctl->undo();
        QCOMPARE(m_ctl->findAirport(first.id)->notices.size(), 1);
    }

    void plannedFlightsGoToACalendar() {
        Mission m = newMission("VA-CAL-1");
        m.departureDateTimeUtc = "2031-05-04T22:30";
        m.captainName = "Zo\u00eb Quite-Long-Name, of the \u00cele-de-France; and a second line to fold";
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(saved);
        m.missionCode = "VA-CAL-2";
        m.departureDateTimeUtc = "2031-05-01T08:00";
        QVERIFY(m_ctl->saveMission(m));
        m.missionCode = "VA-CAL-3";
        m.departureDateTimeUtc = "2031-05-06T08:00";
        const auto dropped = m_ctl->saveMission(m);
        QVERIFY(dropped && m_ctl->transitionMissionStatus(dropped->id, MissionStatus::Cancelled));
        int count = 0;
        const QByteArray file = m_ctl->calendarOfPlannedFlights(QDateTime(QDate(2031, 5, 2), QTime(0, 0), QTimeZone::utc()), &count);
        QCOMPARE(count, 1); // one is over, one cancelled
        for (const QByteArray& one : file.split('\n')) QVERIFY2(one.size() <= 76 && (one.isEmpty() || one.endsWith('\r')), one.constData());
        const QString text = QString::fromUtf8(QByteArray(file).replace("\r\n ", ""));
        QVERIFY(text.startsWith("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n") && text.endsWith("END:VCALENDAR\r\n"));
        QVERIFY(text.contains("UID:" + saved->id + "@apron-dispatch\r\n"));
        QVERIFY(text.contains("DTSTART:20310504T223000Z\r\nDTEND:2031050"));
        QVERIFY(text.contains("SUMMARY:VA-CAL-1 "));
        QVERIFY2(text.contains("Crew: Zo\u00eb Quite-Long-Name\\, of the \u00cele-de-France\\; and a second line to fold\\nPassengers"), qPrintable(text));
    }

    void missionsRememberTheirChanges() {
        setDispatcher("D. Spatcher");
        const auto added = m_ctl->saveMission(newMission("VA-HIS-1"));
        QVERIFY(added);
        QCOMPARE(added->history.size(), 1);
        QCOMPARE(added->history.first().what, QString("Added"));
        QCOMPARE(added->history.first().by, QString("D. Spatcher"));
        QVERIFY(m_ctl->transitionMissionStatus(added->id, MissionStatus::Briefed));
        Mission m = *m_ctl->findMission(added->id);
        m.departureDateTimeUtc = "2026-12-20T10:30";
        m.operationalNotes = "Only a note";
        const auto edited = m_ctl->saveMission(m);
        QVERIFY(edited);
        QCOMPARE(edited->history.size(), 3);
        QCOMPARE(edited->history[1].what, QString("Status Scheduled -> Briefed"));
        QVERIFY(edited->history[2].what.startsWith("Status Briefed -> Scheduled; Departure ")); // why it has to be signed again
        QVERIFY(edited->history[2].what.contains(" 09:00Z -> ") && edited->history[2].what.contains("10:30"));

        m = *edited;
        m.operationalNotes = "Another one";
        QCOMPARE(m_ctl->saveMission(m)->history.size(), 3); // not worth an entry
        QCOMPARE(m_ctl->duplicateMission(added->id)->history.size(), 1); // its own
        for (int i = 0; i < 80; ++i) {
            m = *m_ctl->findMission(added->id);
            m.extraFuelLbs = 100 + i;
            QVERIFY(m_ctl->saveMission(m));
        }
        const auto history = m_ctl->findMission(added->id)->history;
        QCOMPARE(history.size(), 60);
        QCOMPARE(history.first().what, QString("Added"));
        QCOMPARE(history.last().what, QString("Extra fuel 178 lb -> 179 lb"));
    }

    void flightsAreRepeated() {
        Mission m = newMission("VA-RPT-1");
        m.departureDateTimeUtc = "2031-03-03T09:00"; // a Monday
        Passenger p;
        p.fullName = "A. Rowe";
        m.passengers = {p};
        const auto first = m_ctl->saveMission(m);
        QVERIFY(first);
        const int before = static_cast<int>(m_ctl->data().missions.size());
        RepeatRequest r;
        r.missionId = first->id;
        r.weekdays = {1, 3};
        r.from = QDate(2031, 3, 3); // its own day is planned already
        r.to = QDate(2031, 3, 16);
        QCOMPARE(m_ctl->planRepeats(r).size(), 3); // Wednesday, Monday, Wednesday
        QCOMPARE(m_ctl->createRepeats(r), 3);
        QCOMPARE(m_ctl->planRepeats(r).size(), 0); // nothing twice
        QStringList times;
        for (const Mission& x : m_ctl->data().missions) {
            if (!x.departureDateTimeUtc.startsWith("2031-03") || x.id == first->id) continue;
            times << x.departureDateTimeUtc;
            QVERIFY(x.status == MissionStatus::Scheduled);
            QVERIFY(x.passengers.isEmpty() == !r.withPassengers);
        }
        times.sort();
        QCOMPARE(times, (QStringList{"2031-03-05T09:00", "2031-03-10T09:00", "2031-03-12T09:00"}));

        // One step back and forth
        QCOMPARE(m_ctl->undoText(), QString("Repeat VA-RPT-1"));
        QVERIFY(m_ctl->undo());
        QCOMPARE(m_ctl->data().missions.size(), before);
        QVERIFY(m_ctl->redo());
        QCOMPARE(m_ctl->data().missions.size(), before + 3);
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->undo()); // the mission itself
        QCOMPARE(m_ctl->data().missions.size(), before - 1);

        // A trip stays together, also over midnight
        TripRequest trip;
        for (int i : {0, 1, 0}) trip.airports << m_ctl->data().airports.at(i).icao;
        trip.departureUtc = QDateTime(QDate(2031, 3, 4), QTime(22, 0), QTimeZone::utc());
        trip.aircraftId = m_ctl->data().aircraft.first().id;
        trip.captain = "Capt. Test";
        QString error;
        const auto leg = m_ctl->createTrip(trip, &error);
        QVERIFY2(leg, qPrintable(error));
        r.missionId = leg->id;
        r.wholeTrip = true;
        r.weekdays = {2};
        r.from = QDate(2031, 3, 11);
        r.to = QDate(2031, 3, 18);
        const auto days = m_ctl->planRepeats(r);
        QCOMPARE(days.size(), 2);
        QCOMPARE(days.first().size(), 2);
        QCOMPARE(days.first().first().departureDateTimeUtc, QString("2031-03-11T22:00"));
        QCOMPARE(m_ctl->createRepeats(r), 4);
        QHash<QString, int> trips;
        for (const Mission& x : m_ctl->data().missions) if (x.departureDateTimeUtc >= "2031-03-11") ++trips[tripKey(x)];
        QCOMPARE(trips.size(), 2);
        for (int legs : std::as_const(trips)) QCOMPARE(legs, 2);
        QVERIFY(m_ctl->undo() && m_ctl->undo()); // the repeats, then the trip
        QVERIFY(!m_ctl->findMission(leg->id));
    }

    void refusedMissionLeavesNoAirportBehind() {
        QVERIFY(m_ctl->saveMission(newMission("VA-PEND-1")));
        Airport fresh;
        fresh.id = QString(kPendingAirportPrefix) + "ZZZX";
        fresh.icao = "ZZZX";
        fresh.name = "Test Field";
        fresh.latitude = fresh.longitude = 10.0;
        Mission m = newMission("VA-PEND-1"); // taken
        m.departureAirportId = fresh.id;
        QString err;
        QVERIFY(!m_ctl->saveMissionWithAirports(m, {fresh}, &err));
        QVERIFY(err.contains("already used"));
        QVERIFY(!m_ctl->findAirportByIcao("ZZZX"));
        m.missionCode = "VA-PEND-2";
        const auto saved = m_ctl->saveMissionWithAirports(m, {fresh}, &err);
        QVERIFY2(saved, qPrintable(err));
        QVERIFY(m_ctl->findAirportByIcao("ZZZX"));
        QCOMPARE(saved->departureAirportId, m_ctl->findAirportByIcao("ZZZX")->id);
    }

    void undoNeverBreaksTheDirectory() {
        Aircraft a = m_ctl->data().aircraft.first();
        a.id.clear();
        a.tailNumber = "F-UNDO";
        const auto jet = m_ctl->saveAircraft(a);
        QVERIFY(jet);
        Mission m = newMission("VA-UN-2");
        m.aircraftId = jet->id;
        const auto saved = m_ctl->saveMission(m);
        QVERIFY(m_ctl->deleteMission(saved->id));
        QVERIFY(m_ctl->deleteAircraft(jet->id).ok);
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->findAircraft(jet->id)); // under its old id, so the mission can come back too
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->findMission(saved->id));
        QVERIFY(m_ctl->undo()); // the mission was not added
        QVERIFY(m_ctl->redo());
        // Somebody took the tail number: the change is dropped, not forced
        QVERIFY(m_ctl->undo());
        QVERIFY(m_ctl->undo());
        QVERIFY(!m_ctl->findAircraft(jet->id));
        QCOMPARE(m_ctl->redoText(), QString("Add F-UNDO"));
        QVERIFY(m_ctl->saveAircraft(a)); // a new change ends redo
        QVERIFY(m_ctl->redoText().isEmpty());
    }

    void midAirStartRecordsAndMissionSwitchClearsTrack() {
        setDispatcher("D. Spatcher");
        const auto mA = m_ctl->saveMission(newMission("VA-AIR-A"));
        const auto mB = m_ctl->saveMission(newMission("VA-AIR-B"));
        QVERIFY(mA && mB);
        QVERIFY(m_ctl->transitionMissionStatus(mA->id, MissionStatus::Briefed));
        QVERIFY(m_ctl->transitionMissionStatus(mA->id, MissionStatus::Released));

        const Airport* dep = m_ctl->findAirport(mA->departureAirportId);
        QVERIFY(dep);
        FakeSimulator sim;
        // Start airborne ~60 NM north of departure
        sim.values = {{"sim/flightmodel/position/latitude", static_cast<float>(dep->latitude + 1.0)},
                      {"sim/flightmodel/position/longitude", static_cast<float>(dep->longitude)},
                      {"sim/flightmodel/position/elevation", 3000.0f},
                      {"sim/flightmodel/position/y_agl", 2900.0f},
                      {"sim/flightmodel/position/groundspeed", 90.0f},
                      {"sim/flightmodel/failures/onground_any", 0.0f}};
        DispatchSettings s = m_ctl->data().settings;
        s.xplaneHost = "127.0.0.1";
        s.xplaneUdpPort = sim.port();
        QVERIFY(m_ctl->saveSettings(m_ctl->data().defaultCaptain, s));

        m_ctl->setTrackedMissionId(mA->id);
        m_ctl->connectXPlane();
        QTRY_VERIFY(m_ctl->flightMilestones().airborneSeen);
        QTRY_VERIFY(!m_ctl->flightTrack().isEmpty());

        // Switching to mission B must clear mission A's track immediately
        m_ctl->disconnectXPlane();
        m_ctl->setTrackedMissionId(mB->id);
        QVERIFY(m_ctl->flightTrack().isEmpty());
    }
};

QTEST_GUILESS_MAIN(ControllerTest)
#include "tst_controller.moc"
