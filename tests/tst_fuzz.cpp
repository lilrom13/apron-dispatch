// Files and packets from outside the program, damaged at random: the readers must return an error or
// what is left, and never crash, hang or read outside their data. The CI runs this with the address and
// undefined-behaviour sanitizers. The seed is fixed, so a failure can be repeated.
#include "GribSample.h"
#include "SimBriefSample.h"
#include "domain/RouteFinder.h"
#include "domain/Debrief.h"
#include "domain/RunwayPlanning.h"
#include "domain/Taf.h"
#include "domain/WeatherWords.h"
#include "domain/OpeningHours.h"
#include "services/AircraftTypeFile.h"
#include "services/GribDecoder.h"
#include "services/JsonDataStore.h"
#include "services/LnmPlanParser.h"
#include "services/PassengerList.h"
#include "services/SimBriefImport.h"
#include "services/TrackFile.h"
#include "services/RunwayDatabase.h"
#include "services/WeatherService.h"
#include "services/XPlaneClient.h"
#include "services/XPlaneWeatherReader.h"

#include <QTimeZone>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>

using namespace apron;

namespace {

QByteArray fileBytes(const QString& name) {
    QFile f(QStringLiteral(APRON_SOURCE_DIR) + "/" + name);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// One to eight changes: other bytes, cut or repeated pieces, huge numbers, a truncated end.
QByteArray damaged(QByteArray d, QRandomGenerator& random) {
    static const QList<QByteArray> tokens = {"-1", "99999999999999", "1e308", "nan", "\"", "<", ">", "[[", "null", ",,,", "\n", "////", "{}"};
    for (int n = random.bounded(1, 9); n > 0 && !d.isEmpty(); --n) {
        const qsizetype at = random.bounded(d.size());
        const qsizetype length = std::min<qsizetype>(random.bounded(1, 64), d.size() - at);
        switch (random.bounded(6)) {
            case 0: d[at] = static_cast<char>(random.bounded(256)); break;
            case 1: d.remove(at, length); break;
            case 2: d.insert(at, d.mid(at, length)); break;
            case 3: d.insert(at, tokens[random.bounded(tokens.size())]); break;
            case 4: d.replace(at, length, QByteArray(length, random.bounded(2) ? '\xFF' : '\0')); break;
            case 5: if (random.bounded(4) == 0) d.truncate(at); break;
        }
    }
    return d;
}

const QByteArray kPlan = R"(<?xml version="1.0" encoding="UTF-8"?>
<LittleNavmap><Flightplan><Header><CruisingAlt>37000</CruisingAlt><CreationDate>2026-12-15T10:00:00+01:00</CreationDate></Header>
<Departure><Pos Lon="2.441" Lat="48.969" Alt="218"/><Start>07</Start></Departure>
<Waypoints><Waypoint><Name>Le Bourget</Name><Ident>LFPB</Ident><Type>AIRPORT</Type><Pos Lon="2.441" Lat="48.969" Alt="218"/></Waypoint>
<Waypoint><Ident>LATAM</Ident><Type>WAYPOINT</Type><Airway>UM129</Airway><Pos Lon="4.1" Lat="46.5" Alt="37000"/></Waypoint>
<Waypoint><Name>Nice</Name><Ident>LFMN</Ident><Type>AIRPORT</Type><Pos Lon="7.215" Lat="43.665" Alt="12"/></Waypoint></Waypoints>
</Flightplan></LittleNavmap>)";

const QByteArray kCsv =
    "\"id\",\"airport_ref\",\"airport_ident\",\"length_ft\",\"width_ft\",\"surface\",\"lighted\",\"closed\","
    "\"le_ident\",\"le_latitude_deg\",\"le_longitude_deg\",\"le_elevation_ft\",\"le_heading_degT\",\"le_displaced_threshold_ft\","
    "\"he_ident\",\"he_latitude_deg\",\"he_longitude_deg\",\"he_elevation_ft\",\"he_heading_degT\",\"he_displaced_threshold_ft\"\n"
    "235906,4183,\"LFPB\",9843,148,\"PEM\",1,0,\"07\",48.963799,2.42029,148,69,985,\"25\",48.973999,2.45825,186,249,2953\n"
    "235907,4183,\"LFPB\",6060,197,\"ASP, \"\"grooved\"\"\",1,0,\"09\",48.96,2.42,148,86,,\"27\",48.97,2.45,186,266,\n";

const QByteArray kMetars =
    "2026/12/15 18:30\nLFPB 151830Z AUTO 24012G25KT 210V270 9999 -SHRA BKN014CB OVC030 08/06 Q1004 TEMPO 3000\n"
    "KTEB 151851Z 00000KT 1 1/2SM BR R06/2600V4000FT VV002 M01/M02 A2992 RMK AO2 SLP132\nUUEE 151830Z 35005MPS CAVOK M12/M15 Q1030 NOSIG\n";

const QByteArray kMetarJson =
    R"([{"icaoId":"LFPB","reportTime":"2026-12-15T18:30:00Z","obsTime":1797359400,"temp":8,"dewp":6,"wdir":240,"wspd":12,"wgst":25,
"visib":"6+","altim":1004,"rawOb":"LFPB 151830Z 24012G25KT 9999 BKN014 08/06 Q1004","clouds":[{"cover":"BKN","base":1400}],"fltCat":"MVFR"}])";
const QByteArray kTafJson = R"([{"icaoId":"LFPB","issueTime":"2026-12-15T17:00:00Z","rawTAF":"TAF LFPB 151700Z 1518/1624 24012KT 9999 BKN014"}])";

using Reader = std::function<void(const QByteArray&)>;

} // namespace

Q_DECLARE_METATYPE(Reader)

class FuzzTest : public QObject {
    Q_OBJECT
private slots:
    void damagedInputNeverCrashes_data() {
        QTest::addColumn<QByteArray>("sample");
        QTest::addColumn<Reader>("read");
        QTest::addColumn<int>("rounds");
        const auto row = [](const char* name, const QByteArray& sample, int rounds, const Reader& read) {
            QTest::newRow(name) << sample << read << rounds;
        };
        row("flight plan", kPlan, 3000, [](const QByteArray& d) { QString e; parseLnmPlanXml(d, "x.lnmpln", &e); });
        row("SimBrief plan", simBriefSample(), 5000, [](const QByteArray& d) { QString e; parseSimBriefPlan(d, &e); });
        row("flown track", "{\"format\":\"apron-track\",\"version\":1,\"points\":[[1000,50.1,4.2,1200,140,270,12,0.1],[1010,50.2,4.3,1500,150,270,12,0,900]],"
            "\"flight\":{\"rateFpm\":210,\"contacts\":2,\"takeoff\":{\"utc\":1000,\"simSec\":300},\"landing\":{\"utc\":1010,\"simSec\":310}}}", 5000,
            [](const QByteArray& d) {
                stateOnTrack(parseTrack(d), 1005);
                Mission m;
                m.postFlight.recorded = true;
                debriefText(buildDebrief(m, {}, nullptr, nullptr, parseTrack(d), parseFlightLog(d)));
            });
        row("passenger list", "Name;Role;Baggage\n\"A; B\";VIP;12,5\nC;Guest;3\n", 5000, [](const QByteArray& d) { QString e; parsePassengerCsv(d, &e); });
        row("runways", kCsv, 5000, [](const QByteArray& d) { QString e; parseOurAirportsRunways(d, {"LFPB"}, &e); });
        row("METAR file", kMetars, 5000, [](const QByteArray& d) {
            const auto stations = parseXPlaneMetarFile(d, {});
            for (const StationWeather& s : stations) surfaceFromMetar(s.metarRaw);
        });
        row("METAR service", kMetarJson, 5000, [](const QByteArray& d) { QString e; parseMetarJson(d, &e); });
        row("TAF service", kTafJson, 3000, [](const QByteArray& d) { QString e; parseTafJson(d, &e); });
        row("NOTAMs", "(A1234/26 NOTAMN\nQ) LFFF/QMRLC/IV\nA) LFPB LFPG B) 2612200600 C) 2612251800 D) DLY 2200-0500\nE) RWY 07/25 AND 03/21 CLSD DUE TO WIP)\n\n"
                      "!LAX 12/045 LAX RWY 07L/25R CLSD 2612010600-2612252359\n",
            3000, [](const QByteArray& d) {
                for (const NoticeOf& n : parseNotams(QString::fromLatin1(d))) {
                    closedBy(n.notice.text);
                    isInEffect(n.notice, QDateTime::currentDateTimeUtc());
                }
            });
        row("TAF", "TAF LFPB 151700Z 1518/1624 24012G25KT 9999 BKN014 PROB40 TEMPO 1520/1524 1 1/2SM +TSRA VV002 FM161000 VRB03MPS CAVOK BECMG 1612/1614 NSW",
            20000, [](const QByteArray& d) {
                const QDateTime ref(QDate(2026, 12, 15), QTime(17, 0), QTimeZone::utc());
                const Taf taf = parseTaf(QString::fromLatin1(d), ref);
                for (int h = 0; h < 40; h += 5) {
                    if (const auto o = tafAt(taf, ref.addSecs(h * 3600))) tafOutlookText(*o);
                }
                weatherInWords(QString::fromLatin1(d));
            });
        row("opening hours", "Mon-Fri 07:00-20:00, Sat 09:00-12:00 SR-SS; Sun H24", 20000, [](const QByteArray& d) {
            Airport a;
            a.timeZone = "Europe/Paris";
            a.openingHours = QString::fromLatin1(d);
            openState(a, QDateTime(QDate(2026, 3, 28), QTime(22, 0), QTimeZone::utc()));
        });
        const QByteArray grib = gribMessage(6, 3, 9, {0, 0, 0, 0, 10, 25, 100, 60, 5, 5, 5, 5}) + gribMessage(6, 4, 9, QList<qint64>(12, 7));
        QCOMPARE(decodeGribFile(grib).size(), 2);
        row("GRIB", grib, 30000, [](const QByteArray& d) { decodeGribFile(d); });
        const QByteArray nav = " 44.2 7.2 OUTA ENRT LF 1\n 44.8 7.4 MIDA ENRT LF 1\n 3 45.9 6.5 3000 11570 130 1.0 VRA ENRT LS X\n"
                               "OUTA LF 11 MIDA LF 11 N 2 195 460 UM1-UN5\nMIDA LF 11 VRA LS 3 F 2 195 460 UM1\nSID:010,5,OUT1A,RW04B,OUTA,LF,E,A,E;\n";
        row("navigation data", nav, 3000, [](const QByteArray& d) {
            RouteRequest r;
            r.departure.latitude = 43.6;
            r.departure.longitude = 7.2;
            r.arrival.latitude = 46.2;
            r.arrival.longitude = 6.1;
            r.departures = departuresOf(d, "04L");
            const NavData data(d, d, d);
            findRoute(data, r);
            readRoute(data, r, QString::fromLatin1(d.left(200)));
        });
        row("simulator values", buildRrefRequestPacket(5, 1, "sim/a").replace(0, 5, "RREF,"), 5000, [](const QByteArray& d) {
            QList<QPair<qint32, float>> values;
            parseRrefPacket(d, values);
        });
        row("simulator radar", "RADR,\1\0\0\0" + QByteArray(52, '\x21'), 5000, [](const QByteArray& d) {
            QList<XPlaneRadarCell> cells;
            parseRadrPacket(d, cells);
        });
        row("simulator beacon", QByteArray("BECN\0\1\2\1\0\0\0\x60\xEA\1\0\1\0\0\0\x68\xBF" "desktop\0", 29), 5000,
            [](const QByteArray& d) { parseBecnPacket(d, "127.0.0.1"); });
    }

    void damagedInputNeverCrashes() {
        QFETCH(QByteArray, sample);
        QFETCH(Reader, read);
        QFETCH(int, rounds);
        QVERIFY(!sample.isEmpty());
        QRandomGenerator random(20261215);
        read(sample);
        read({});
        for (int i = 0; i < rounds; ++i) read(damaged(sample, random));
    }

    void damagedAircraftFileNamesAnError() {
        const QByteArray good = fileBytes("aircraft-types/example-light-jet.json");
        QVERIFY(readAircraftType(good));
        QRandomGenerator random(7);
        for (int i = 0; i < 60; ++i) {
            QString error;
            if (!readAircraftType(damaged(good, random), &error)) QVERIFY(!error.isEmpty());
        }
    }

    // A damaged data file must never be overwritten with an empty one without keeping a copy.
    void damagedDataFileIsKept() {
        QTemporaryDir dir;
        const QString path = dir.filePath("data.json");
        { JsonDataStore store(path); QVERIFY(QFile::exists(path)); }
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray good = f.readAll();
        f.close();
        QRandomGenerator random(11);
        for (int i = 0; i < 25; ++i) {
            const QByteArray bad = damaged(good, random);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(bad);
            f.close();
            { JsonDataStore store(path); }
            bool kept = false;
            for (const QFileInfo& info : QDir(dir.path()).entryInfoList(QDir::Files)) {
                QFile copy(info.filePath());
                if (copy.open(QIODevice::ReadOnly) && copy.readAll() == bad) kept = true;
            }
            QVERIFY2(kept, "the damaged file is gone");
            for (const QFileInfo& info : QDir(dir.path()).entryInfoList(QDir::Files)) QFile::remove(info.filePath());
        }
    }
};

QTEST_GUILESS_MAIN(FuzzTest)
#include "tst_fuzz.moc"
