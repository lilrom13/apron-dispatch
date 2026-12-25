#include "domain/Checklist.h"
#include "domain/WeatherWatch.h"
#include "services/PluginLinkServer.h"
#include "services/TrackFile.h"
#include "services/XPlaneAirportParser.h"
#include "services/XPlaneForecastReader.h"
#include "../plugin/src/Protocol.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <clocale>
#include <cmath>
#include <limits>
#include <numeric>

using namespace apron;

namespace {

// Regional grid centered around equator/prime meridian (lat -6..+6, lon -2..+12, 0.10 deg = 6 NM step)
// so 1 degree latitude = 60 NM and 1 degree longitude at lat=0 = 60 NM!
ForecastGrid makeGrid(float fillValue = 0.0f) {
    ForecastGrid g;
    g.northLat = 6.0;
    g.westLon = -2.0;
    g.stepDeg = 0.10; // 6 NM
    g.rows = 121;     // +6.0 down to -6.0
    g.columns = 141;  // -2.0 up to +12.0
    g.values = QList<float>(static_cast<qsizetype>(g.rows) * g.columns, fillValue);
    return g;
}

void paintDisk(ForecastGrid& g, double centerLat, double centerLon, double radiusDeg, float val) {
    for (int r = 0; r < g.rows; ++r) {
        const double lat = g.northLat - r * g.stepDeg;
        for (int c = 0; c < g.columns; ++c) {
            const double lon = g.westLon + c * g.stepDeg;
            const double d = std::hypot(lat - centerLat, lon - centerLon);
            if (d <= radiusDeg) {
                const qsizetype idx = static_cast<qsizetype>(r) * g.columns + c;
                if (std::isnan(g.values[idx]) || val > g.values[idx]) {
                    g.values[idx] = val;
                }
            }
        }
    }
}

WeatherFieldPtr makeStormField(const QDateTime& validUtc, double centerLat, double centerLon,
                               double radiusDeg, float coverPct, float topFt = 38000.0f, float baseFt = 4000.0f) {
    auto f = QSharedPointer<WeatherField>::create();
    f->layer = WeatherLayer::Storms;
    f->level = 0;
    f->validUtc = validUtc;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    f->values = makeGrid(nan);
    f->stormBaseFt = makeGrid(nan);
    f->stormCoverPct = makeGrid(nan);
    if (coverPct > 0.0f) {
        paintDisk(f->values, centerLat, centerLon, radiusDeg, topFt);
        paintDisk(f->stormBaseFt, centerLat, centerLon, radiusDeg, baseFt);
        paintDisk(f->stormCoverPct, centerLat, centerLon, radiusDeg, coverPct);
    }
    return f;
}

WeatherFieldPtr makeUniformWindField(const QDateTime& validUtc, int level, float uEastKts, float vNorthKts) {
    auto f = QSharedPointer<WeatherField>::create();
    f->layer = WeatherLayer::Wind;
    f->level = level;
    f->validUtc = validUtc;
    f->values = makeGrid(std::hypot(uEastKts, vNorthKts));
    f->windEast = makeGrid(uEastKts);
    f->windNorth = makeGrid(vNorthKts);
    return f;
}

WeatherFieldPtr makeTurbField(const QDateTime& validUtc, int level, double centerLat, double centerLon,
                              double radiusDeg, float edr) {
    auto f = QSharedPointer<WeatherField>::create();
    f->layer = WeatherLayer::Turbulence;
    f->level = level;
    f->validUtc = validUtc;
    f->values = makeGrid(0.0f);
    if (edr > 0.0f) {
        paintDisk(f->values, centerLat, centerLon, radiusDeg, edr);
    }
    return f;
}

WeatherFieldSource makeSource(const QDateTime& validUtc,
                              WeatherFieldPtr storms,
                              float windEastKts = 0.0f,
                              float windNorthKts = 0.0f,
                              WeatherFieldPtr turb = {}) {
    return [=](WeatherLayer layer, int level) -> WeatherFieldPtr {
        if (layer == WeatherLayer::Storms) return storms;
        if (layer == WeatherLayer::Wind) return makeUniformWindField(validUtc, level, windEastKts, windNorthKts);
        if (layer == WeatherLayer::Turbulence && turb) return turb;
        return {};
    };
}

// Straight eastbound route along the equator from lon 0.0 (0 NM) to lon 10.0 (600 NM).
WeatherWatchInput baseInput(const QDateTime& nowUtc, double acLonDeg = 0.0, double gsKts = 420.0) {
    WeatherWatchInput in;
    in.nowUtc = nowUtc;
    in.connected = true;
    in.missionActive = true;
    in.missionId = "m-test";
    in.missionRouteKey = "DEP-ARR";
    in.plannedCruiseKts = static_cast<int>(gsKts);

    in.aircraft.valid = true;
    in.aircraft.latitude = 0.0;
    in.aircraft.longitude = acLonDeg;
    in.aircraft.altitudeMslFt = 35000.0;
    in.aircraft.altitudeAglFt = 35000.0;
    in.aircraft.groundSpeedKts = gsKts;
    in.aircraft.headingTrueDeg = 90.0;
    in.aircraft.trackTrueDeg = 90.0;
    in.aircraft.onGround = false;
    in.aircraft.simPaused = false;
    in.aircraft.weatherSource = 1; // real weather

    RouteNode dep;
    dep.ident = "DEP";
    dep.type = "AIRPORT";
    dep.latitude = 0.0;
    dep.longitude = 0.0;
    RouteNode arr;
    arr.ident = "ARR";
    arr.type = "AIRPORT";
    arr.latitude = 0.0;
    arr.longitude = 10.0; // 600 NM east
    in.route = {dep, arr};

    in.flightPath.cruiseFt = 35000;
    in.flightPath.totalNm = 600.0;
    in.flightPath.climbNm = 20.0;
    in.flightPath.descentNm = 20.0;
    return in;
}

} // namespace

class WeatherWatchTest : public QObject {
    Q_OBJECT

private slots:
    void cockpitChecklistsArriveAndAreReadOut() {
        const QByteArray sent = apron::PluginLinkServer::encodeChecklists(
            apron::parseChecklists("# Before start\nBrake ... SET\nBattery ... ON\n"),
            apron::parseChecklists("# Alarm\nBell ... SILENCE"));
        apron_plugin::PluginLinkState state;
        for (const QByteArray& line : sent.split('\n')) apron_plugin::applyServerMessage(state, line.toStdString(), 0, false);
        QCOMPARE(state.checklists.size(), size_t(2));
        QVERIFY(!state.checklists[0].emergency && state.checklists[1].emergency);

        apron_plugin::ChecklistRun run;
        run.open(state.checklists[0]);
        QCOMPARE(run.start(), std::string("Before start. Brake, SET"));
        QCOMPARE(run.cursor(), size_t(0)); // nothing moves on its own
        QCOMPARE(run.repeat(), std::string("Brake, SET"));
        QCOMPARE(run.skip(), std::string("Battery, ON"));
        QCOMPARE(run.back(), std::string("Brake, SET"));
        QCOMPARE(run.check(), std::string("Battery, ON"));
        QCOMPARE(run.check(), std::string("Before start complete"));
        QVERIFY(!run.isReading());
        QCOMPARE(run.tickedCount(), size_t(2));
        state.checklists[0].answers[1] = "OFF"; // a changed figure has to be checked again
        run.update(state.checklists);
        QCOMPARE(run.tickedCount(), size_t(1));
    }

    // Case 1: Storm on route drifts away before arrival -> no alert
    void case01_stormDriftsAwayNoAlert() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime now = t0;
        const QDateTime t1 = t0.addSecs(3 * 3600);

        // Storm is currently on the route at 240 NM ahead (lon 4.0, lat 0.0), moving NORTH at 60 kt.
        // At 420 kt, aircraft reaches 240 NM in 34 min -> storm has moved 34 NM north, well clear of ±10 NM!
        auto s0 = makeStormField(t0, 0.0, 4.0, 0.20, 35.0f);
        auto s1 = makeStormField(t1, 3.0, 4.0, 0.20, 35.0f); // 180 NM north in 3 h = 60 kt north

        WeatherWatchInput in = baseInput(now, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0, 0.0f, 60.0f)};
        in.forecastAfter = {t1, makeSource(t1, s1, 0.0f, 60.0f)};
        in.forecastKey = "f18|f21";

        WeatherWatchState st;
        for (int i = 0; i < 3; ++i) {
            in.nowUtc = now.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            QVERIFY(out.toSend.isEmpty());
            st = out.state;
        }
        QVERIFY(st.status == WeatherWatchStatus::On);
        for (const WatchAlert& a : st.alerts) {
            QVERIFY(!a.isOpen());
        }
    }

    // Case 2: Storm 30 NM beside route, 40 kt toward it, 315 NM ahead at 420 kt -> 1 alert
    void case02_stormMovesOntoRouteProducesAlert() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        // Storm at T0 is 30 NM south (lat -0.5) at lon 5.25 (315 NM ahead).
        // Moving NORTH at 40 kt -> in 3 hours moves +2.0 deg north to lat +1.5.
        // Aircraft at 420 kt reaches 315 NM in 45 min (0.75 h) -> storm moves 40 * 0.75 = 30 NM north -> right on lat 0.0!
        auto s0 = makeStormField(t0, -0.5, 5.25, 0.25, 25.0f);
        auto s1 = makeStormField(t1, 1.5, 5.25, 0.25, 25.0f);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0, 0.0f, 40.0f)};
        in.forecastAfter = {t1, makeSource(t1, s1, 0.0f, 40.0f)};
        in.forecastKey = "f18|f21";

        WeatherWatchState st;
        int sentCount = 0;
        for (int i = 0; i < 3; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            sentCount += out.toSend.size();
            st = out.state;
        }
        QCOMPARE(sentCount, 1);
        QVERIFY(std::any_of(st.alerts.cbegin(), st.alerts.cend(),
                            [](const WatchAlert& a) { return a.isOpen() && a.kind == WatchHazardKind::Storm; }));
    }

    // Case 3: Same storm, 140 NM ahead -> app only (nearbyHazards, no cockpit alert)
    void case03_stormNearbyAppOnlyNoCockpitAlert() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        // Storm at T0 is 30 NM south (lat -0.5) at lon 2.333 (140 NM ahead), moving NORTH at 40 kt.
        // Aircraft reaches 140 NM in 20 min (1/3 h) -> storm has only moved 13.3 NM north (still 16.7 NM south of route).
        // That's outside ±10 NM on-path, inside ±20 NM nearby -> app-only nearbyHazards, NO cockpit alert!
        auto s0 = makeStormField(t0, -0.5, 2.333, 0.08, 25.0f);
        auto s1 = makeStormField(t1, 1.5, 2.333, 0.08, 25.0f);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0, 0.0f, 40.0f)};
        in.forecastAfter = {t1, makeSource(t1, s1, 0.0f, 40.0f)};
        in.forecastKey = "f18|f21";

        WeatherWatchState st;
        for (int i = 0; i < 3; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            QVERIFY(out.toSend.isEmpty());
            st = out.state;
        }
        QVERIFY(!st.nearbyHazards.isEmpty());
    }

    void briefedStormBeyondTheLookaheadIsNotCleared() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastKey = "a|b";
        in.releasedBriefing.route.routeKey = in.missionRouteKey;
        in.releasedBriefing.route.winds = {{3000, 0, {}}, {41000, 0, {}}};
        in.releasedBriefing.route.validUtc = "2026-12-15T18:00Z";
        RouteHazard storm;
        storm.kind = RouteHazard::kStorm;
        storm.fromNm = 520; // 74 minutes ahead
        storm.toNm = 560;
        storm.baseFt = 4000;
        storm.topFt = 38000;
        storm.value = 40;
        in.releasedBriefing.route.hazards = {storm};
        const auto notes = [&](double stormLon) {
            in.forecastBefore = {t0, makeSource(t0, makeStormField(t0, 0.0, stormLon, 0.30, 40.0f))};
            in.forecastAfter = {t1, makeSource(t1, makeStormField(t1, 0.0, stormLon, 0.30, 40.0f))};
            return evaluateWeatherWatch(in, {}).state.clearedBriefedNotes;
        };
        QVERIFY(notes(9.0).isEmpty());
        in.aircraft.longitude = 6.0; // now 23 minutes ahead
        QVERIFY(notes(9.0).isEmpty());
        QCOMPARE(notes(-20.0).size(), 1); // gone indeed
    }

    // Two storms close to each other share an alert: it tells of the nearer one, and one check does not count twice
    void stormsCloseTogetherShareAnAlert() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        const auto twoStorms = [](const QDateTime& t) -> WeatherFieldPtr {
            auto f = QSharedPointer<WeatherField>::create(*makeStormField(t, 0.0, 4.0, 0.15, 15.0f));
            paintDisk(f->values, 0.0, 4.6, 0.15, 38000.0f);
            paintDisk(f->stormBaseFt, 0.0, 4.6, 0.15, 4000.0f);
            paintDisk(f->stormCoverPct, 0.0, 4.6, 0.15, 15.0f);
            return f;
        };
        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, twoStorms(t0))};
        in.forecastAfter = {t1, makeSource(t1, twoStorms(t1))};
        in.forecastKey = "a|b";
        WeatherWatchState st;
        QList<int> sent;
        for (int i = 0; i < 6; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            in.aircraft.longitude = i * 7.0 / 60.0;
            const auto out = evaluateWeatherWatch(in, st);
            st = out.state;
            sent << static_cast<int>(out.toSend.size());
            for (const WatchAlert& a : out.toSend) QVERIFY2(a.distanceNm < 240.0, qPrintable(QString::number(a.distanceNm)));
        }
        QCOMPARE(sent[0], 0); // not confirmed yet
        QCOMPARE(sent[1], 1);
        QCOMPARE(st.alerts.size(), 1);
        QVERIFY(st.alerts.first().fromNm < 255.0);
    }

    void replayIsNoFlight() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        WeatherWatchInput in = baseInput(t0);
        in.aircraft.simReplay = true;
        const auto out = evaluateWeatherWatch(in, {});
        QVERIFY(out.state.status == WeatherWatchStatus::OffPaused && out.toSend.isEmpty());
    }

    void slowGrowthIsAnnounced() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        WeatherWatchState st;
        QList<double> announced;
        const auto check = [&](int i, double lon, double radius, double aircraftLon) {
            WeatherWatchInput in = baseInput(t0, aircraftLon, 420.0);
            in.forecastBefore = {t0, makeSource(t0, makeStormField(t0, 0.0, lon, radius, 15.0f))};
            in.forecastAfter = {t1, makeSource(t1, makeStormField(t1, 0.0, lon, radius, 15.0f))};
            in.forecastKey = "a|b";
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            st = out.state;
            for (const WatchAlert& a : out.toSend) {
                if (a.sound) announced << a.toNm - a.fromNm;
            }
        };
        for (int i = 0; i < 12; ++i) check(i, 4.0, 0.2 + 0.09 * i, 0.0);
        QVERIFY2(announced.size() >= 2 && announced.size() <= 5, qPrintable(QString::number(announced.size())));
        QVERIFY(announced.last() >= announced.first() + 20.0);

        // A large storm that only comes into view with the flight is announced once
        st = {};
        announced.clear();
        for (int i = 0; i < 14; ++i) check(i, 8.0, 1.0, i * 7.0 / 60.0);
        QCOMPARE(announced.size(), 1);
    }

    void flightLinesReachTheCockpitWindow() {
        apron_plugin::PluginLinkState st;
        const auto apply = [&](const QStringList& lines) {
            const auto r = apron_plugin::applyServerMessage(st, PluginLinkServer::encodeFlightLines("m-1", lines).trimmed().toStdString(), 0, false);
            QVERIFY(!r.openWindow && r.chimeLevel == 0); // it is no alert
        };
        apply({"Next \"DIN\": 42 NM", "Fuel 1234 lb"});
        QCOMPARE(st.flightInfoMissionId, std::string("m-1"));
        QCOMPARE(st.flightInfo, (std::vector<std::string>{"Next \"DIN\": 42 NM", "Fuel 1234 lb"}));
        apply({});
        QVERIFY(st.flightInfo.empty());
    }

    void cockpitAlertsFollowTheAppsClockAndStayAcknowledged() {
        WatchAlert a;
        a.id = "storm-1";
        a.lifecycle = WatchAlertLifecycle::Active;
        a.level = WatchAlertLevel::Warning;
        a.title = "Storm on route";
        a.sound = true;
        const QDateTime pc(QDate(2026, 12, 22), QTime(0, 0), QTimeZone::utc());
        const QDateTime simulator = pc.addSecs(5 * 3600);
        a.reachedUtc = simulator.addSecs(20 * 60);
        const auto line = [&](const WatchAlert& alert) {
            return PluginLinkServer::encodeAlert(alert, false, simulator).trimmed().toStdString();
        };
        apron_plugin::PluginLinkState st;
        const auto r = apron_plugin::applyServerMessage(st, line(a), pc.toSecsSinceEpoch(), false);
        QVERIFY2(r.speakText.find("in 20 minutes") != std::string::npos, r.speakText.c_str());

        WatchAlert second = a, third = a;
        second.id = "storm-2";
        third.id = "storm-3";
        apron_plugin::applyServerMessage(st, line(second), pc.toSecsSinceEpoch(), false);
        apron_plugin::applyServerMessage(st, line(third), pc.toSecsSinceEpoch(), false);
        QCOMPARE(st.currentIndex, size_t(2));
        a.acknowledged = true; // as sent for a change of its distance, or again after a reconnect
        const auto again = apron_plugin::applyServerMessage(st, line(a), pc.toSecsSinceEpoch(), false);
        QVERIFY(!again.openWindow && !again.newAlertArrived && again.chimeLevel == 0);
        QCOMPARE(st.alerts.size(), size_t(2));
        QCOMPARE(st.alerts[st.currentIndex].id, std::string("storm-3")); // still the same one on show
        apron_plugin::applyServerMessage(st, line(a), pc.toSecsSinceEpoch(), false);
        QCOMPARE(st.alerts.size(), size_t(2));
    }

    // Case 4: Storm already in briefing, unchanged -> no alert
    void case04_briefedStormUnchangedNoAlert() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        auto s0 = makeStormField(t0, 0.0, 2.5, 0.30, 15.0f);
        auto s1 = makeStormField(t1, 0.0, 2.5, 0.30, 15.0f);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0)};
        in.forecastAfter = {t1, makeSource(t1, s1)};
        in.forecastKey = "f18|f21";
        in.releasedBriefing.route.routeKey = in.missionRouteKey;
        RouteHazard rh;
        rh.kind = RouteHazard::kStorm;
        rh.fromNm = 130;
        rh.toNm = 170;
        rh.baseFt = 4000;
        rh.topFt = 38000;
        rh.value = 15.0;
        in.releasedBriefing.route.hazards.append(rh);

        WeatherWatchState st;
        for (int i = 0; i < 3; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            QVERIFY(out.toSend.isEmpty());
            st = out.state;
        }
    }

    // Case 5: Briefed storm grows from 12% to 35% cover -> 1 warning
    void case05_briefedStormGrowsToWarning() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        auto s0 = makeStormField(t0, 0.0, 2.5, 0.30, 35.0f);
        auto s1 = makeStormField(t1, 0.0, 2.5, 0.30, 35.0f);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0)};
        in.forecastAfter = {t1, makeSource(t1, s1)};
        in.forecastKey = "f18|f21";
        in.releasedBriefing.route.routeKey = in.missionRouteKey;
        RouteHazard rh;
        rh.kind = RouteHazard::kStorm;
        rh.fromNm = 130;
        rh.toNm = 170;
        rh.baseFt = 4000;
        rh.topFt = 38000;
        rh.value = 12.0; // briefed at 12% caution; now 35% warning!
        in.releasedBriefing.route.hazards.append(rh);

        WeatherWatchState st;
        QList<WatchAlert> sent;
        for (int i = 0; i < 3; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            sent += out.toSend;
            st = out.state;
        }
        QCOMPARE(sent.size(), 1);
        QVERIFY(sent.first().level == WatchAlertLevel::Warning);
        QCOMPARE(sent.first().note, QString("Worse than briefed"));
    }

    // Case 6: Cover swings 9% <-> 11% for 10 checks -> at most 1 alert (hysteresis)
    void case06_hysteresisPreventsChatter() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastKey = "f18|f21";
        WeatherWatchState st;
        int sentCount = 0;

        for (int i = 0; i < 10; ++i) {
            const float cover = (i % 2 == 0) ? 11.0f : 9.0f;
            auto s0 = makeStormField(t0, 0.0, 2.5, 0.30, cover);
            auto s1 = makeStormField(t1, 0.0, 2.5, 0.30, cover);
            in.nowUtc = t0.addSecs(i * 60);
            in.forecastBefore = {t0, makeSource(t0, s0)};
            in.forecastAfter = {t1, makeSource(t1, s1)};
            const auto out = evaluateWeatherWatch(in, st);
            sentCount += out.toSend.size();
            st = out.state;
        }
        QVERIFY(sentCount <= 1);
    }

    // Case 7: Turbulence grows in 0.01 EDR steps from 0.15 to 0.25 -> 1 alert at 0.20 (after confirmation)
    void case07_turbulenceGrowsAcrossThreshold() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastKey = "f18|f21";
        WeatherWatchState st;
        QList<WatchAlert> sent;
        double firedAtEdr = 0.0;

        for (int step = 0; step <= 10; ++step) {
            const float edr = 0.15f + step * 0.01f;
            auto emptyStorm = makeStormField(t0, 0.0, 0.0, 0.0, 0.0f);
            auto turb0 = makeTurbField(t0, 0, 0.0, 2.5, 0.35, edr);
            auto turb1 = makeTurbField(t1, 0, 0.0, 2.5, 0.35, edr);
            in.nowUtc = t0.addSecs(step * 60);
            in.forecastBefore = {t0, makeSource(t0, emptyStorm, 0.0f, 0.0f, turb0)};
            in.forecastAfter = {t1, makeSource(t1, emptyStorm, 0.0f, 0.0f, turb1)};
            const auto out = evaluateWeatherWatch(in, st);
            if (!out.toSend.isEmpty()) {
                sent += out.toSend;
                firedAtEdr = edr;
            }
            st = out.state;
        }
        QCOMPARE(sent.size(), 1);
        QVERIFY(sent.first().kind == WatchHazardKind::Turbulence);
        QVERIFY(sent.first().level == WatchAlertLevel::Caution);
        // 0.20 is first detection (Candidate), 0.21 confirms it -> fires right after crossing 0.20!
        QVERIFY(firedAtEdr >= 0.20 && firedAtEdr <= 0.22);
    }

    // Cases 8 & 9: Storm in F0 and F1 120 NM apart -> halfway in time found halfway between at full strength (V on),
    // whereas with V = 0 (useMovement = false) it splits into two half-strength storms!
    void case08_09_advectionVsNoMovement() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        const QDateTime mid = t0.addSecs(90 * 60); // halfway in time (w = 0.5)

        // Storm in F0 at lon 2.0 (120 NM), in F1 at lon 4.0 (240 NM) -> 120 NM east in 3 h = 40 kt east.
        // Halfway in time (at 19:30Z), true storm is at lon 3.0 (180 NM) at full 36% strength (Warning)!
        // With V = 0, linear blend gives 18% at lon 2.0 and 18% at lon 4.0 (Caution only, NOT 36% Warning at lon 3.0)!
        auto s0 = makeStormField(t0, 0.0, 2.0, 0.28, 36.0f);
        auto s1 = makeStormField(t1, 0.0, 4.0, 0.28, 36.0f);

        // Aircraft at lon 1.0 (60 NM), flying 420 kt -> reaches lon 3.0 (120 NM ahead) in ~17 min.
        // Let's keep both checks around mid so w ~ 0.5.
        WeatherWatchInput in = baseInput(mid, 1.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0, 40.0f, 0.0f)};
        in.forecastAfter = {t1, makeSource(t1, s1, 40.0f, 0.0f)};
        in.forecastKey = "f18|f21";

        // Case 8: V ON -> finds full-strength Warning (~36%) halfway between
        WeatherWatchSettings cfgMove;
        cfgMove.useMovement = true;
        WeatherWatchState stMove;
        QList<WatchAlert> sentMove;
        for (int i = 0; i < 2; ++i) {
            in.nowUtc = mid.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, stMove, cfgMove);
            sentMove += out.toSend;
            stMove = out.state;
        }
        QCOMPARE(sentMove.size(), 1);
        QVERIFY(sentMove.first().level == WatchAlertLevel::Warning);
        QVERIFY(sentMove.first().peakValue >= 30.0);

        // Case 9: V = 0 -> blends in place into two half-strength (~18%) Caution storms
        WeatherWatchSettings cfgNoMove;
        cfgNoMove.useMovement = false;
        WeatherWatchState stNoMove;
        QList<WatchAlert> sentNoMove;
        for (int i = 0; i < 2; ++i) {
            in.nowUtc = mid.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, stNoMove, cfgNoMove);
            sentNoMove += out.toSend;
            stNoMove = out.state;
        }
        QVERIFY(!sentNoMove.isEmpty());
        for (const WatchAlert& a : sentNoMove) {
            QVERIFY(a.level == WatchAlertLevel::Caution);
            QVERIFY(a.peakValue < 30.0);
        }
    }

    // Case 10: Forecast changes at 21Z with same storm -> no second alert
    void case10_forecastRolloverSameStormNoDuplicate() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        const QDateTime t2 = t1.addSecs(3 * 3600);

        auto s0 = makeStormField(t0, 0.0, 2.5, 0.30, 25.0f);
        auto s1 = makeStormField(t1, 0.0, 2.5, 0.30, 25.0f);
        auto s2 = makeStormField(t2, 0.0, 2.5, 0.30, 25.0f);

        WeatherWatchInput in = baseInput(t1.addSecs(-120), 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0)};
        in.forecastAfter = {t1, makeSource(t1, s1)};
        in.forecastKey = "f18|f21";

        WeatherWatchState st;
        int sentCount = 0;
        for (int i = 0; i < 2; ++i) {
            in.nowUtc = t1.addSecs(-120 + i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            sentCount += out.toSend.size();
            st = out.state;
        }
        QCOMPARE(sentCount, 1);

        // Now roll over across 21Z into the (21Z, 00Z) forecast pair with the same storm
        in.nowUtc = t1.addSecs(60);
        in.forecastBefore = {t1, makeSource(t1, s1)};
        in.forecastAfter = {t2, makeSource(t2, s2)};
        in.forecastKey = "f21|f00";

        for (int i = 0; i < 3; ++i) {
            in.nowUtc = t1.addSecs(60 + i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            QVERIFY(out.toSend.isEmpty());
            st = out.state;
        }
    }

    // Case 11: App restarts after acknowledged alert -> persisted in live-flight.json, no repeat!
    void case11_restartAfterAckDoesNotRepeat() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        const QDateTime t1 = t0.addSecs(3 * 3600);
        auto s0 = makeStormField(t0, 0.0, 2.5, 0.30, 25.0f);
        auto s1 = makeStormField(t1, 0.0, 2.5, 0.30, 25.0f);

        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.forecastBefore = {t0, makeSource(t0, s0)};
        in.forecastAfter = {t1, makeSource(t1, s1)};
        in.forecastKey = "f18|f21";

        WeatherWatchState st;
        WatchAlert fired;
        for (int i = 0; i < 2; ++i) {
            in.nowUtc = t0.addSecs(i * 60);
            const auto out = evaluateWeatherWatch(in, st);
            if (!out.toSend.isEmpty()) fired = out.toSend.first();
            st = out.state;
        }
        QVERIFY(!fired.id.isEmpty());
        QVERIFY(acknowledgeWatchAlert(st, fired.id, fired.revision));

        // Persist to live-flight.json and reload (simulating app restart)
        QTemporaryDir dir;
        const QString livePath = dir.filePath("live-flight.json");
        LiveRecording rec;
        rec.milestones.missionId = in.missionId;
        rec.milestones.airborneSeen = true;
        rec.savedUtc = t0.addSecs(120);
        rec.weatherWatch = st;
        QString err;
        QVERIFY(saveLiveRecording(livePath, rec, &err));

        const auto loaded = loadLiveRecording(livePath);
        QVERIFY(loaded.has_value());
        QCOMPARE(loaded->weatherWatch.missionId, in.missionId);
        QCOMPARE(loaded->weatherWatch.alerts.size(), 1);
        QVERIFY(loaded->weatherWatch.alerts.first().acknowledged);

        // Next check after restart must NOT re-emit the acknowledged alert
        in.nowUtc = t0.addSecs(180);
        const auto afterRestart = evaluateWeatherWatch(in, loaded->weatherWatch);
        QVERIFY(afterRestart.toSend.isEmpty());
    }

    // Case 12: Preset weather (weatherSource == 0) -> watch is off_not_real_weather
    void case12_presetWeatherTurnsWatchOff() {
        const QDateTime t0(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        WeatherWatchInput in = baseInput(t0, 0.0, 420.0);
        in.aircraft.weatherSource = 0; // preset weather
        const auto out = evaluateWeatherWatch(in, {});
        QVERIFY(out.state.status == WeatherWatchStatus::OffNotRealWeather);
        QVERIFY(out.toSend.isEmpty());
    }

    // Bonus: PluginLinkServer loopback TCP round-trip, reconnect replay (sound=false), & plugin Protocol.cpp
    void pluginLinkServerAndCockpitProtocolRoundTrip() {
        PluginLinkServer server("0.1.0");
        QString err;
        QVERIFY(server.start(0, &err));
        QVERIFY(server.isListening());

        QSignalSpy spyConnected(&server, &PluginLinkServer::pluginConnected);
        QSignalSpy spyAck(&server, &PluginLinkServer::alertAcknowledged);

        WatchAlert alert;
        alert.id = "alert-1";
        alert.revision = 1;
        alert.lifecycle = WatchAlertLifecycle::Active;
        alert.level = WatchAlertLevel::Warning;
        alert.confidence = WatchConfidence::High;
        alert.kind = WatchHazardKind::Storm;
        alert.title = "Thunderstorms ahead";
        alert.lines = {"Tops FL380, cover 35%"};
        alert.note = "Not in the briefing";
        alert.distanceNm = 120.0;
        alert.reachedUtc = QDateTime(QDate(2026, 12, 15), QTime(18, 25), QTimeZone::utc());
        alert.sound = true;

        server.setCurrentState(WeatherWatchStatus::On,
                               QDateTime(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc()),
                               "VA-2612-001", {alert});

        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(2000));

        // Send plugin hello using the actual C++ plugin encoder
        const std::string helloMsg = apron_plugin::encodeHello("0.1.0", "12");
        client.write(helloMsg.c_str(), static_cast<qint64>(helloMsg.size()));
        client.flush();

        QTRY_COMPARE(spyConnected.count(), 1);
        QTRY_VERIFY(client.bytesAvailable() > 0);
        QTest::qWait(50);
        const QList<QByteArray> lines = client.readAll().split('\n');

        // Feed every server line into the actual cockpit plugin protocol state machine!
        apron_plugin::PluginLinkState pState;
        pState.connected = true;
        bool sawAlert = false;
        for (const QByteArray& raw : lines) {
            if (raw.trimmed().isEmpty()) continue;
            const auto res = apron_plugin::applyServerMessage(pState, raw.trimmed().toStdString(), 1797357600, false);
            if (!pState.alerts.empty()) {
                sawAlert = true;
                // Reconnect replay MUST have sound=false!
                QVERIFY(!pState.alerts.front().sound);
                QCOMPARE(res.chimeLevel, 0);
            }
        }
        QVERIFY(sawAlert);
        QCOMPARE(QString::fromStdString(pState.missionCode), QString("VA-2612-001"));

        // Send ack from plugin and verify server receives it
        const std::string ackMsg = apron_plugin::encodeAck("alert-1", 1);
        client.write(ackMsg.c_str(), static_cast<qint64>(ackMsg.size()));
        client.flush();
        QTRY_COMPARE(spyAck.count(), 1);
        QCOMPARE(spyAck.first().at(0).toString(), QString("alert-1"));
        QCOMPARE(spyAck.first().at(1).toInt(), 1);

        // Verify quiet-below-1000ft-AGL holding & release inside plugin Protocol.cpp
        apron_plugin::PluginLinkState lowState;
        const std::string cautionLine = PluginLinkServer::encodeAlert([&]() {
            WatchAlert c = alert;
            c.id = "alert-caut";
            c.level = WatchAlertLevel::Caution;
            c.sound = true;
            return c;
        }()).trimmed().toStdString();
        const auto heldRes = apron_plugin::applyServerMessage(lowState, cautionLine, 1797357600, true);
        QVERIFY(!heldRes.openWindow);
        QCOMPARE(heldRes.chimeLevel, 0);
        QVERIFY(lowState.alerts.size() == 1 && lowState.alerts.front().heldBelowAgl);

        const auto releasedRes = apron_plugin::releaseHeldAlerts(lowState);
        QVERIFY(releasedRes.openWindow);
        QCOMPARE(releasedRes.chimeLevel, 1);
        QVERIFY(!lowState.alerts.front().heldBelowAgl);
    }

    void heldAlertsAreNotAcknowledgedUnseen() {
        apron_plugin::PluginLinkState st;
        QCOMPARE(apron_plugin::currentAlert(st), size_t(0)); // none
        apron_plugin::stepAlert(st, 1);
        for (const char* id : {"a", "b", "c", "d"}) {
            apron_plugin::CockpitAlert alert;
            alert.id = id;
            alert.heldBelowAgl = *id == 'a' || *id == 'c';
            st.alerts.push_back(alert);
        }
        st.currentIndex = 0; // held: the first on show counts
        const auto current = [&st] { return QString::fromStdString(st.alerts[apron_plugin::currentAlert(st)].id); };
        QCOMPARE(current(), QString("b"));
        apron_plugin::stepAlert(st, 1);
        QCOMPARE(current(), QString("d"));
        apron_plugin::stepAlert(st, 1);
        QCOMPARE(current(), QString("b"));
        apron_plugin::stepAlert(st, -1);
        QCOMPARE(current(), QString("d"));
        for (auto& alert : st.alerts) alert.heldBelowAgl = true;
        QCOMPARE(apron_plugin::currentAlert(st), st.alerts.size());
    }

    void pluginMissionPickerAndAircraftConfigRoundTrip() {
        PluginLinkServer server("0.1.0");
        QVERIFY(server.start(0));

        QSignalSpy spySelect(&server, &PluginLinkServer::missionSelectionRequested);

        const QList<PluginMissionItem> missions = {
            {"m-1", "VA-2612-001 (LFPB -> LSGG) [RELEASED]"},
            {"m-2", "VA-2612-002 (LSGG -> LOWI) [BRIEFED]"},
        };
        server.setMissionList(missions, "m-1");

        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-1";
        cfg.missionCode = "VA-2612-001";
        cfg.aircraftLabel = "N510VA (C510)";
        cfg.bowKg = 2517.4;
        cfg.payloadKg = 410.0;
        cfg.fuelKg = 839.1;
        cfg.fuelLbs = 1850;
        cfg.paxCount = 3;
        cfg.baggageKg = 45;
        cfg.cargoKg = 120;
        cfg.hasCg = true;
        cfg.cgArmIn = 252.4;
        cfg.cgEnvelopePct = 50.0;
        cfg.cgShiftM = 0.04;
        cfg.stationsKg = {160.0, 130.0, 120.0};
        server.setAircraftConfig(cfg);

        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(2000));
        const std::string hello = apron_plugin::encodeHello("0.1.0", "12");
        client.write(hello.c_str(), static_cast<qint64>(hello.size()));
        client.flush();

        QTRY_VERIFY(client.bytesAvailable() > 0);
        QTest::qWait(50);
        const QList<QByteArray> lines = client.readAll().split('\n');

        apron_plugin::PluginLinkState pState;
        pState.connected = true;
        for (const QByteArray& raw : lines) {
            if (!raw.trimmed().isEmpty()) {
                apron_plugin::applyServerMessage(pState, raw.trimmed().toStdString(), 1797357600, false);
            }
        }

        QCOMPARE(pState.missions.size(), size_t(2));
        QCOMPARE(QString::fromStdString(pState.selectedMissionId), QString("m-1"));
        QCOMPARE(QString::fromStdString(pState.selectedMissionLabel()), QString("VA-2612-001 (LFPB -> LSGG) [RELEASED]"));
        QVERIFY(pState.aircraftConfig.available);
        QCOMPARE(pState.aircraftConfig.fuelLbs, 1850);
        QVERIFY(std::abs(pState.aircraftConfig.payloadKg - 410.0) < 0.2);
        QCOMPARE(pState.aircraftConfig.stationsKg.size(), size_t(3));
        QVERIFY(std::abs(pState.aircraftConfig.bowKg - 2517.4) < 0.2);

        // Select second mission from plugin -> verify server emits missionSelectionRequested("m-2")
        const std::string sel = apron_plugin::encodeSelectMission("m-2");
        client.write(sel.c_str(), static_cast<qint64>(sel.size()));
        client.flush();
        QTRY_COMPARE(spySelect.count(), 1);
        QCOMPARE(spySelect.first().at(0).toString(), QString("m-2"));

        // Verify station payload distribution (unsorted X-Plane refZ sorted fwd->aft, respects caps, exact total)
        const std::vector<float> maxKg = {200.0f, 0.0f, 300.0f, 150.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const std::vector<float> refZ  = {2.0f,   0.0f, 0.5f,   4.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const auto loads = apron_plugin::distributePayloadToStations(410.0, {160.0, 130.0, 120.0}, maxKg, refZ);
        // Active sorted by refZ: idx 2 (z=0.5) gets 160, idx 0 (z=2.0) gets 130, idx 3 (z=4.0) gets 120!
        QVERIFY(std::abs(loads[2] - 160.0f) < 0.1f);
        QVERIFY(std::abs(loads[0] - 130.0f) < 0.1f);
        QVERIFY(std::abs(loads[3] - 120.0f) < 0.1f);
        QCOMPARE(loads[1], 0.0f);

        // Verify fuel split across asymmetric wing/center tanks
        const std::vector<float> ratios = {0.35f, 0.35f, 0.30f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const auto fuel = apron_plugin::distributeFuelToTanks(1000.0, ratios);
        QVERIFY(std::abs(fuel[0] - 350.0f) < 0.1f);
        QVERIFY(std::abs(fuel[1] - 350.0f) < 0.1f);
        QVERIFY(std::abs(fuel[2] - 300.0f) < 0.1f);
        QCOMPARE(fuel[3], 0.0f);

        // Verify CG envelope mapping onto [fwd, aft]
        const float cgMid = apron_plugin::computeTargetCgOffsetZ(pState.aircraftConfig, -0.20f, 0.40f);
        QVERIFY(std::abs(cgMid - 0.10f) < 0.001f); // 50% between -0.20 and +0.40 = +0.10 m
    }

    void cockpitAsksForTheFlightPlan() {
        PluginLinkServer server("0.1.0");
        QVERIFY(server.start(0));
        QSignalSpy asked(&server, &PluginLinkServer::flightPlanRequested);
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(2000));
        client.write(QByteArray::fromStdString(apron_plugin::encodeRequestFlightPlan("m-1")));
        QTRY_COMPARE(asked.count(), 1);
        QCOMPARE(asked.first().first().toString(), QString("m-1"));

        apron_plugin::PluginLinkState st;
        const auto answer = [&st](const QByteArray& line) {
            return apron_plugin::applyServerMessage(st, line.trimmed().toStdString(), 0, false);
        };
        // X-Plane reads it line by line: they must arrive as they were
        const QString plan = "I\n1100 Version\nCYCLE 2112\nADEP LFPB\nNUMENR 2\n28 +49.500_-005.125 DRCT 0.000000 49.500000 -5.125000\n";
        const auto good = answer(PluginLinkServer::encodeFlightPlan("m-1", true, "VA2612001", plan, "Choose it yourself: OLD2B."));
        QVERIFY(good.flightPlanReply);
        QCOMPARE(QString::fromStdString(good.flightPlanText), plan);
        QCOMPARE(QString::fromStdString(good.flightPlanMissionId), QString("m-1"));
        QCOMPARE(QString::fromStdString(good.flightPlanName), QString("VA2612001"));
        QCOMPARE(QString::fromStdString(good.flightPlanMessage), QString("Choose it yourself: OLD2B."));
        const auto none = answer(PluginLinkServer::encodeFlightPlan("m-1", false, {}, {}, "No route."));
        QVERIFY(none.flightPlanReply && none.flightPlanText.empty());
        QCOMPARE(QString::fromStdString(none.flightPlanMessage), QString("No route."));
        // More than the plugin reads in one line: it says so, and is not lost
        const QByteArray tooLong = PluginLinkServer::encodeFlightPlan("m-1", true, "A", plan.repeated(200), {});
        QVERIFY(tooLong.size() < 1024);
        QVERIFY(answer(tooLong).flightPlanText.empty() && !answer(tooLong).flightPlanMessage.empty());
    }

    void pluginLoadsTheCrewInFront() {
        using namespace apron_plugin;
        const double empty = 5359 * 0.45359237, bow = 5550 * 0.45359237;
        const double crew = crewWeightKg(bow, empty);
        QVERIFY(std::abs(crew - 191 * 0.45359237) < 0.01);
        QCOMPARE(crewWeightKg(empty, empty), 0.0);
        QCOMPARE(crewWeightKg(empty - 100, empty), 0.0); // BOW below the empty weight
        QCOMPARE(crewWeightKg(7600 * 0.45359237, empty), 0.0); // another aircraft
        QCOMPARE(crewWeightKg(0.0, empty), 0.0);               // an app that does not send the BOW
        QCOMPARE(crewWeightKg(bow, 0.0), 0.0);

        const auto sum = [](const std::vector<float>& v) { return std::accumulate(v.begin(), v.end(), 0.0); };
        // Nose and tail stations of 1 kg around two pilot seats, a cabin and a baggage hold.
        const std::vector<float> maxKg = {1.0f, 110.0f, 110.0f, 400.0f, 150.0f, 1.0f, 0.0f, 0.0f, 0.0f};
        const std::vector<float> refZ = {-5.0f, -2.0f, -2.0f, 0.5f, 3.0f, 6.0f, 0.0f, 0.0f, 0.0f};
        for (const std::vector<double>& stations : {std::vector<double>{160.0, 40.0}, std::vector<double>{}}) {
            const auto loads = distributePayloadToStations(200.0, stations, maxKg, refZ, 180.0);
            QVERIFY(std::abs(sum(loads) - 380.0) < 0.1);
            QCOMPARE(loads[0], 0.0f);
            QCOMPARE(loads[5], 0.0f);
            QVERIFY(loads[1] + loads[2] >= 180.0f - 0.1f);
            for (size_t i = 0; i < maxKg.size(); ++i) QVERIFY(loads[i] <= maxKg[i] + 0.1f);
        }
        // No passengers: the crew alone.
        const auto empties = distributePayloadToStations(0.0, {}, maxKg, refZ, crew);
        QVERIFY(std::abs(empties[1] - crew) < 0.01);
        QVERIFY(std::abs(sum(empties) - crew) < 0.01);
        // Seats too small for everything: the weight is still all there.
        QVERIFY(std::abs(sum(distributePayloadToStations(900.0, {}, maxKg, refZ, 180.0)) - 1080.0) < 0.1);
        QVERIFY(std::abs(sum(distributePayloadToStations(900.0, {500.0, 400.0}, maxKg, refZ, 800.0)) - 1700.0) < 0.1);
    }

    void pluginPreflightAirportTimeGateAndStartHandshake() {
        PluginLinkServer server("0.1.0");
        QVERIFY(server.start(0));
        QSignalSpy spyStart(&server, &PluginLinkServer::missionStartRequested);

        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-gate";
        cfg.missionCode = "VA-2612-007";
        cfg.aircraftLabel = "N510VA (C510)";
        cfg.departureIcao = "LFPB";
        cfg.hasDeparturePos = true;
        cfg.departureLat = 48.9694;
        cfg.departureLon = 2.4414;
        cfg.departureUtc = "2026-12-17T14:00:00Z";
        server.setMissionList({{"m-gate", "VA-2612-007 (LFPB -> LSGG) [RELEASED]"}}, "m-gate");
        server.setAircraftConfig(cfg);

        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(2000));
        const std::string hello = apron_plugin::encodeHello("0.2.0", "12");
        client.write(hello.c_str(), static_cast<qint64>(hello.size()));
        client.flush();

        QTRY_VERIFY(client.bytesAvailable() > 0);
        QTest::qWait(50);
        apron_plugin::PluginLinkState pState;
        pState.connected = true;
        for (const QByteArray& raw : client.readAll().split('\n')) {
            if (!raw.trimmed().isEmpty()) {
                apron_plugin::applyServerMessage(pState, raw.trimmed().toStdString(), 1797516000, false);
            }
        }
        QVERIFY(pState.aircraftConfig.hasDeparturePos);
        QCOMPARE(QString::fromStdString(pState.aircraftConfig.departureIcao), QString("LFPB"));
        QVERIFY(pState.aircraftConfig.departureEpochSec > 0);

        const int64_t depEpoch = pState.aircraftConfig.departureEpochSec;

        // 1. Wrong airport (Geneva LSGG ~220 NM away) -> cannot start
        int dDays = 0;
        float zSec = 0.0f;
        apron_plugin::computeSetTimeDatarefs(depEpoch - 900, 2.4414, dDays, zSec);
        const auto rdWrongApt = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 46.238, 6.109, dDays, zSec, zSec + 6.109 * 240.0, depEpoch);
        QVERIFY(!rdWrongApt.airportOk);
        QVERIFY(rdWrongApt.distanceToDepNm > 150.0);
        QVERIFY(!rdWrongApt.canStart());

        // 2. Right airport (LFPB), but 2 hours early (> 1 hour before departure) -> cannot start
        apron_plugin::computeSetTimeDatarefs(depEpoch - 7200, 2.4414, dDays, zSec);
        const auto rdTooEarly = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 48.970, 2.442, dDays, zSec, zSec + 2.442 * 240.0, depEpoch);
        QVERIFY(rdTooEarly.airportOk);
        QVERIFY(!rdTooEarly.timeOk);
        QCOMPARE(rdTooEarly.deltaMin, -120);
        QVERIFY(!rdTooEarly.canStart());

        // 3. Set Time helper places sim 15 min before departure (also test UTC midnight crossover at lon +150!)
        const int64_t midnightDep = apron_plugin::parseIsoUtcEpoch("2026-12-17T23:30:00Z");
        int midDays = 0;
        float midZ = 0.0f;
        apron_plugin::computeSetTimeDatarefs(midnightDep - 900, 150.0, midDays, midZ);
        const double estLocal = std::fmod(midZ + 150.0 * 240.0 + 86400.0, 86400.0);
        const int64_t recovered = apron_plugin::simUtcEpochFromDatarefs(midDays, midZ, estLocal, 150.0, midnightDep);
        QVERIFY(std::llabs(recovered - (midnightDep - 900)) <= 1);

        // 4. Right airport + 15 min before ETD -> canStart() == true!
        apron_plugin::computeSetTimeDatarefs(depEpoch - 900, 2.4414, dDays, zSec);
        const auto rdReady = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 48.970, 2.442, dDays, zSec, zSec + 2.442 * 240.0, depEpoch);
        QVERIFY(rdReady.airportOk);
        QVERIFY(rdReady.timeOk);
        QCOMPARE(rdReady.deltaMin, -15);
        QVERIFY(rdReady.canStart());

        // 5. Plugin sends start_mission -> server receives & replies mission_started -> plugin marks started!
        const std::string startMsg = apron_plugin::encodeStartMission(
            "m-gate", true, "LFPB", apron_plugin::formatIsoUtc(rdReady.simUtcEpochSec));
        client.write(startMsg.c_str(), static_cast<qint64>(startMsg.size()));
        client.flush();
        QTRY_COMPARE(spyStart.count(), 1);
        QCOMPARE(spyStart.first().at(0).toString(), QString("m-gate"));
        QCOMPARE(spyStart.first().at(1).toBool(), true);
        QCOMPARE(spyStart.first().at(2).toString(), QString("LFPB"));

        server.sendMissionStarted("m-gate", true, "Mission VA-2612-007 started -- ready in Apron Dispatch");
        QTRY_VERIFY(client.bytesAvailable() > 0);
        bool gotReply = false;
        for (const QByteArray& raw : client.readAll().split('\n')) {
            if (!raw.trimmed().isEmpty()) {
                const auto res = apron_plugin::applyServerMessage(pState, raw.trimmed().toStdString(), depEpoch, false);
                if (res.missionStartedReply) {
                    gotReply = res.missionStartedOk;
                }
            }
        }
        QVERIFY(gotReply);
        QVERIFY(pState.isSelectedMissionStarted());
    }

    void pluginArrivalReadinessAndCompletedRoundTrip() {
        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-end";
        cfg.missionCode = "VA-2612-009";
        cfg.arrivalIcao = "LSGG";
        cfg.hasArrivalPos = true;
        cfg.arrivalLat = 46.2381;
        cfg.arrivalLon = 6.1089;
        cfg.arrivalParking = "48A";
        cfg.hasArrivalParkingPos = true;
        cfg.arrivalParkingLat = 46.245375;
        cfg.arrivalParkingLon = 6.124862;

        apron_plugin::PluginLinkState pState;
        pState.selectedMissionId = "m-end";
        apron_plugin::applyServerMessage(pState, PluginLinkServer::encodeAircraftConfig(cfg).trimmed().toStdString(), 1797516000, false);

        const auto arrWrong = apron_plugin::evaluateArrivalReadiness(
            pState.aircraftConfig, true, 46.40, 6.11, 0.0, false, true);
        QVERIFY(!arrWrong.airportOk);
        QVERIFY(!arrWrong.allMet());

        const auto arrRight = apron_plugin::evaluateArrivalReadiness(
            pState.aircraftConfig, true, 46.245390, 6.124880, 0.0, false, true);
        QVERIFY(arrRight.airportOk);
        QVERIFY(arrRight.enginesOff);
        QVERIFY(arrRight.parkingBrakeSet);
        QVERIFY(arrRight.allMet());

        // Another stand of LSGG (stand 69, ~1.2 km from the briefed 48A): still complete.
        const auto arrOtherStand = apron_plugin::evaluateArrivalReadiness(
            pState.aircraftConfig, true, 46.237305, 6.113204, 0.0, false, true);
        QVERIFY(arrOtherStand.airportOk);
        QVERIFY(!arrOtherStand.parkingOk);
        QVERIFY(arrOtherStand.allMet());

        const QByteArray doneLine = PluginLinkServer::encodeMissionCompleted(
            "m-end", "Mission VA-2612-009 completed at LSGG").trimmed();
        const auto doneRes = apron_plugin::applyServerMessage(pState, doneLine.toStdString(), 1797516000, false);
        QVERIFY(doneRes.missionCompletedReply);
        QVERIFY(doneRes.openWindow);
        QCOMPARE(doneRes.chimeLevel, 1);
        QVERIFY(doneRes.speak);
        QVERIFY(pState.isSelectedMissionCompleted());
    }

    void aptDatParkingParserAndPluginStandGate() {
        const QByteArray sampleApt =
            "I\n1200 Generated\n"
            "1    220 0 0 LFPB Paris Le Bourget\n"
            "1300 48.948320 2.431311 114.8 tie_down jets|turboprops G1_1\n"
            "1301 B general_aviation\n"
            "1300 48.962198 2.445167 206.1 tie_down jets|turboprops D Falcon 1\n"
            "1301 C general_aviation\n"
            "1   1411 0 0 LSGG Geneva\n"
            "1300 46.238000 6.109000 45.0 gate jets Gate 10\n"
            "1301 D airline\n";
        QBuffer buf;
        buf.setData(sampleApt);
        QVERIFY(buf.open(QIODevice::ReadOnly));

        const auto parsed = parseAptDat(buf, {"LFPB"});
        QCOMPARE(parsed.size(), 1);
        const QList<ParkingSpot> spots = parsed.value("LFPB").stands;
        QCOMPARE(spots.size(), 2);
        // Sorted alphabetically: "D Falcon 1" then "G1_1"
        QCOMPARE(spots[0].name, QString("D Falcon 1"));
        QCOMPARE(spots[0].sizeCode, QString("C"));
        QVERIFY(std::abs(spots[0].headingTrueDeg - 206.1) < 0.01);
        QCOMPARE(spots[1].name, QString("G1_1"));
        QCOMPARE(spots[1].sizeCode, QString("B"));

        // Verify plugin pre-flight gate enforces exact departure stand (<= 50 m) when briefed
        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-stand";
        cfg.missionCode = "VA-2612-008";
        cfg.departureIcao = "LFPB";
        cfg.hasDeparturePos = true;
        cfg.departureLat = 48.9694;
        cfg.departureLon = 2.4414;
        cfg.departureParking = "D Falcon 1";
        cfg.hasDepartureParkingPos = true;
        cfg.departureParkingLat = 48.962198;
        cfg.departureParkingLon = 2.445167;
        cfg.departureParkingHdg = 206.1;
        cfg.departureUtc = "2026-12-17T14:00:00Z";

        const QByteArray line = PluginLinkServer::encodeAircraftConfig(cfg).trimmed();
        apron_plugin::PluginLinkState pState;
        apron_plugin::applyServerMessage(pState, line.toStdString(), 1797516000, false);
        QVERIFY(pState.aircraftConfig.hasDepartureParkingPos);
        QCOMPARE(QString::fromStdString(pState.aircraftConfig.departureParking), QString("D Falcon 1"));

        const int64_t depEpoch = pState.aircraftConfig.departureEpochSec;
        int dDays = 0;
        float zSec = 0.0f;
        apron_plugin::computeSetTimeDatarefs(depEpoch - 900, 2.445167, dDays, zSec);

        // Parked at LFPB (G1_1), ~1.8 km away from D Falcon 1 -> airport OK, parking NOT OK -> cannot start!
        const auto rdWrongStand = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 48.948320, 2.431311, dDays, zSec, zSec + 2.431311 * 240.0, depEpoch);
        QVERIFY(rdWrongStand.airportOk);
        QVERIFY(rdWrongStand.parkingRequired);
        QVERIFY(!rdWrongStand.parkingOk);
        QVERIFY(rdWrongStand.distanceToParkingM > 500.0);
        QVERIFY(!rdWrongStand.canStart());

        // Moved onto D Falcon 1 (~5 m away) -> parking OK -> canStart() == true!
        const auto rdRightStand = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 48.962220, 2.445180, dDays, zSec, zSec + 2.445180 * 240.0, depEpoch);
        QVERIFY(rdRightStand.airportOk);
        QVERIFY(rdRightStand.parkingOk);
        QVERIFY(rdRightStand.distanceToParkingM < 50.0);
        QVERIFY(rdRightStand.canStart());
    }

    void automaticEndOfMissionDetectionChecksStandEnginesAndBrake() {
        Airport lsgg;
        lsgg.id = "apt-lsgg";
        lsgg.icao = "LSGG";
        lsgg.latitude = 46.2381;
        lsgg.longitude = 6.1089;
        ParkingSpot stand48A;
        stand48A.name = "48A";
        stand48A.latitude = 46.245375;
        stand48A.longitude = 6.124862;
        stand48A.headingTrueDeg = 135.7;
        stand48A.type = "tie_down";
        ParkingSpot stand69;
        stand69.name = "69";
        stand69.latitude = 46.237305;
        stand69.longitude = 6.113204;
        stand69.headingTrueDeg = 135.0;
        stand69.type = "gate";
        lsgg.parkingSpots = {stand48A, stand69};

        Mission m;
        m.id = "m-end";
        m.missionCode = "VA-2612-009";
        m.status = MissionStatus::InFlight;
        m.arrivalAirportId = lsgg.id;
        m.arrivalParking = "48A";

        LiveFlightMilestones ms;
        ms.missionId = m.id;
        ms.airborneSeen = true;
        ms.offBlockUtc = "2026-12-17T10:00";
        ms.takeoffUtc = "2026-12-17T10:10";
        ms.landingUtc = "2026-12-17T11:05";
        ms.landings = 1;

        XPlaneAircraftState st;
        st.valid = true;
        st.onGround = true;
        st.groundSpeedKts = 0.0;
        st.latitude = 46.245390; // ~2 m from stand 48A
        st.longitude = 6.124880;

        // 1. Engine still running -> NOT complete
        st.engineRunning = true;
        st.parkingBrakeSet = true;
        MissionEndCheck chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.eligible);
        QVERIFY(!chk.enginesOff);
        QVERIFY(!chk.shouldComplete());

        // 2. Engines off, parking brake NOT set -> NOT complete
        st.engineRunning = false;
        st.parkingBrakeSet = false;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.enginesOff);
        QVERIFY(!chk.parkingBrakeSet);
        QVERIFY(!chk.shouldComplete());
        QVERIFY(chk.statusSummary().contains("set parking brake"));

        // 3. Engines off + brake set at stand 69 (~1.2 km from the briefed 48A, which may be taken):
        //    any stand of the arrival airport completes, and the stand actually used is recorded.
        st.parkingBrakeSet = true;
        st.latitude = stand69.latitude;
        st.longitude = stand69.longitude;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.arrivalAirportOk);
        QVERIFY(chk.arrivalParkingRequired);
        QVERIFY(!chk.arrivalParkingOk);
        QVERIFY(chk.distanceToParkingM > 500.0);
        QCOMPARE(chk.parkedStandName, QString("69"));
        QVERIFY(chk.shouldComplete());
        QCOMPARE(chk.parkedAt(), QString("LSGG stand 69 (briefed 48A)"));

        // 3b. Stopped on the apron away from any stand, still at the airport -> complete, no stand named
        st.latitude = 46.2400;
        st.longitude = 6.1180;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.parkedStandName.isEmpty());
        QVERIFY(chk.shouldComplete());
        QCOMPARE(chk.parkedAt(), QString("LSGG"));

        // 4. Engines off + brake set + on briefed stand 48A -> COMPLETE!
        st.latitude = 46.245390;
        st.longitude = 6.124880;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.arrivalAirportOk);
        QVERIFY(chk.arrivalParkingOk);
        QVERIFY(chk.enginesOff);
        QVERIFY(chk.parkingBrakeSet);
        QVERIFY(chk.shouldComplete());
        QCOMPARE(chk.parkedAt(), QString("LSGG stand 48A"));
    }

    void missionTimelineAndWeatherCheckEndToEnd() {
        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-tl";
        cfg.missionCode = "VA-2612-010";
        cfg.departureIcao = "LFMN";
        cfg.hasDeparturePos = true;
        cfg.departureLat = 43.6584;
        cfg.departureLon = 7.2159;
        cfg.departureUtc = "2026-12-17T14:30:00Z";
        cfg.arrivalIcao = "LSGG";
        cfg.hasArrivalPos = true;
        cfg.arrivalLat = 46.2381;
        cfg.arrivalLon = 6.1089;
        cfg.arrivalParking = "48A";
        cfg.hasArrivalParkingPos = true;
        cfg.arrivalParkingLat = 46.245375;
        cfg.arrivalParkingLon = 6.124862;
        cfg.payloadKg = 320.0;
        cfg.fuelKg = 800.0;
        cfg.fuelLbs = 1764;
        cfg.plannedCruiseAltFt = 35000;

        apron_plugin::PluginLinkState pState;
        apron_plugin::applyServerMessage(pState, PluginLinkServer::encodeAircraftConfig(cfg).trimmed().toStdString(), 1797517800, false);
        QCOMPARE(pState.aircraftConfig.plannedCruiseAltFt, 35000);
        const auto form = [&] { return QString::fromStdString(apron_plugin::flightPlanFormText(pState.aircraftConfig)); };
        QCOMPARE(form(), QString("X-Plane's flight plan form: no alternate, altitude 35,000 ft"));
        cfg.alternateIcao = "LFLY";
        cfg.plannedCruiseAltFt = 900;
        apron_plugin::applyServerMessage(pState, PluginLinkServer::encodeAircraftConfig(cfg).trimmed().toStdString(), 1797517800, false);
        QCOMPARE(form(), QString("X-Plane's flight plan form: alternate LFLY, altitude 900 ft"));
        pState.aircraftConfig.plannedCruiseAltFt = 0;
        QCOMPARE(form(), QString("X-Plane's flight plan form: alternate LFLY"));
        pState.aircraftConfig.plannedCruiseAltFt = 35000; // as before for what follows

        const int64_t depEpoch = pState.aircraftConfig.departureEpochSec;
        int dDays = 0;
        float zSec = 0.0f;
        apron_plugin::computeSetTimeDatarefs(depEpoch - 900, 7.2159, dDays, zSec);

        // Live weather OFF -> cannot start
        const auto rdNoWx = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 43.6584, 7.2159, dDays, zSec, zSec + 7.2159 * 240.0, depEpoch,
            /*weatherSource=*/0, /*loadOk=*/true);
        QVERIFY(rdNoWx.weatherKnown);
        QVERIFY(!rdNoWx.weatherOk);
        QVERIFY(!rdNoWx.canStart());

        // Load not applied -> cannot start
        const auto rdNoLoad = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 43.6584, 7.2159, dDays, zSec, zSec + 7.2159 * 240.0, depEpoch,
            /*weatherSource=*/1, /*loadOk=*/false);
        QVERIFY(rdNoLoad.weatherOk);
        QVERIFY(!rdNoLoad.loadOk);
        QVERIFY(!rdNoLoad.canStart());

        // All checks green -> canStart() == true
        const auto rdAllOk = apron_plugin::evaluatePreflightReadiness(
            pState.aircraftConfig, true, 43.6584, 7.2159, dDays, zSec, zSec + 7.2159 * 240.0, depEpoch,
            /*weatherSource=*/1, /*loadOk=*/true);
        QVERIFY(rdAllOk.canStart());

        // Full 7-milestone MissionTimeline: START -> T/O -> CRZ -> DES -> LDG -> PARK -> END
        apron_plugin::MissionTimeline tl;
        const int64_t tStart = depEpoch - 900;
        apron_plugin::startMissionTimeline(tl, pState.aircraftConfig, 100.0, tStart);
        QVERIFY(tl.active);
        QCOMPARE(tl.startedUtcSec, tStart);
        QCOMPARE(tl.plannedTakeoffUtcSec, depEpoch);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::PreTakeoff);

        // Takeoff
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 900,
                                            false, 43.70, 7.15, 2500.0, 2400.0, 2200.0, 180.0, true, false);
        QCOMPARE(tl.takeoffUtcSec, tStart + 900);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Takeoff);

        // Cruise at FL350
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 1800,
                                            false, 45.00, 6.65, 35000.0, 32000.0, 50.0, 340.0, true, false);
        QCOMPARE(tl.cruiseUtcSec, tStart + 1800);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Cruise);

        // Descent
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 2700,
                                            false, 45.80, 6.30, 28000.0, 25000.0, -1800.0, 290.0, true, false);
        QCOMPARE(tl.descentUtcSec, tStart + 2700);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Descent);

        // Touchdown at LSGG
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 3600,
                                            true, 46.2381, 6.1089, 1411.0, 0.0, 0.0, 60.0, true, false);
        QCOMPARE(tl.landingUtcSec, tStart + 3600);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Landing);
        QVERIFY(!tl.completed);

        // Stopped during taxi with the engine still running -> not parked yet (any stand would do once shut down)
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 3700,
                                            true, 46.237305, 6.113204, 1411.0, 0.0, 0.0, 0.0, true, true);
        QVERIFY(!tl.completed);
        QVERIFY(!tl.awaitingAppCompletion);

        // Stopped on stand 48A with engines OFF & parking brake SET -> PARK & awaiting Apron Dispatch confirmation
        apron_plugin::updateMissionTimeline(tl, pState.aircraftConfig, tStart + 3725,
                                            true, 46.245390, 6.124880, 1411.0, 0.0, 0.0, 0.0, false, true);
        QVERIFY(tl.awaitingAppCompletion);
        QVERIFY(!tl.completed);
        QCOMPARE(tl.parkingUtcSec, tStart + 3725);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Parking);

        // Once Apron Dispatch logs the flight and sends mission_completed, timeline completes cleanly
        apron_plugin::markTimelineCompleted(tl, 3825.0, tStart + 3725, "Flight logged");
        QVERIFY(tl.completed);
        QVERIFY(!tl.awaitingAppCompletion);
        QCOMPARE(tl.completedUtcSec, tStart + 3725);
        QVERIFY(tl.stage == apron_plugin::TimelineStage::Completed);
        QCOMPARE(QString::fromStdString(apron_plugin::formatMissionTimer(tl.endElapsedSec - tl.startElapsedSec)),
                 QString("T+01:02:05"));

        // End Mission message round-trip over PluginLinkServer
        PluginLinkServer server("0.1.0");
        QVERIFY(server.start(0));
        QSignalSpy spyEnd(&server, &PluginLinkServer::missionEndRequested);
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(2000));
        const std::string endMsg = apron_plugin::encodeEndMission("m-tl");
        client.write(endMsg.c_str(), static_cast<qint64>(endMsg.size()));
        client.flush();
        QTRY_COMPARE(spyEnd.count(), 1);
        QCOMPARE(spyEnd.first().at(0).toString(), QString("m-tl"));
    }

    void multiHourRouteUsesFullDestEtaForFuelAndAirportWindow() {
        const QDateTime t0(QDate(2026, 12, 18), QTime(10, 0, 0), QTimeZone::utc());
        WeatherWatchInput in;
        in.nowUtc = t0;
        in.connected = true;
        in.missionActive = true;
        in.missionId = "m-long";
        in.arrivalIcao = "DEST";
        in.plannedCruiseKts = 200; // 800 NM / 200 kt = 4 hours
        in.cruiseFuelFlowLph = 2000.0;
        in.reserveFuelLbs = 1500;
        in.contingencyFuelLbs = 300;
        in.aircraft.valid = true;
        in.aircraft.onGround = false;
        in.aircraft.latitude = 0.0;
        in.aircraft.longitude = 0.0;
        in.aircraft.altitudeMslFt = 20000.0;
        in.aircraft.groundSpeedKts = 200.0;
        in.aircraft.verticalSpeedFpm = 0.0;
        in.aircraft.weatherSource = 1;
        in.aircraft.fuelTotalLbs = 3500.0; // enough for 1h (1500 left), NOT enough for 4h (-4500 left!)
        in.flightPath.totalNm = 800.0;
        in.flightPath.cruiseFt = 20000;
        in.flightPath.climbNm = 30.0;
        in.flightPath.descentNm = 30.0;

        RouteNode dep, arr;
        dep.ident = "ORIG"; dep.latitude = 0.0; dep.longitude = 0.0; dep.cumulativeNm = 0.0;
        arr.ident = "DEST"; arr.latitude = 0.0; arr.longitude = 13.3333; arr.cumulativeNm = 800.0;
        in.route = {dep, arr};

        // Dummy valid forecast so watch is active
        in.forecastBefore.validUtc = t0;
        in.forecastBefore.source = [](WeatherLayer, int) { return WeatherFieldPtr{}; };

        // IFR destination report
        RouteWeatherStation destStn;
        destStn.icao = "DEST";
        destStn.weather.metarRaw = "DEST 181000Z 00000KT 1SM OVC003 10/10 Q1013";
        destStn.weather.ceilingFt = 300;
        destStn.weather.visibility = "1SM";
        destStn.weather.flightCategory = "LIFR";
        in.airportReports = {destStn};

        WeatherWatchState st;
        WeatherWatchSettings cfg;
        // Two checks to confirm alerts
        WeatherWatchOutput out1 = evaluateWeatherWatch(in, st, cfg);
        in.nowUtc = t0.addSecs(60);
        WeatherWatchOutput out2 = evaluateWeatherWatch(in, out1.state, cfg);

        bool sawFuelWarning = false;
        bool sawDestAlert = false;
        for (const WatchAlert& a : out2.toSend) {
            if (a.kind == WatchHazardKind::LandingFuel && a.level == WatchAlertLevel::Warning) sawFuelWarning = true;
            if (a.kind == WatchHazardKind::AirportCeilingVis) sawDestAlert = true;
        }
        QVERIFY(sawFuelWarning);  // 4-hour burn must trigger low-fuel warning immediately
        // The plan knows better: less in the descent, more against the wind
        const auto warns = [&](int burnLbs, int minutes) {
            WeatherWatchInput planned = in;
            planned.toGoBurnLbs = burnLbs;
            planned.toGoMin = minutes;
            const WeatherWatchOutput first = evaluateWeatherWatch(planned, {}, cfg);
            planned.nowUtc = planned.nowUtc.addSecs(60);
            const WeatherWatchOutput second = evaluateWeatherWatch(planned, first.state, cfg);
            return std::any_of(second.toSend.cbegin(), second.toSend.cend(), [](const WatchAlert& a) { return a.kind == WatchHazardKind::LandingFuel; });
        };
        QVERIFY(!warns(1400, 240)); // 2100 left
        QVERIFY(warns(1400, 150));
        QVERIFY(!sawDestAlert);   // destination is ~4h away (> 60 min), must NOT fire cockpit alert yet

        bool sawDestNearby = false;
        for (const WatchHazard& h : out2.state.nearbyHazards) {
            if (h.kind == WatchHazardKind::AirportCeilingVis && h.airportIcao == "DEST") sawDestNearby = true;
        }
        QVERIFY(sawDestNearby);
    }

    void parkedAndNonRealWeatherUpdateLastCheckedUtc() {
        const QDateTime t0(QDate(2026, 12, 18), QTime(10, 0, 0), QTimeZone::utc());
        WeatherWatchInput in;
        in.nowUtc = t0;
        in.connected = true;
        in.missionActive = true;
        in.missionId = "m-park";
        RouteNode a, b;
        a.ident = "A"; a.latitude = 0.0; a.longitude = 0.0;
        b.ident = "B"; b.latitude = 0.0; b.longitude = 2.0; b.cumulativeNm = 120.0;
        in.route = {a, b};
        in.aircraft.valid = true;
        in.aircraft.onGround = true;
        in.aircraft.groundSpeedKts = 0.0;
        in.aircraft.parkingBrakeSet = true;
        in.aircraft.engineRunning = false;
        in.aircraft.weatherSource = 1;

        WeatherWatchState st;
        WeatherWatchSettings cfg;
        WeatherWatchOutput out = evaluateWeatherWatch(in, st, cfg);
        QVERIFY(out.state.status == WeatherWatchStatus::OffOnGround);
        QCOMPARE(out.state.lastCheckedUtc, t0);

        in.nowUtc = t0.addSecs(600);
        in.aircraft.weatherSource = 0; // preset weather
        out = evaluateWeatherWatch(in, out.state, cfg);
        QVERIFY(out.state.status == WeatherWatchStatus::OffNotRealWeather);
        QCOMPARE(out.state.lastCheckedUtc, t0.addSecs(600));
    }

    void descentIcingConfirmsAcrossTwoChecks() {
        const QDateTime t0(QDate(2026, 12, 18), QTime(10, 0, 0), QTimeZone::utc());
        WeatherWatchInput in;
        in.nowUtc = t0;
        in.connected = true;
        in.missionActive = true;
        in.missionId = "m-desc";
        in.plannedCruiseKts = 240;
        in.aircraft.valid = true;
        in.aircraft.onGround = false;
        in.aircraft.latitude = 0.0;
        in.aircraft.longitude = 0.5; // 30 NM along 120 NM route, descending into destination
        in.aircraft.altitudeMslFt = 18000.0;
        in.aircraft.altitudeAglFt = 18000.0;
        in.aircraft.groundSpeedKts = 240.0;
        in.aircraft.verticalSpeedFpm = -1500.0;
        in.aircraft.weatherSource = 1;
        in.flightPath.totalNm = 120.0;
        in.flightPath.cruiseFt = 20000;
        in.flightPath.climbNm = 20.0;
        in.flightPath.descentNm = 90.0; // continuous descent from 30 NM to 120 NM

        RouteNode dep, arr;
        dep.ident = "ORIG"; dep.latitude = 0.0; dep.longitude = 0.0; dep.cumulativeNm = 0.0;
        arr.ident = "DEST"; arr.latitude = 0.0; arr.longitude = 2.0; arr.cumulativeNm = 120.0;
        in.route = {dep, arr};

        auto cover = QSharedPointer<WeatherField>::create();
        cover->layer = WeatherLayer::CloudCover; cover->level = 2; cover->validUtc = t0;
        cover->values = makeGrid(80.0f);
        auto base = QSharedPointer<WeatherField>::create();
        base->layer = WeatherLayer::CloudBase; base->level = 2; base->validUtc = t0;
        base->values = makeGrid(6000.0f);
        auto tops = QSharedPointer<WeatherField>::create();
        tops->layer = WeatherLayer::CloudTops; tops->level = 2; tops->validUtc = t0;
        tops->values = makeGrid(20000.0f);
        auto temp = QSharedPointer<WeatherField>::create();
        temp->layer = WeatherLayer::Temperature; temp->validUtc = t0;
        temp->values = makeGrid(-8.0f);

        in.forecastBefore.validUtc = t0;
        in.forecastBefore.source = [=](WeatherLayer layer, int level) -> WeatherFieldPtr {
            if (layer == WeatherLayer::CloudCover && level == 2) return cover;
            if (layer == WeatherLayer::CloudBase && level == 2) return base;
            if (layer == WeatherLayer::CloudTops && level == 2) return tops;
            if (layer == WeatherLayer::Temperature) return temp;
            return {};
        };
        in.forecastAfter.validUtc = t0.addSecs(3 * 3600);
        in.forecastAfter.source = in.forecastBefore.source;

        WeatherWatchState st;
        WeatherWatchSettings cfg;
        WeatherWatchOutput out1 = evaluateWeatherWatch(in, st, cfg);
        in.nowUtc = t0.addSecs(60);
        in.aircraft.longitude = 0.56;
        WeatherWatchOutput out2 = evaluateWeatherWatch(in, out1.state, cfg);

        bool confirmedIcing = false;
        for (const WatchAlert& a : out2.toSend) {
            if (a.kind == WatchHazardKind::Icing) {
                confirmedIcing = true;
                QVERIFY(a.baseFt <= a.topFt);
            }
        }
        QVERIFY(confirmedIcing);
    }

    void protocolRespectsVoiceAcknowledgedAndEuropeanLocale() {
        PluginAircraftConfig cfg;
        cfg.available = true;
        cfg.missionId = "m-loc";
        cfg.missionCode = "VA-LOC";
        cfg.hasDeparturePos = true;
        cfg.departureLat = 48.96944;
        cfg.departureLon = 2.44139;
        cfg.payloadKg = 1234.5;
        cfg.fuelKg = 987.5;
        const std::string cfgLine = PluginLinkServer::encodeAircraftConfig(cfg).trimmed().toStdString();

        WatchAlert ackAlert;
        ackAlert.id = "storm-1";
        ackAlert.revision = 1;
        ackAlert.level = WatchAlertLevel::Warning;
        ackAlert.kind = WatchHazardKind::Storm;
        ackAlert.title = "Storm ahead";
        ackAlert.sound = true;
        ackAlert.voiceAllowed = false;
        ackAlert.acknowledged = true;
        const std::string ackLine = PluginLinkServer::encodeAlert(ackAlert).trimmed().toStdString();

        WatchAlert silentVoiceAlert = ackAlert;
        silentVoiceAlert.id = "turb-2";
        silentVoiceAlert.acknowledged = false;
        silentVoiceAlert.voiceAllowed = false;
        const std::string noVoiceLine = PluginLinkServer::encodeAlert(silentVoiceAlert).trimmed().toStdString();

        const char* prevLocale = std::setlocale(LC_NUMERIC, nullptr);
        const std::string savedLocale = prevLocale ? prevLocale : "C";
        if (!std::setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
            std::setlocale(LC_NUMERIC, "German_Germany.1252");
        }

        apron_plugin::PluginLinkState st;
        apron_plugin::applyServerMessage(st, cfgLine, 1797500000, false);
        const apron_plugin::ApplyResult rAck = apron_plugin::applyServerMessage(st, ackLine, 1797500000, false);
        const apron_plugin::ApplyResult rNoVoice = apron_plugin::applyServerMessage(st, noVoiceLine, 1797500000, false);

        const std::string compLine = PluginLinkServer::encodeMissionCompleted("m-loc", "Logged").trimmed().toStdString();
        const apron_plugin::ApplyResult rComp1 = apron_plugin::applyServerMessage(st, compLine, 1797500000, false);
        const apron_plugin::ApplyResult rComp2 = apron_plugin::applyServerMessage(st, compLine, 1797500000, false);

        std::setlocale(LC_NUMERIC, savedLocale.c_str());

        QVERIFY(std::abs(st.aircraftConfig.departureLat - 48.96944) < 1e-5);
        QVERIFY(std::abs(st.aircraftConfig.departureLon - 2.44139) < 1e-5);
        QVERIFY(std::abs(st.aircraftConfig.payloadKg - 1234.5) < 1e-2);
        QVERIFY(std::abs(st.aircraftConfig.fuelKg - 987.5) < 1e-2);

        QVERIFY(!rAck.openWindow);
        QVERIFY(!rAck.newAlertArrived);
        QCOMPARE(rAck.chimeLevel, 0);
        QVERIFY(!rAck.speak);

        QVERIFY(rNoVoice.openWindow);
        QCOMPARE(rNoVoice.chimeLevel, 2);
        QVERIFY(!rNoVoice.speak);

        QCOMPARE(rComp1.chimeLevel, 1);
        QVERIFY(rComp1.speak);
        QCOMPARE(rComp2.chimeLevel, 0);
        QVERIFY(!rComp2.speak);
    }
};

QTEST_MAIN(WeatherWatchTest)
#include "tst_weather_watch.moc"
