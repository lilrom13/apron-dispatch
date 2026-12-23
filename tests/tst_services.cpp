// Unit tests for the services layer: OurAirports runway CSV, aviationweather.gov JSON,
// and the JSON data store (corruption handling, migration, round trip of new fields).
#include "GribSample.h"
#include "domain/AviationCalc.h"
#include "services/JsonDataStore.h"
#include "services/LocalHttpServer.h"
#include "services/LogFile.h"
#include "services/OsmTileProvider.h"
#include "domain/AirportRadio.h"
#include "domain/RouteFinder.h"
#include "services/FmsPlanWriter.h"
#include "services/PluginInstaller.h"
#include "services/RunwayDatabase.h"
#include "services/SimFlightStarter.h"
#include "services/TrackExport.h"
#include "services/TrackFile.h"
#include "services/UpdateChecker.h"
#include "services/WeatherService.h"
#include "services/XPlaneAirportParser.h"
#include "services/XPlaneClient.h"
#include "services/GribDecoder.h"
#include "services/XPlaneForecastReader.h"
#include "services/XPlaneWeatherReader.h"

#include <QNetworkDatagram>
#include <QNetworkReply>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>
#include <QXmlStreamReader>
#include <QTimeZone>
#include <QtTest>

#include "SimBriefSample.h"
#include "services/PassengerList.h"
#include "services/RunningCopy.h"
#include "services/SimBriefImport.h"

using namespace apron;

namespace {

const QByteArray kRunwaysCsv =
    "\"id\",\"airport_ref\",\"airport_ident\",\"length_ft\",\"width_ft\",\"surface\",\"lighted\",\"closed\","
    "\"le_ident\",\"le_latitude_deg\",\"le_longitude_deg\",\"le_elevation_ft\",\"le_heading_degT\",\"le_displaced_threshold_ft\","
    "\"he_ident\",\"he_latitude_deg\",\"he_longitude_deg\",\"he_elevation_ft\",\"he_heading_degT\",\"he_displaced_threshold_ft\"\n"
    "235905,4183,\"LFPB\",7858,148,\"ASP\",1,0,\"03\",48.9487,2.42686,147,26,878,\"21\",48.968264,2.440606,173,206,\n"
    "235906,4183,\"LFPB\",9843,148,\"PEM\",1,0,\"07\",48.963799,2.42029,148,69,985,\"25\",48.973999,2.45825,186,249,2953\n"
    "239128,4507,\"LSZS\",5905,130,\"ASP\",1,0,\"03\",46.527025,9.878102,5600,,,\"21\",46.541489,9.889842,5574,,360\n"
    "269408,6523,\"00A\",80,80,\"ASPH-G\",1,0,\"H1\",,,,,,,,,,,\n"
    "999999,1,\"ZZZZ\",0,0,\"\",0,0,\"09\",,,,,,\"27\",,,,,\n";

QByteArray metarJson() {
    QJsonArray arr;
    QJsonObject older;
    older["icaoId"] = "LFPB";
    older["obsTime"] = 1765790000;
    older["temp"] = 2;
    older["rawOb"] = "LFPB OLDER";
    arr.append(older);

    QJsonObject lfpb;
    lfpb["icaoId"] = "LFPB";
    lfpb["obsTime"] = 1765792800;
    lfpb["temp"] = 4;
    lfpb["dewp"] = 1;
    lfpb["wdir"] = 250;
    lfpb["wspd"] = 12;
    lfpb["wgst"] = 22;
    lfpb["visib"] = "6+";
    lfpb["altim"] = 1008;
    lfpb["fltCat"] = "MVFR";
    lfpb["rawOb"] = "LFPB 151030Z 25012G22KT 9999 BKN025 04/01 Q1008";
    QJsonArray clouds;
    QJsonObject bkn;
    bkn["cover"] = "BKN";
    bkn["base"] = 2500;
    clouds.append(bkn);
    lfpb["clouds"] = clouds;
    arr.append(lfpb);

    QJsonObject vrb;
    vrb["icaoId"] = "LSZS";
    vrb["obsTime"] = 1765792800;
    vrb["wdir"] = "VRB";
    vrb["wspd"] = 3;
    vrb["altim"] = 29.92; // inHg
    vrb["rawOb"] = "LSZS 151020Z VRB03KT CAVOK M05/M12 Q1013";
    arr.append(vrb);
    return QJsonDocument(arr).toJson();
}

QByteArray tafJson() {
    QJsonArray arr;
    QJsonObject t;
    t["icaoId"] = "LFPB";
    t["rawTAF"] = "TAF LFPB 151100Z 1512/1612 24010KT 9999 SCT030";
    t["issueTime"] = "2026-12-15T11:00:00Z";
    arr.append(t);
    return QJsonDocument(arr).toJson();
}

QByteArray readAll(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeAll(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return f.write(bytes) == bytes.size();
}

} // namespace

class ServicesTest : public QObject {
    Q_OBJECT

private slots:
    // ---- OurAirports runways ---------------------------------------------------------------
    void csvSplitHandlesQuotes() {
        QCOMPARE(splitCsvLine("a,\"b,c\",\"d\"\"e\",,f"), (QStringList{"a", "b,c", "d\"e", "", "f"}));
    }

    void parsesRunwaysForRequestedAirports() {
        QString err;
        const auto all = parseOurAirportsRunways(kRunwaysCsv, {"LFPB", "LSZS", "ZZZZ"}, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(all.value("LFPB").size(), 2);
        QVERIFY(!all.contains("00A"));            // not requested
        QVERIFY(all.value("ZZZZ").isEmpty());     // zero length skipped

        const Runway r07 = all.value("LFPB").at(1);
        QCOMPARE(r07.leIdent, QString("07"));
        QCOMPARE(r07.lengthFt, 9843);
        QCOMPARE(r07.surface, QString("PEM"));
        QCOMPARE(r07.heDisplacedThresholdFt, 2953);
        QCOMPARE(qRound(r07.heHeadingTrue), 249);

        // Missing headings are derived from the threshold coordinates.
        const Runway lszs = all.value("LSZS").at(0);
        QVERIFY(lszs.leHeadingTrue > 20 && lszs.leHeadingTrue < 35);
        QVERIFY(lszs.heHeadingTrue > 200 && lszs.heHeadingTrue < 215);
    }

    void rejectsCsvWithoutRunwayColumns() {
        QString err;
        const auto res = parseOurAirportsRunways("name,city\nfoo,bar\n", {}, &err);
        QVERIFY(res.isEmpty());
        QVERIFY(!err.isEmpty());
    }

    // ---- Weather ------------------------------------------------------------------------------
    void parsesMetarJson() {
        QString err;
        const QList<StationWeather> wx = parseMetarJson(metarJson(), &err);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(wx.size(), 2);
        const StationWeather* lfpb = nullptr;
        const StationWeather* lszs = nullptr;
        for (const auto& w : wx) {
            if (w.icao == "LFPB") lfpb = &w;
            if (w.icao == "LSZS") lszs = &w;
        }
        QVERIFY(lfpb && lszs);
        QCOMPARE(lfpb->tempC, std::optional<double>(4.0)); // newest observation kept
        QCOMPARE(lfpb->windDirDegTrue, std::optional<int>(250));
        QCOMPARE(lfpb->windGustKts, std::optional<int>(22));
        QCOMPARE(lfpb->ceilingFt, std::optional<int>(2500));
        QCOMPARE(lfpb->flightCategory, QString("MVFR"));
        QVERIFY(lszs->windVariable);
        QVERIFY(!lszs->windDirDegTrue.has_value());
        QVERIFY(lszs->qnhHpa.has_value());
        QVERIFY(qAbs(*lszs->qnhHpa - 1013.2) < 0.5); // inHg converted
        QCOMPARE(formatWind(*lfpb), QString("250/12G22KT"));
    }

    void buildsBriefingInRequestOrder() {
        const auto metars = parseMetarJson(metarJson());
        const auto tafs = parseTafJson(tafJson());
        QCOMPARE(tafs.value("LFPB").left(8), QString("TAF LFPB"));
        const WeatherBriefing b = buildWeatherBriefing({"LSZS", "LFPB", "EDDP"}, metars, tafs,
                                                       QDateTime(QDate(2026, 12, 15), QTime(11, 0), QTimeZone::utc()));
        QCOMPARE(b.stations.size(), 3);
        QCOMPARE(b.stations[0].icao, QString("LSZS"));
        QVERIFY(b.find("LFPB") && !b.find("LFPB")->tafRaw.isEmpty());
        QVERIFY(b.find("EDDP") && b.find("EDDP")->metarRaw.isEmpty());
    }

    void derivesFlightCategory() {
        QCOMPARE(deriveFlightCategory(400, 3.0), QString("LIFR"));
        QCOMPARE(deriveFlightCategory(800, 5.0), QString("IFR"));
        QCOMPARE(deriveFlightCategory(2000, 10.0), QString("MVFR"));
        QCOMPARE(deriveFlightCategory(std::nullopt, 10.0), QString("VFR"));
        QCOMPARE(deriveFlightCategory(400, std::nullopt), QString("LIFR"));
        QCOMPARE(deriveFlightCategory(std::nullopt, std::nullopt), QString());
    }

    void rejectsMalformedWeatherJson() {
        QString err;
        QVERIFY(parseMetarJson("{not json", &err).isEmpty());
        QVERIFY(!err.isEmpty());
    }

    // ---- JSON data store ----------------------------------------------------------------------
    void newFileIsSeededAtCurrentSchema() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        JsonDataStore store(path);
        QVERIFY(QFile::exists(path));
        QCOMPARE(store.data().schemaVersion, AppData::kCurrentSchemaVersion);
        QVERIFY(!store.isReadOnly());
        QVERIFY(store.loadWarning().isEmpty());
    }

    void corruptFileIsQuarantinedNotOverwritten() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        const QByteArray garbage = "{ \"missions\": [ this is not json";
        QVERIFY(writeAll(path, garbage));

        JsonDataStore store(path);
        QVERIFY(!store.loadWarning().isEmpty());
        const QStringList copies = QDir(tmp.path()).entryList({"data.corrupt-*.json"}, QDir::Files);
        QCOMPARE(copies.size(), 1);
        QCOMPARE(readAll(tmp.filePath(copies.first())), garbage);
    }

    void corruptFileRecoversFromDailyBackup() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        {
            JsonDataStore first(path);
            DispatchSettings settings = first.data().settings;
            settings.airlineName = "Nova Air";
            settings.airlineCode = "NVA";
            QVERIFY(first.saveSettings("CAPT-BACKUP", settings).ok);
            QVERIFY(first.saveCrew({{"Capt. A. Pilot", "Captain", "ATPL-77", "", "", "LFPB", "SB1", "Type rated C25A"}}).ok);
        }
        {
            JsonDataStore second(path); // successful load writes today's daily backup
            QCOMPARE(second.data().defaultCaptain, QString("CAPT-BACKUP"));
            QCOMPARE(second.data().settings.airlineName, QString("Nova Air"));
            QCOMPARE(second.data().settings.airlineCode, QString("NVA"));
            QCOMPARE(second.data().crew.size(), 1);
            QCOMPARE(second.data().crew[0].notes, QString("Type rated C25A"));
        }
        QVERIFY(writeAll(path, "garbage"));
        JsonDataStore recovered(path);
        QCOMPARE(recovered.data().defaultCaptain, QString("CAPT-BACKUP"));
        QVERIFY(recovered.loadWarning().contains("backup"));
    }

    // Each copy writes the whole file, so a second one must not write at all.
    void secondCopyCannotOverwriteTheData() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        auto first = std::make_unique<JsonDataStore>(path);
        auto second = std::make_unique<JsonDataStore>(path);
        QVERIFY(!first->isReadOnly());
        Mission a = first->data().missions.first();
        a.title = "written by the first";
        QVERIFY(first->saveMission(a).ok);
        Mission b = second->data().missions.last();
        b.title = "written by the second";
        const StoreResult refused = second->saveMission(b);
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QVERIFY(f.readAll().contains("written by the first"));
        }
        QVERIFY(!refused.ok);
        QVERIFY(second->isReadOnly());
        QVERIFY(second->loadWarning().contains("already open"));
        QString error;
        QVERIFY(!second->importBackupJson(path, &error));
        second.reset(); // closing the second copy must not free the file
        QVERIFY(JsonDataStore(path).isReadOnly());
        first.reset();
        JsonDataStore later(path);
        QVERIFY(!later.isReadOnly() && later.loadWarning().isEmpty());
        QCOMPARE(later.data().missions.first().title, QString("written by the first"));
    }

    void damagedFileIsLeftAloneByASecondCopy() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        JsonDataStore first(path);
        QVERIFY(writeAll(path, "garbage"));
        JsonDataStore second(path);
        QVERIFY(second.isReadOnly());
        QCOMPARE(readAll(path), QByteArray("garbage"));
        QVERIFY(QDir(tmp.path()).entryList({"data.corrupt-*.json"}, QDir::Files).isEmpty());
    }

    void damagedLiveRecordingIsIgnored() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("live-flight.json");
        QVERIFY(!loadLiveRecording(path)); // no file
        LiveRecording r;
        r.savedUtc = QDateTime::fromString("2026-12-20T10:00:00Z", Qt::ISODate);
        r.milestones.missionId = "msn-1";
        r.milestones.airborneSeen = true;
        r.milestones.offBlockUtc = "2026-12-20T09:00";
        r.milestones.takeoffUtc = "2026-12-20T09:10";
        r.milestones.fuelOutLbs = 4200;
        r.track = {{45.0, 5.0, 1000.0, 120.0, 270.0, 10.0, 0.0, 1792227000}};
        r.log.takeoff.epochSec = 1792227000;
        r.log.takeoff.fuelLbs = 4100;
        r.log.maxBumpG = 0.25;
        QVERIFY(saveLiveRecording(path, r));
        const auto back = loadLiveRecording(path);
        QVERIFY(back && back->milestones == r.milestones && back->log == r.log);
        QCOMPARE(back->savedUtc, r.savedUtc);
        QCOMPARE(back->track.size(), 1);
        const QByteArray good = readAll(path);
        QVERIFY(writeAll(path, good.left(good.size() / 2)));
        QVERIFY(!loadLiveRecording(path));
        QVERIFY(writeAll(path, QByteArray(good).replace("2026-12-20T09:10", "yesterday")));
        QVERIFY(loadLiveRecording(path)->milestones.takeoffUtc.isEmpty());
    }

    void newerSchemaOpensReadOnly() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        QJsonObject root = JsonDataStore::serialize(JsonDataStore::createSeedData());
        root["schemaVersion"] = AppData::kCurrentSchemaVersion + 1;
        const QByteArray bytes = QJsonDocument(root).toJson();
        QVERIFY(writeAll(path, bytes));

        JsonDataStore store(path);
        QVERIFY(store.isReadOnly());
        Mission m = store.data().missions.first();
        m.title = "changed";
        QVERIFY(!store.saveMission(m).ok);
        QCOMPARE(readAll(path), bytes); // untouched
    }

    void migratesVersion1Files() {
        AppData seed = JsonDataStore::createSeedData();
        for (auto& m : seed.missions) m.signedFingerprint.clear();
        QJsonObject root = JsonDataStore::serialize(seed);
        root["schemaVersion"] = 1;

        AppData loaded;
        QString err;
        QVERIFY2(JsonDataStore::deserialize(root, loaded, &err), qPrintable(err));
        QCOMPARE(loaded.schemaVersion, 2);
        for (const auto& m : loaded.missions) {
            if (isSignedStatus(m.status)) QCOMPARE(m.signedFingerprint, dispatchFingerprint(m));
        }
    }

    void roundTripsNewFields() {
        AppData data = JsonDataStore::createSeedData();
        data.settings.dispatcherName = "Dispatcher Test";
        data.settings.xplaneHost = "192.168.1.42";
        data.settings.xplaneUdpPort = 49005;
        data.settings.xplaneFolder = "D:/X-Plane 12";
        data.settings.webServerPort = 9001;
        data.settings.webServerCode = "012345";
        data.settings.webServerAutoStart = true;
        Airport& apt = data.airports.first();
        Runway rw;
        rw.leIdent = "07";
        rw.heIdent = "25";
        rw.lengthFt = 9843;
        rw.leHeadingTrue = 69;
        rw.heDisplacedThresholdFt = 2953;
        rw.leElevationFt = 148;
        apt.runways = {rw};

        Aircraft& ac = data.aircraft.first();
        ac.wb.stations = {LoadStation{"Row 1", "Pax", 150.5, 400, 2}};
        ac.wb.envelope = {CgLimitPoint{6000, 280.0, 300.0}};
        ac.limits.maxCrosswindKts = 18;
        ac.baseAirframeHours = 1234.5;
        ac.burnCorrectionPct = -4;
        MaintenanceItem mx;
        mx.id = "mx-1";
        mx.name = "Phase 1";
        mx.intervalHours = 300;
        mx.lastDoneDate = "2026-01-02";
        ac.maintenance = {mx};

        Mission& m = data.missions.first();
        m.departureRunway = "25";
        m.takeoffFlaps = "15";
        m.landingFlaps = "FULL";
        m.antiIce = true;
        m.passengers.first().weightKg = 61;
        m.weather.fetchedAtUtc = "2026-12-15T10:00Z";
        m.weather.source = "X-Plane real weather, 15 Dec 2026 09:45Z";
        StationWeather w;
        w.icao = "LFPB";
        w.windDirDegTrue = 250;
        w.windGustKts = 25;
        w.qnhHpa = 1008.0;
        m.weather.stations = {w};
        m.weather.route = {"2026-12-15T21:00Z", "A-B", {{35000, -19, -56}, {39000, 12, {}}},
                           {{RouteHazard::kStorm, 10, 40, 3000, 38000, 35.0, true}}};
        m.postFlight = PostFlightRecord{true, "2026-12-15T10:00", "", "", "2026-12-15T11:00", 2000, 1000, 2,
                                        "PIC", "SIC", "ok", "elsewhere"};

        AppData back;
        QString err;
        QVERIFY2(JsonDataStore::deserialize(JsonDataStore::serialize(data), back, &err), qPrintable(err));
        QCOMPARE(back.settings.dispatcherName, QString("Dispatcher Test"));
        QCOMPARE(back.settings.xplaneHost, QString("192.168.1.42"));
        QCOMPARE(back.settings.xplaneUdpPort, 49005);
        QCOMPARE(back.settings.xplaneFolder, QString("D:/X-Plane 12"));
        QCOMPARE(back.settings.webServerPort, 9001);
        QCOMPARE(back.settings.webServerCode, QString("012345"));
        QVERIFY(back.settings.webServerAutoStart);
        const Runway& rb = back.airports.first().runways.first();
        QCOMPARE(rb.heDisplacedThresholdFt, 2953);
        QCOMPARE(rb.leElevationFt, std::optional<int>(148));
        QCOMPARE(qRound(rb.leHeadingTrue), 69);
        QVERIFY(rb.heHeadingTrue < 0);
        const Aircraft& ab = back.aircraft.first();
        QCOMPARE(ab.wb.stations.first().armIn, 150.5);
        QCOMPARE(ab.wb.envelope.first().aftArmIn, 300.0);
        QCOMPARE(ab.limits.maxCrosswindKts, 18);
        QCOMPARE(ab.baseAirframeHours, 1234.5);
        QCOMPARE(ab.burnCorrectionPct, -4);
        QCOMPARE(ab.maintenance.first().lastDoneDate, QString("2026-01-02"));
        const Mission& mb = back.missions.first();
        QCOMPARE(mb.departureRunway, QString("25"));
        QCOMPARE(mb.takeoffFlaps, QString("15"));
        QCOMPARE(mb.landingFlaps, QString("FULL"));
        QVERIFY(mb.antiIce);
        QCOMPARE(mb.passengers.first().weightKg, 61.0);
        QCOMPARE(mb.weather.stations.first().windGustKts, std::optional<int>(25));
        QCOMPARE(mb.weather.source, data.missions.first().weather.source);
        QCOMPARE(mb.weather.route.routeKey, QString("A-B"));
        QCOMPARE(mb.weather.route.winds.size(), 2);
        QCOMPARE(mb.weather.route.winds.first().headwindKts, -19);
        QCOMPARE(mb.weather.route.winds.first().tempC, std::optional<int>(-56));
        QVERIFY(!mb.weather.route.winds.last().tempC);
        QCOMPARE(mb.weather.route.hazards.first().topFt, 38000);
        QVERIFY(mb.weather.route.hazards.first().severe);
        QCOMPARE(mb.postFlight.landings, 2);
        QCOMPARE(mb.postFlight.remarks, QString("ok"));
        QCOMPARE(mb.postFlight.landedAirportId, QString("elsewhere"));
        QVERIFY((mb.status) == (data.missions.first().status));
    }

    void restoreKeepsSafetyCopyOutsideDailyRotation() {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("data.json");
        JsonDataStore store(path);
        const QString exported = tmp.filePath("export.json");
        QString err;
        QVERIFY(store.exportBackupJson(exported, &err));
        QVERIFY2(store.importBackupJson(exported, &err), qPrintable(err));
        const QDir backups(store.backupDirectory());
        QCOMPARE(backups.entryList({"data-before-restore-*.json"}, QDir::Files).size(), 1);
    }

    // ---- X-Plane UDP telemetry / radar & X-Plane real-weather METAR reader ----------------------
    void xplaneUdpPacketsBuildAndParse() {
        const QByteArray rrefReq = buildRrefRequestPacket(5, 7, "sim/flightmodel/position/latitude");
        QCOMPARE(rrefReq.size(), 413);
        QCOMPARE(rrefReq.left(4), QByteArray("RREF"));

        const QByteArray radrReq = buildRadrRequestPacket(60);
        QCOMPARE(radrReq.size(), 15);
        QCOMPARE(radrReq.left(4), QByteArray("RADR"));
        QCOMPARE(QString::fromLatin1(radrReq.constData() + 5), QString("60"));

        // Build synthetic RREF response with 2 pairs: (1 -> 48.9694f), (2 -> 2.4414f)
        auto appendLeInt32 = [](QByteArray& b, qint32 v) {
            char buf[4];
            qToLittleEndian<qint32>(v, reinterpret_cast<uchar*>(buf));
            b.append(buf, 4);
        };
        auto appendLeFloat = [](QByteArray& b, float v) {
            quint32 raw = 0;
            std::memcpy(&raw, &v, 4);
            char buf[4];
            qToLittleEndian<quint32>(raw, reinterpret_cast<uchar*>(buf));
            b.append(buf, 4);
        };

        QByteArray rrefResp("RREF,", 5);
        appendLeInt32(rrefResp, 1);
        appendLeFloat(rrefResp, 48.9694f);
        appendLeInt32(rrefResp, 2);
        appendLeFloat(rrefResp, 2.4414f);

        QList<QPair<qint32, float>> vals;
        QVERIFY(parseRrefPacket(rrefResp, vals));
        QCOMPARE(vals.size(), 2);
        QCOMPARE(vals[0].first, 1);
        QVERIFY(qAbs(vals[0].second - 48.9694f) < 0.001f);

        // Build synthetic X-Plane 12 RADR response (5-byte header + 24 bytes: lon, lat, base_m, top_m, clouds, precip)
        QByteArray radrXp12("RADR\0", 5);
        appendLeFloat(radrXp12, 6.13f);    // lon
        appendLeFloat(radrXp12, 49.86f);   // lat
        appendLeFloat(radrXp12, 1200.0f);  // cloud base m
        appendLeFloat(radrXp12, 4500.0f);  // cloud top m
        appendLeFloat(radrXp12, 0.75f);    // cloud ratio
        appendLeFloat(radrXp12, 0.45f);    // precip ratio

        QList<XPlaneRadarCell> cells;
        QVERIFY(parseRadrPacket(radrXp12, cells, 1700000000));
        QCOMPARE(cells.size(), 1);
        QVERIFY(qAbs(cells[0].latitude - 49.86) < 0.01);
        QVERIFY(qAbs(cells[0].longitude - 6.13) < 0.01);
        QVERIFY(cells[0].cloudTopFt > 14000.0);
        QVERIFY(qAbs(cells[0].cloudRatio - 0.75) < 0.01);
        QVERIFY(qAbs(cells[0].precipRatio - 0.45) < 0.01);

        // Build synthetic X-Plane 11 13-byte RADR response
        QByteArray radrXp11("RADR\0", 5);
        appendLeFloat(radrXp11, 8.55f);
        appendLeFloat(radrXp11, 50.03f);
        radrXp11.append(static_cast<char>(80)); // 80% storm
        appendLeFloat(radrXp11, 9000.0f);
        QVERIFY(parseRadrPacket(radrXp11, cells, 1700000000));
        QCOMPARE(cells.size(), 1);
        QVERIFY(qAbs(cells[0].precipRatio - 0.80) < 0.01);

        // Build synthetic BECN packet
        QByteArray becn("BECN\0", 5);
        becn.append(char(1)).append(char(2)); // major/minor
        appendLeInt32(becn, 1);               // host id
        appendLeInt32(becn, 121400);          // XP 12.1.4
        appendLeInt32(becn, 1);               // role
        char portBuf[2];
        qToLittleEndian<quint16>(49010, reinterpret_cast<uchar*>(portBuf));
        becn.append(portBuf, 2);
        becn.append("SIM-PC\0", 7);
        const auto info = parseBecnPacket(becn, "192.168.1.88");
        QVERIFY(info.has_value());
        QCOMPARE(info->host, QString("192.168.1.88"));
        QCOMPARE(info->port, quint16(49010));
        QCOMPARE(info->xplaneVersion, 121400);
        QCOMPARE(info->computerName, QString("SIM-PC"));
    }

    void aSecondStartHandsItsFileOver() {
        QTemporaryDir dir;
        const QString data = dir.filePath("data.json");
        QVERIFY(!RunningCopy(data).handOver("x.lnmpln")); // nobody runs
        RunningCopy first(data);
        QVERIFY(first.listen());
        QStringList opened;
        connect(&first, &RunningCopy::opened, this, [&](const QString& file) { opened << file; });
        const auto second = [&](const QString& path, const QString& file) { // the other program, so not in this thread
            bool done = false;
            QThread* thread = QThread::create([&]() { done = RunningCopy(path).handOver(file); });
            thread->start();
            while (!thread->isFinished()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            thread->wait();
            delete thread;
            return done;
        };
        const QString file = QString::fromUtf8("/home/\xc3\xa9t\xc3\xa9/my plan.lnmpln");
        QVERIFY(second(data, file));
        QVERIFY(second(data, ""));
        QTRY_COMPARE(opened, QStringList({file, ""}));
        QVERIFY(!second(dir.filePath("other.json"), file)); // with data of its own it is a program of its own
    }

    void xplaneTellsWhichAircraftIsLoaded() {
        QUdpSocket sim;
        QVERIFY(sim.bind(QHostAddress::LocalHost, 0));
        XPlaneClient client;
        client.connectToSim("127.0.0.1", sim.localPort());
        QTRY_VERIFY(sim.hasPendingDatagrams());
        QHash<QByteArray, qint32> ids; // what the program asks for, with its own number
        QNetworkDatagram request;
        const auto read = [&]() {
            while (sim.hasPendingDatagrams()) {
                request = sim.receiveDatagram();
                const QByteArray d = request.data();
                if (d.startsWith("RREF")) ids.insert(QByteArray(d.constData() + 13), qFromLittleEndian<qint32>(d.constData() + 9));
            }
            return ids.contains("sim/aircraft/view/acf_ICAO[3]") && ids.contains("sim/flightmodel/position/longitude");
        };
        QTRY_VERIFY(read());
        QByteArray pkt("RREF,", 5);
        const auto add = [&](const QByteArray& path, float value) {
            char raw[8];
            quint32 bits = 0;
            std::memcpy(&bits, &value, 4);
            qToLittleEndian<qint32>(ids.value(path), raw);
            qToLittleEndian<quint32>(bits, raw + 4);
            pkt.append(raw, 8);
        };
        add("sim/flightmodel/position/latitude", 48.9f);
        add("sim/flightmodel/position/longitude", 2.4f);
        add("sim/aircraft/weight/acf_m_empty", 2450.0f);
        add("sim/aircraft/weight/acf_m_max", 3921.0f);
        const QByteArray type = "C510";
        for (int i = 0; i < 4; ++i) add("sim/aircraft/view/acf_ICAO[" + QByteArray::number(i) + "]", type[i]);
        sim.writeDatagram(pkt, request.senderAddress(), static_cast<quint16>(request.senderPort()));
        QTRY_COMPARE(client.aircraftState().simAircraft.type, QString("C510"));
        QCOMPARE(client.aircraftState().simAircraft.emptyLbs, 5401);
        QCOMPARE(client.aircraftState().simAircraft.maxLbs, 8644);
        client.disconnectFromSim();
    }

    void xplaneRadarKeepsEveryCellOfTheScan() {
        // Stand-in simulator on the loopback interface.
        QUdpSocket sim;
        QVERIFY(sim.bind(QHostAddress::LocalHost, 0));
        XPlaneClient client;
        client.connectToSim("127.0.0.1", sim.localPort());
        QTRY_VERIFY(sim.hasPendingDatagrams());
        const QNetworkDatagram request = sim.receiveDatagram();

        auto sendScan = [&](double lat0, double lon0, float clouds) { // 10 x 10 cells, 1 NM apart
            QByteArray pkt("RADR5", 5);
            auto add = [&pkt](float v) {
                quint32 raw = 0;
                std::memcpy(&raw, &v, 4);
                raw = qToLittleEndian(raw);
                pkt.append(reinterpret_cast<const char*>(&raw), 4);
            };
            for (int i = 0; i < 100; ++i) {
                add(static_cast<float>(lon0 + (i % 10) / 60.0 / 0.7314)); // cos(43 deg)
                add(static_cast<float>(lat0 + (i / 10) / 60.0));
                add(1000.0f);
                add(3000.0f);
                add(clouds);
                add(0.0f);
            }
            sim.writeDatagram(pkt, request.senderAddress(), static_cast<quint16>(request.senderPort()));
        };
        sendScan(43.0, 7.0, 0.8f);
        QTRY_COMPARE(client.radarCells().size(), 100);
        // The next scan is slightly shifted because the aircraft moved: clear sky replaces the clouds.
        sendScan(43.003, 7.004, 0.0f);
        QTRY_COMPARE(client.radarCells().size(), 0);
        client.disconnectFromSim();
    }

    void xplaneMetarReaderParsesRouteAndVicinityWeather() {
        QTemporaryDir xpDir;
        QVERIFY(QDir().mkpath(xpDir.filePath("Output/real weather")));
        const QByteArray sampleMetars =
            "2026/12/15 18:00\n"
            "LFPB 151800Z 25014G24KT 9999 BKN022 OVC040 06/03 Q1009 NOSIG\n"
            "2026/12/15 18:00\n"
            "ELLX 151750Z 24018KT 1200 +RA OVC004 03/03 Q1006\n"
            "2026/12/15 18:00\n"
            "EDDP 151750Z 27010KT CAVOK M01/M05 Q1014\n"
            "2026/12/15 17:51\n"
            "KJFK 151751Z 31016KT 1 1/2SM -SN OVC008 M02/M06 A2992 RMK AO2\n";
        QVERIFY(writeAll(xpDir.filePath("Output/real weather/METAR-2026-12-15-18.00.txt"), sampleMetars));

        const StationWeather kjfk = parseRawMetarLine("KJFK 151751Z 31016KT 1 1/2SM -SN OVC008 M02/M06 A2992 RMK AO2");
        QCOMPARE(kjfk.icao, QString("KJFK"));
        QCOMPARE(kjfk.flightCategory, QString("IFR"));
        QCOMPARE(kjfk.ceilingFt, std::optional<int>(800));
        QCOMPARE(kjfk.tempC, std::optional<double>(-2.0));
        QVERIFY(kjfk.qnhHpa.has_value() && qAbs(*kjfk.qnhHpa - 1013.2) < 0.6);

        const StationWeather fog = parseRawMetarLine("KSFO 151756Z 00000KT M1/4SM FG VV/// 10/10 A3001"); // M: less than
        QCOMPARE(fog.flightCategory, QString("LIFR"));
        QCOMPARE(fog.visibility, QString("<1/4"));
        QCOMPARE(formatWind(fog), QString("CALM"));
        const StationWeather blind = parseRawMetarLine("EGXX 151750Z AUTO /////KT //// // ////// 04/03 Q1011");
        QCOMPARE(blind.flightCategory, QString()); // nothing is known, so it is not VFR
        QCOMPARE(formatWind(blind), QString("N/A"));

        Airport lfpb; lfpb.id = "a1"; lfpb.icao = "LFPB"; lfpb.name = "Le Bourget"; lfpb.latitude = 48.9694; lfpb.longitude = 2.4414;
        Airport ellx; ellx.id = "a2"; ellx.icao = "ELLX"; ellx.name = "Luxembourg"; ellx.latitude = 49.6233; ellx.longitude = 6.2044;
        Airport eddp; eddp.id = "a3"; eddp.icao = "EDDP"; eddp.name = "Leipzig";    eddp.latitude = 51.4239; eddp.longitude = 12.2364;
        Airport kjfkApt; kjfkApt.id = "a4"; kjfkApt.icao = "KJFK"; kjfkApt.name = "JFK"; kjfkApt.latitude = 40.6413; kjfkApt.longitude = -73.7781;

        Mission m;
        m.departureAirportId = lfpb.id;
        m.arrivalAirportId = eddp.id;

        XPlaneAircraftState live;
        live.valid = true;
        live.latitude = 49.70;
        live.longitude = 6.25;

        XPlaneWeatherReader reader;
        const auto at = [](int year, int hour, int minute = 0) {
            return QDateTime(QDate(year, 12, 15), QTime(hour, minute), QTimeZone::utc());
        };
        const QList<Airport> airports = {lfpb, ellx, eddp, kjfkApt};
        const XPlaneRouteWeatherReport rep = reader.resolveRouteAndVicinityWeather(
            xpDir.path(), &m, airports, &live, true, at(2026, 18, 10));
        QCOMPARE(rep.sourceDescription, QString("X-Plane real weather, 15 Dec 2026 18:00Z"));

        QCOMPARE(rep.stations.size(), 3); // LFPB (DEP), ELLX (NEAR ACFT / CORRIDOR), EDDP (ARR); KJFK excluded!
        QCOMPARE(rep.stations[0].icao, QString("LFPB"));
        QCOMPARE(rep.stations[0].weather.flightCategory, QString("MVFR"));
        QCOMPARE(rep.stations[1].icao, QString("ELLX"));
        QCOMPARE(rep.stations[1].weather.flightCategory, QString("LIFR"));
        QCOMPARE(rep.stations[2].icao, QString("EDDP"));
        QCOMPARE(rep.stations[2].weather.flightCategory, QString("VFR"));

        // The simulator's clock decides, not which file was downloaded last
        const auto metarFile = [&](const QString& time, const QByteArray& metar) {
            return writeAll(xpDir.filePath("Output/real weather/metar-" + time + ".txt"), metar + " RMK A FILE OF SOME LENGTH\n");
        };
        QVERIFY(metarFile("2026-12-15-11.45", "LFPB 151130Z 09007KT 0800 FG OVC002 02/02 Q1030"));
        QVERIFY(metarFile("2026-12-15-12.15", "LFPB 151200Z 09008KT 0900 FG OVC002 02/02 Q1030"));
        QVERIFY(metarFile("2025-12-15-04.30", "LFPB 150430Z 18003KT CAVOK 08/01 Q1001"));
        const auto departure = [&](const QDateTime& when, bool connected = true) {
            return reader.resolveRouteAndVicinityWeather(xpDir.path(), &m, airports, &live, connected, when).stations[0];
        };
        QCOMPARE(departure(at(2026, 11, 50)).weather.windSpeedKts, 7);  // the last one before
        QCOMPARE(departure(at(2026, 11, 0)).weather.windSpeedKts, 7);   // none before: the first one after
        QCOMPARE(departure(at(2026, 13, 0)).weather.windSpeedKts, 8);
        const StationWeather lastYear = departure(at(2025, 5, 0)).weather;
        QCOMPARE(lastYear.windSpeedKts, 3);
        QCOMPARE(lastYear.observedUtc.left(16), QString("2025-12-15T04:30"));

        // No file for that time: the briefing's weather only while X-Plane is not connected
        StationWeather online;
        online.icao = "LFPB";
        online.metarRaw = "LFPB 150730Z 25012KT 9999 BKN035 06/02 Q1018";
        m.weather.stations = {online};
        QVERIFY(departure(at(2026, 6, 0)).weather.metarRaw.isEmpty());
        QCOMPARE(departure(at(2026, 6, 0), false).weather.metarRaw, online.metarRaw);

        // Preset weather: the same everywhere, with the wind near the ground and not the one in cruise
        live.weatherSource = 0;
        live.altitudeMslFt = 34000;
        live.windSpeedKts = 120;
        live.lowWindsKnown = true;
        for (int i = 0; i < 4; ++i) {
            live.lowWindAltitudeMslFt[i] = i * 2000.0;
            live.lowWindDirTrueDeg[i] = 200.0 + i;
            live.lowWindSpeedKts[i] = 10.0 + i;
        }
        live.cloudCoverageRatio[0] = 1.0;
        live.cloudBaseMslFt[0] = 3000.0;
        lfpb.elevationFt = 2200;
        const XPlaneRouteWeatherReport preset =
            reader.resolveRouteAndVicinityWeather(xpDir.path(), &m, {lfpb, ellx, eddp}, &live, true, at(2026, 18, 10));
        QVERIFY(preset.simulatorOwnWeather);
        QCOMPARE(preset.stations.first().weather.windSpeedKts, 11);
        QCOMPARE(preset.stations.first().weather.ceilingFt, std::optional<int>(800)); // above the ground
        QCOMPARE(preset.stations.last().weather.windSpeedKts, 10);
        QVERIFY(!preset.stations.first().weather.metarRaw.contains("25014"));

        // A report gives the day of the month only
        const auto observed = [](const QString& metar, const QDate& around) {
            return parseRawMetarLine(metar, QDateTime(around, QTime(0, 10), QTimeZone::utc())).observedUtc.left(10);
        };
        QCOMPARE(observed("LFPB 312350Z 18003KT", QDate(2026, 1, 1)), QString("2025-12-31"));
        QCOMPARE(observed("LFPB 312350Z 18003KT", QDate(2026, 3, 1)), QString("2026-01-31"));
        QCOMPARE(observed("LFPB 282350Z 18003KT", QDate(2026, 3, 1)), QString("2026-02-28"));
        QCOMPARE(observed("LFPB 010000Z 18003KT", QDate(2026, 3, 31)), QString("2026-03-01"));
    }

    void xplaneForecastReadsGribFiles() {
        const QDateTime valid(QDate(2026, 12, 15), QTime(21, 0), QTimeZone::utc());
        const QList<qint64> low = {0, 0, 0, 0, 10, 25, 100, 60, 5, 5, 5, 5};
        const QList<qint64> high(12, 50);

        QByteArray clouds = gribMessage(6, 3, 9, low) + gribMessage(6, 4, 9, QList<qint64>(12, 0)) + gribMessage(6, 5, 9, high);
        const QList<GribField> fields = decodeGribFile(clouds);
        QCOMPARE(fields.size(), 3);
        QCOMPARE(fields[0].parameter, 3);
        QCOMPARE(fields[0].validUtc, valid);
        for (int i = 0; i < 12; ++i) QCOMPARE(fields[0].grid.values[i], static_cast<float>(low[i]));

        // Damage never crashes or invents fields
        QCOMPARE(decodeGribFile(clouds.left(clouds.size() - 10)).size(), 2);
        QVERIFY(decodeGribFile("not a grib file, just some text").isEmpty());

        // Damaged: a second, much larger grid after the values
        QByteArray twoGrids = gribMessage(6, 3, 9, low);
        QByteArray grid = twoGrids.mid(16 + 21, 72);
        grid.replace(30, 8, QByteArray::fromHex("000005a0000002d1"));     // 1440 x 721 points
        grid.replace(63, 9, QByteArray::fromHex("0003d0900003d09040"));   // every 0.25 degrees, from south to north
        twoGrids.insert(twoGrids.size() - 4, grid);
        twoGrids.replace(14, 2, QByteArray::fromHex(QByteArray::number(twoGrids.size(), 16).rightJustified(4, '0')));
        QVERIFY(decodeGribFile(twoGrids).isEmpty());
        for (int i = 8; i < clouds.size(); ++i) {
            QByteArray broken = clouds;
            broken[i] = static_cast<char>(0xFF);
            decodeGribFile(broken);
        }

        QTemporaryDir xp;
        const QString wx = xp.path() + "/Output/real weather";
        QVERIFY(QDir().mkpath(wx));
        XPlaneForecastReader reader;
        QVERIFY(!reader.load(xp.path(), valid));
        QVERIFY(writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-ccov.grib", clouds));
        QVERIFY(writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-prcp.grib", gribMessage(1, 7, 9, QList<qint64>(12, 1))));
        const WeatherForecastPtr f = reader.load(xp.path(), valid.addSecs(-3600));
        QVERIFY(f);
        QCOMPARE(f->validUtc, valid);
        QCOMPARE(f->rainMmPerHour.values[0], 3600.0f); // kg/m2/s -> mm/h
        QCOMPARE(f->cloudMaxPct.values[4], 50.0f);
        QCOMPARE(f->cloudMaxPct.values[6], 100.0f);
        QCOMPARE(reader.load(xp.path(), valid), f);             // kept in memory
        QVERIFY(!reader.load(xp.path(), valid.addSecs(4 * 3600))); // too old to show

        // Map layers of the same forecast
        const auto field = [&](WeatherLayer layer, int level) { return reader.loadField(xp.path(), valid, layer, level); };
        QCOMPARE(field(WeatherLayer::CloudCover, 0)->values.values[6], 100.0f);
        QCOMPARE(field(WeatherLayer::CloudCover, 2)->values.values[6], 0.0f);
        QVERIFY(!field(WeatherLayer::CloudCover, 4));
        QVERIFY(!field(WeatherLayer::RainAndClouds, 0));
        QVERIFY(!field(WeatherLayer::CloudTops, 0)); // no file yet

        // Low cloud tops have a value at points 4 to 7 only; high cloud is everywhere, middle cloud nowhere (0 %)
        const QByteArray some("\x0F\x00", 2), all("\xFF\xF0", 2);
        QVERIFY(writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-calt.grib",
                         gribMessage(3, 0, 9, QList<qint64>(4, 30000), {213, 0, true, some}) +
                             gribMessage(3, 0, 9, QList<qint64>(12, 28000), {223, 0, true, all}) +
                             gribMessage(3, 0, 9, QList<qint64>(12, 22632), {233, 0, true, all})));
        const WeatherFieldPtr lowTops = field(WeatherLayer::CloudTops, 1);
        QVERIFY(lowTops);
        QVERIFY(std::isnan(lowTops->values.values[0]));
        QVERIFY(std::abs(lowTops->values.values[6] - 30065.0f) < 5.0f); // 300 hPa
        QVERIFY(std::isnan(field(WeatherLayer::CloudTops, 2)->values.values[6]));
        QVERIFY(std::abs(field(WeatherLayer::CloudTops, 0)->values.values[6] - 36089.0f) < 5.0f);
        QVERIFY(!field(WeatherLayer::CloudBase, 0)); // the file has tops only
        QCOMPARE(describeFieldValue(*lowTops, 90.0, 0.0), QString("no cloud"));

        // Wind from the north-west at 250 hPa, and nothing at the other levels
        QVERIFY(writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-wind-v2.grib",
                         gribMessage(2, 2, 9, QList<qint64>(12, 30), {100, 25000}) +
                             gribMessage(2, 3, 9, QList<qint64>(12, -30), {100, 25000})));
        const WeatherFieldPtr wind = field(WeatherLayer::Wind, 9);
        QVERIFY(wind);
        QCOMPARE(describeFieldValue(*wind, 10.0, 10.0), QString("315 deg / 82 kt"));
        QCOMPARE(field(WeatherLayer::Wind, 9), wind); // kept in memory
        QVERIFY(!field(WeatherLayer::Wind, 8));

        // Turbulence at FL340, packed as a 4 x 3 picture with the pixels 0 0 0 0 / 10 20 30 60 / 1 1 1 1
        const QByteArray picture = QByteArray::fromHex("ff4fff510029000000000004000000030000000000000000000000040000000300000000000000000001070101ff52000c00000001000004040001ff5c00044040ff90000a00000000001e0001ff93df806807909784e1c0063256bfa73babffd9");
        const QByteArray turbulence = gribMessage(19, 30, 9, QList<qint64>(12, 0), {100, 25000, false, {}, picture});
        QVERIFY(!field(WeatherLayer::Turbulence, 24));
        QVERIFY(writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-turb-v2.grib", turbulence));
        const WeatherFieldPtr edr = field(WeatherLayer::Turbulence, 24);
        QVERIFY(edr);
        QCOMPARE(edr->values.values[5], 0.20f);
        QCOMPARE(describeFieldValue(*edr, 0.0, 270.0), QString("severe, EDR 0.60"));
        QVERIFY(!field(WeatherLayer::Turbulence, 23));
        QCOMPARE(decodeGribFile(turbulence).size(), 1);
        for (int i = 8; i < turbulence.size(); ++i) { // damage never crashes
            for (const int bad : {0x00, 0x7F, 0xFF}) {
                QByteArray broken = turbulence;
                broken[i] = static_cast<char>(bad);
                decodeGribFile(broken);
            }
        }

        // Storm clouds: top, base and coverage in three files
        const auto storm = [&](const char* name, int category, int parameter, qint64 value) {
            return writeAll(wx + "/GRIB-2026-12-15-21.00-ZULU-" + name + "-v2.grib",
                            gribMessage(category, parameter, 9, QList<qint64>(4, -1) + QList<qint64>(8, value)));
        };
        QVERIFY(storm("cbtp", 3, 3, 10000) && storm("cbbs", 3, 3, 1000));
        QVERIFY(!field(WeatherLayer::Storms, 0)); // the third one is missing
        QVERIFY(storm("cbcv", 6, 25, 1));
        const WeatherFieldPtr storms = field(WeatherLayer::Storms, 0);
        QVERIFY(storms);
        QCOMPARE(describeFieldValue(*storms, 90.0, 0.0), QString("none"));
        QCOMPARE(describeFieldValue(*storms, 0.0, 0.0), QString("top 32,800 ft, base 3,300 ft, 100% of the area"));
    }

    void logFileKeepsMessagesAndStartsAnew() {
        QTemporaryDir dir;
        const QString path = dir.filePath("logs/app.log");
        logLine("before the start");
        QVERIFY(startLogFile(path));
        logLine("WEATHER UPDATED");
        qWarning("a Qt\nwarning");
        stopLogFile();
        logLine("after the end");
        const QString text = QString::fromUtf8(readAll(path));
        QCOMPARE(text.count('\n'), 2);
        QVERIFY(text.contains("INFO  WEATHER UPDATED") && text.contains("WARN  a Qt warning"));

        QVERIFY(writeAll(path, QByteArray(1024 * 1024 + 1, 'x')));
        QVERIFY(startLogFile(path));
        stopLogFile();
        QCOMPARE(QFileInfo(path).size(), 0);
        QCOMPARE(QFileInfo(path + ".old").size(), 1024 * 1024 + 1);
    }

    void weatherFetchesRunSideBySide() {
        QList<QPair<QString, LocalHttpServer::Reply>> asked;
        LocalHttpServer server([&asked](const HttpRequest& r, const LocalHttpServer::Reply& reply) {
            asked.append({r.path + ' ' + r.query.queryItemValue("ids"), reply});
        });
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        WeatherApiClient client(nullptr, QString("http://127.0.0.1:%1").arg(server.port()));
        QSignalSpy ready(&client, &WeatherApiClient::weatherReady);
        QSignalSpy failed(&client, &WeatherApiClient::weatherFailed);
        client.fetch("one", {"lfpb", "LFPB"});
        client.fetch("two", {"LFMN"});
        client.fetch("three", {"LSGG"});
        QTRY_COMPARE(asked.size(), 6);
        client.cancel("three");
        for (const auto& [what, reply] : asked) {
            const QString icao = what.section(' ', 1);
            HttpResponse r;
            r.body = what.startsWith("/metar")
                         ? QString(R"([{"icaoId":"%1","obsTime":1765000000,"rawOb":"%1 151200Z 24012KT"}])").arg(icao).toUtf8()
                         : QByteArray("[]");
            reply(r);
        }
        QTRY_COMPARE(ready.size(), 2);
        QTest::qWait(50);
        QCOMPARE(ready.size(), 2);
        QVERIFY(failed.isEmpty());
        for (const auto& args : ready) {
            const auto briefing = args[1].value<WeatherBriefing>();
            QCOMPARE(briefing.stations.size(), 1);
            QCOMPARE(briefing.stations.first().icao, args[0].toString() == "one" ? QString("LFPB") : QString("LFMN"));
            QVERIFY(!briefing.stations.first().metarRaw.isEmpty());
        }
        client.fetch("none", {" "});
        QCOMPARE(failed.size(), 1);
    }

    void httpServerAnswersGetOnly() {
        LocalHttpServer::Reply later;
        LocalHttpServer server([&later](const HttpRequest& r, const LocalHttpServer::Reply& reply) {
            if (r.path == "/later") { later = reply; return; }
            HttpResponse out;
            out.body = r.path.toUtf8() + '|' + r.query.queryItemValue("a").toUtf8();
            if (r.path == "/kept") out.etag = "v1";
            reply(out);
            reply(out); // a second answer is ignored
        });
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const auto exchange = [&server](QTcpSocket& s, const QByteArray& request, const QByteArray& until) {
            if (s.state() != QAbstractSocket::ConnectedState) s.connectToHost(QHostAddress::LocalHost, server.port());
            s.write(request);
            QByteArray got;
            [&]() { QTRY_VERIFY((got += s.readAll()).contains(until)); }();
            return got;
        };

        QTcpSocket keep;
        QVERIFY(exchange(keep, "GET /x%20y?a=1 HTTP/1.1\r\nHost: t\r\n\r\n", "/x y|1").startsWith("HTTP/1.1 200"));
        // Two requests at once on the same connection, one of them in pieces
        QCOMPARE(exchange(keep, "GET /one HTTP/1.1\r\n\r\nGET /tw", "/one|").count("HTTP/1.1 200"), 1);
        QVERIFY(exchange(keep, "o HTTP/1.1\r\n\r\n", "/two|").contains("keep-alive"));
        const QByteArray head = exchange(keep, "HEAD /abc HTTP/1.1\r\n\r\n", "\r\n\r\n");
        QVERIFY(head.contains("Content-Length: 5") && head.endsWith("\r\n\r\n"));

        // What the device has already is not sent again
        const QByteArray first = exchange(keep, "GET /kept HTTP/1.1\r\n\r\n", "/kept|");
        QVERIFY(first.startsWith("HTTP/1.1 200") && first.contains("ETag: \"v1\""));
        const QByteArray again = exchange(keep, "GET /kept HTTP/1.1\r\nIf-None-Match: \"v1\"\r\n\r\n", "\r\n\r\n");
        QVERIFY(again.startsWith("HTTP/1.1 304") && again.contains("Content-Length: 0"));
        QVERIFY(exchange(keep, "GET /kept HTTP/1.1\r\nIf-None-Match: \"v0\"\r\n\r\n", "/kept|").startsWith("HTTP/1.1 200"));

        // A website whose name points at this PC gets nothing
        QTcpSocket foreign, byAddress;
        QVERIFY(exchange(foreign, "GET /x HTTP/1.1\r\nHost: evil.example.com:8770\r\n\r\n", "\r\n\r\n").startsWith("HTTP/1.1 421"));
        QVERIFY(exchange(byAddress, "GET /x HTTP/1.1\r\nHost: 192.168.1.20:8770\r\n\r\n", "/x|").startsWith("HTTP/1.1 200"));
        for (const char* host : {"my-pc", "My-PC.local", "localhost", "10.0.0.5", "fe80::1"}) QVERIFY2(isLocalHostName(host), host);
        for (const char* host : {"example.com", "192.168.1.20.example.com", "local.example.com"}) QVERIFY2(!isLocalHostName(host), host);

        QTcpSocket post, junk, huge;
        QVERIFY(exchange(post, "POST / HTTP/1.1\r\nContent-Length: 3\r\n\r\nabc", "\r\n\r\n").startsWith("HTTP/1.1 405"));
        QVERIFY(exchange(junk, "hello\r\n\r\n", "\r\n\r\n").startsWith("HTTP/1.1 400"));
        QVERIFY(exchange(huge, "GET / HTTP/1.1\r\nX: " + QByteArray(20000, 'a'), "\r\n\r\n").startsWith("HTTP/1.1 431"));

        // An answer after the device has gone must not crash
        auto gone = std::make_unique<QTcpSocket>();
        gone->connectToHost(QHostAddress::LocalHost, server.port());
        gone->write("GET /later HTTP/1.1\r\n\r\n");
        QTRY_VERIFY(later);
        gone.reset();
        QTest::qWait(50);
        later(HttpResponse{});
        server.close();
        later(HttpResponse{});

        QVERIFY(isLocalNetworkAddress(QHostAddress("192.168.1.20")));
        QVERIFY(isLocalNetworkAddress(QHostAddress("::ffff:10.0.0.5")));
        QVERIFY(isLocalNetworkAddress(QHostAddress::LocalHost));
        QVERIFY(!isLocalNetworkAddress(QHostAddress("8.8.8.8")));
        QVERIFY(!isLocalNetworkAddress(QHostAddress("172.32.0.1")));
    }

    void osmMercatorAndDiskCacheRoundTrip() {
        // Paris Le Bourget (LFPB: 48.9694N, 2.4414E) at z=10 -> x=518, y=351
        QCOMPARE(mercator::lonToTileX(2.4414, 10), 518);
        QCOMPARE(mercator::latToTileY(48.9694, 10), 351);
        QCOMPARE(mercator::wrapTileX(-1, 4), 15);
        QCOMPARE(mercator::wrapTileX(17, 4), 1);

        // Continuous Web Mercator world pixel round-trip at fractional zoom
        const double px = mercator::lonToWorldPx(12.2364, 8.35);
        const double py = mercator::latToWorldPy(51.4239, 8.35);
        QVERIFY(qAbs(mercator::worldPxToLon(px, 8.35) - 12.2364) < 1e-6);
        QVERIFY(qAbs(mercator::worldPyToLat(py, 8.35) - 51.4239) < 1e-6);

        const double nmPx = mercator::nmPerPixelAtLat(49.0, 9.5);
        QVERIFY(qAbs(mercator::zoomForNmPerPixel(49.0, nmPx) - 9.5) < 1e-4);

        // Persistent disk cache round-trip & corrupt file rejection (offline mode)
        QTemporaryDir cacheTmp;
        OsmTileProvider provider(cacheTmp.path());
        provider.setNetworkEnabled(false);

        QCOMPARE(provider.cachedTileBytes(6, 32, 21), QByteArray());

        const QString tilePath = provider.tileCacheFilePath(6, 32, 21);
        QVERIFY(QDir().mkpath(QFileInfo(tilePath).absolutePath()));

        // Non-PNG bytes should be rejected
        QVERIFY(writeAll(tilePath, QByteArray(128, 'X')));
        QVERIFY(provider.cachedTileBytes(6, 32, 21).isEmpty());

        // Valid PNG signature + >= 64 bytes should be served from disk cache
        QByteArray fakePng("\x89PNG\r\n\x1a\n", 8);
        fakePng.append(QByteArray(80, '\0'));
        QVERIFY(writeAll(tilePath, fakePng));
        QCOMPARE(provider.cachedTileBytes(6, 32, 21), fakePng);
        QCOMPARE(provider.tileBytesOrRequest(6, 32, 21), fakePng);
    }

    // ---- SimBrief ---------------------------------------------------------------------------------
    void simBriefPlanIsRead() {
        QString err;
        const auto p = parseSimBriefPlan(simBriefSample(), &err);
        QVERIFY2(p, qPrintable(err));
        const ProposedRoute& r = p->plan.route;
        QCOMPARE(r.departureIdent, QString("LFMN"));
        QCOMPARE(r.departureRunway, QString("04L"));
        QCOMPARE(r.destinationRunway, QString("24"));
        QCOMPARE(r.alternateIdent, QString("EGHH"));
        QCOMPARE(r.cruisingAltFt, 36000);
        QCOMPARE(r.routeDistanceNm, 583);
        QCOMPARE(r.routeString, QString("LFMN OKRIX UM975 NATLI EGLF"));
        QCOMPARE(r.sid, QString("NIZ5A"));
        QCOMPARE(r.star, QString("GWC1F"));
        QStringList idents;
        for (const RouteWaypoint& w : r.waypoints) idents << w.ident;
        QCOMPARE(idents, QStringList({"LFMN", "NIZ", "OKRIX", "NATLI", "GWC", "EGLF"})); // no top of climb
        QCOMPARE(r.waypoints[3].airway, QString("UM975"));
        QCOMPARE(p->departureTimeUtc, QString("2026-12-20T09:00"));
        QCOMPARE(p->summary(), QString("SIMBRIEF TST42: ETE 1h 34m, TRIP 1102 LB, BLOCK 2205 LB, ZFW 6614 LB")); // kg in the plan
    }

    // The names of the fields are those of plans seen in the past
    void tracksGoToOtherPrograms() {
        TrackPoint a, b;
        a.latitude = 48.969402;
        a.longitude = 2.441;
        a.altitudeMslFt = 1000;
        a.epochSec = 1797670800; // 2026-12-19 09:00 UTC
        b.latitude = 43.66;
        b.longitude = -7.215;
        b.altitudeMslFt = 35000;
        b.epochSec = a.epochSec + 3600;
        const QByteArray gpx = trackAsGpx({a, b}, "VA <1>");
        QVERIFY2(gpx.contains("<trkpt lat=\"48.969402\" lon=\"2.441000\">") && gpx.contains("<ele>304.8</ele>"), gpx.constData());
        QVERIFY2(gpx.contains("<time>2026-12-19T09:00:00Z</time>") && gpx.contains("VA &lt;1&gt;"), gpx.constData());
        const QByteArray kml = trackAsKml({a, b}, "VA-1", "LFPB to LFMN");
        QVERIFY2(kml.contains("<coordinates>2.441000,48.969402,304.8 -7.215000,43.660000,10668.0</coordinates>"), kml.constData());
        for (const QByteArray& data : {gpx, kml, trackAsKml({}, "x", "")}) {
            QXmlStreamReader xml(data);
            while (!xml.atEnd()) xml.readNext();
            QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        }
        QTemporaryDir dir;
        const QString path = dir.filePath("t.KML");
        QVERIFY(exportTrack(path, {a, b}, "VA-1", "x"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly) && file.readAll().contains("<kml"));
        QString error;
        QVERIFY(!exportTrack(dir.filePath("no/such/t.gpx"), {a, b}, "VA-1", "x", &error) && !error.isEmpty());
    }

    void simBriefPlansBringTheirNotams() {
        const auto withNotam = [](const char* notam) { // with ' for ", easier to read
            return QByteArray(simBriefSample()).replace("{\"icao_code\":\"LFMN\"",
                                                        QByteArray("{'icao_code':'LFMN','notam':").append(notam).replace('\'', '"'));
        };
        const auto one = parseSimBriefPlan(withNotam("{'notam_id':'A1/26','date_effective':'2026-12-20T06:00:00Z','date_expire':'2026-12-25T18:00:00Z',"
                                                     "'notam_text':'RWY 04L/22R CLSD<br>DUE WIP','notam_raw':{}}"));
        QVERIFY(one);
        QCOMPARE(one->notices.size(), 1);
        const AirportNotice n = one->notices.first().notice;
        QVERIFY(one->notices.first().icao == "LFMN" && n.number == "A1/26" && n.closes == "04L/22R" && n.untilUtc == "2026-12-25T18:00");
        QCOMPARE(n.text, QString("RWY 04L/22R CLSD DUE WIP"));
        const auto raw = parseSimBriefPlan(withNotam("[{'notam_id':'A2/26','notam_text':'x','notam_raw':'A0002/26 NOTAMN\\nA) LFMN B) 2612200600 C) PERM\\nE) AD CLSD'},"
                                                     "{'notam_id':'A3/26'},7]"));
        QVERIFY(raw && raw->notices.size() == 1);
        QCOMPARE(raw->notices.first().notice.number, QString("A0002/26"));
        QCOMPARE(raw->notices.first().notice.closes, kClosesAirport);
        QVERIFY(parseSimBriefPlan(withNotam("{}"))->notices.isEmpty());
    }

    void simBriefOddAnswers() {
        QString err;
        QVERIFY(!parseSimBriefPlan("<html>", &err) && !err.isEmpty());
        QVERIFY(!parseSimBriefPlan(R"({"fetch":{"status":"Error: Unknown UserID"}})", &err));
        QCOMPARE(err, QString("SimBrief: Error: Unknown UserID"));
        QVERIFY(!parseSimBriefPlan(QByteArray(simBriefSample()).replace("51.275833", "951.2"), &err));
        // The other shapes of the same answer: numbers, no alternate, a list of alternates, a plain list of fixes.
        QVERIFY(!parseSimBriefPlan(QByteArray(simBriefSample()).replace("\"alternate\":{\"icao_code\":\"EGHH\"", "\"alternate\":{\"icao_code\":{}"))->plan.alternateAirport);
        const auto p = parseSimBriefPlan(QByteArray(simBriefSample()).replace("\"583\"", "0").replace("\"36000\",\"route\"", "36000,\"route\"")
                                             .replace("\"navlog\":{\"fix\":[", "\"navlog\":[").replace("\"238\"}]}", "\"238\"}]"));
        QVERIFY(p);
        QCOMPARE(p->plan.route.cruisingAltFt, 36000);
        QCOMPARE(p->plan.route.waypoints.size(), 6);
        QVERIFY(p->plan.route.routeDistanceNm > 540 && p->plan.route.routeDistanceNm < 620); // along the fixes
    }

    void aFlightIsStartedInXPlane() {
        // Answers like X-Plane 12.4: what it can do, and the start of a flight
        QByteArray answer = "{\"api\":{\"versions\":[\"v1\",\"v2\",\"v3\"]},\"x-plane\":{\"version\":\"12.4.0\"}}", status = "200 OK", asked;
        QTcpServer sim;
        connect(&sim, &QTcpServer::newConnection, &sim, [&]() {
            QTcpSocket* s = sim.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s]() {
                asked += s->readAll();
                if (asked.startsWith("POST") && !asked.endsWith("}")) return; // the body follows
                s->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(answer.size()) + "\r\nConnection: close\r\n\r\n" + answer);
                s->disconnectFromHost();
            });
        });
        QVERIFY(sim.listen(QHostAddress::LocalHost));
        SimFlightStarter starter(nullptr, sim.serverPort());
        QSignalSpy ready(&starter, &SimFlightStarter::ready), old(&starter, &SimFlightStarter::tooOld), none(&starter, &SimFlightStarter::notRunning),
            started(&starter, &SimFlightStarter::started), failed(&starter, &SimFlightStarter::failed);
        starter.look();
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready[0][0].toString(), QString("12.4.0"));
        QVERIFY(asked.startsWith("GET /api/capabilities "));
        answer = "{\"api\":{\"versions\":[\"v1\",\"v2\"]},\"x-plane\":{\"version\":\"12.1.4\"}}";
        starter.look();
        QTRY_COMPARE(old.size(), 1);
        status = "404 Not Found";
        answer = "";
        starter.look();
        QTRY_COMPARE(old.size(), 2);

        status = "200 OK";
        asked.clear();
        starter.start("{\"use_system_time\":true}");
        QTRY_COMPARE(started.size(), 1);
        QVERIFY(asked.startsWith("POST /api/v3/flight ") && asked.endsWith("{\"data\":{\"use_system_time\":true}}"));
        status = "400 Bad Request";
        answer = "{\"error_code\":\"x\",\"error_message\":\"No such ramp\"}";
        asked.clear();
        starter.start("{}");
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed[0][0].toString(), QString("X-Plane says: No such ramp"));
        sim.close();
        starter.look();
        QTRY_COMPARE_WITH_TIMEOUT(none.size(), 1, 6000);
    }

    void theAircraftOfXPlaneAreFound() {
        QTemporaryDir xp;
        const QDir root(xp.path());
        const auto write = [&](const QString& path, const QByteArray& text) {
            root.mkpath(QFileInfo(root.filePath(path)).path());
            QFile f(root.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        QVERIFY(findXPlaneAircraft(xp.path()).isEmpty() && findXPlaneAircraft({}).isEmpty());
        write("Aircraft/Extra/C510/C510.acf", "A\r\n1200 Version\r\nACF\r\n\r\nPROPERTIES_BEGIN\r\nP acf/_ICAO C510\r\nP acf/_name Citation Mustang\r\n");
        write("Aircraft/Glider/ask.acf", "I\n1200 Version\nACF\n");
        write("Aircraft/Glider/ask.txt", "P acf/_ICAO C510\n");
        const QList<XPlaneAircraftFile> found = findXPlaneAircraft(xp.path());
        QCOMPARE(found.size(), 2);
        QCOMPARE(found[0].name, QString("ask"));
        QCOMPARE(found[1].name, QString("Citation Mustang"));
        QCOMPARE(found[1].icaoType, QString("C510"));
        QCOMPARE(found[1].path, QString("Aircraft/Extra/C510/C510.acf"));

        QString error;
        QVERIFY(SimFlightStarter::programIn(xp.path()).isEmpty());
        QVERIFY(!SimFlightStarter::startProgram(xp.path(), "{}", &error));
        QVERIFY(error.contains("not found"));
    }

    void runwayDownloadTellsOfFailures() {
        int asked = 0;
        QList<LocalHttpServer::Reply> open;
        LocalHttpServer server([&](const HttpRequest&, const LocalHttpServer::Reply& reply) {
            ++asked;
            open << reply; // no answer yet
        });
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        RunwayDataClient client;
        client.setSource(QUrl(QString("http://127.0.0.1:%1/runways.csv").arg(server.port())));
        QSignalSpy failed(&client, &RunwayDataClient::failed), downloaded(&client, &RunwayDataClient::downloaded);
        client.download();
        QTRY_COMPARE(asked, 1);
        client.download(); // the first one is no failure, only replaced
        QTRY_COMPARE(asked, 2);
        QCOMPARE(failed.size(), 0);
        // What a transfer timeout does
        for (QNetworkReply* r : client.findChildren<QNetworkReply*>()) r->abort();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(downloaded.size(), 0);
    }

    void simBriefClientAsksForThePilot() {
        QStringList asked;
        LocalHttpServer server([&](const HttpRequest& r, const LocalHttpServer::Reply& reply) {
            asked << r.query.toString(QUrl::FullyDecoded);
            HttpResponse answer;
            answer.status = asked.size() == 1 ? 200 : 400;
            answer.body = asked.size() == 1 ? simBriefSample() : QByteArray("<OFP><fetch><status>Error: Unknown UserID</status></fetch></OFP>");
            reply(answer);
        });
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        SimBriefClient client(nullptr, QString("http://127.0.0.1:%1/fetch").arg(server.port()));
        QStringList results;
        const auto done = [&](const std::optional<SimBriefPlan>& p, const QString& error) { results << (p ? p->flightNumber : error); };
        client.fetch(" 123456 ", done);
        QTRY_COMPARE(results.size(), 1);
        client.fetch("some pilot&x=1", done);
        QTRY_COMPARE(results.size(), 2);
        QCOMPARE(results, QStringList({"TST42", "SimBrief: Error: Unknown UserID"}));
        QCOMPARE(asked.first(), QString("userid=123456&json=1"));
        QVERIFY(asked.last().startsWith("username=some pilot") && asked.last().endsWith("&json=1"));
    }

    void fuelAndWeightsCanBeInKilograms() {
        QCOMPARE(weightText(1200), QString("1200 lb"));
        QCOMPARE(weightInBothUnits(1200), QString("1200 lb (544 kg)"));
        setWeightUnit(WeightUnit::Kilograms);
        const auto back = qScopeGuard([]() { setWeightUnit(WeightUnit::Pounds); });
        QCOMPARE(weightText(1200), QString("544 kg"));
        QCOMPARE(weightInBothUnits(1200), QString("544 kg (1200 lb)"));
        QCOMPARE(signedWeight(100), QString("+45 kg"));
        QCOMPARE(signedWeight(-100), QString("-45 kg"));
        QCOMPARE(flowText(600), QString("272 kg/h"));
        QCOMPARE(volumeText(100), QString("379 l"));
        for (int kg = 0; kg <= 5000; ++kg) QCOMPARE(shownWeight(enteredWeight(kg)), kg); // every kilogram comes back
        QCOMPARE(enteredWeight(544, 1200), 1200); // not touched

        AppData data, read;
        data.settings.weightsInKilograms = true;
        QVERIFY(JsonDataStore::deserialize(JsonDataStore::serialize(data), read));
        QVERIFY(read.settings.weightsInKilograms);
    }

    void loadsCanBeInPounds() {
        QCOMPARE(loadText(84), QString("84 kg"));
        QCOMPARE(loadInBothUnits(84), QString("84 kg (185 lb)"));
        setLoadUnit(LoadUnit::Pounds);
        const auto back = qScopeGuard([]() { setLoadUnit(LoadUnit::Kilograms); });
        QCOMPARE(loadText(84), QString("185 lb"));
        QCOMPARE(loadInBothUnits(84), QString("185 lb (84 kg)"));
        for (int lbs = 0; lbs <= 2000; ++lbs) QCOMPARE(shownLoad(enteredLoad(lbs)), lbs); // every pound comes back
        QCOMPARE(enteredLoad(185, 84.0), 84.0); // not touched
        QCOMPARE(shownLoad(3 * enteredLoad(187)), 3 * 187);

        // Saved and read again, to the pound; whole kilograms stay whole numbers in the file
        QTemporaryDir dir;
        AppData data;
        data.settings.loadsInPounds = true;
        Mission m;
        m.id = "m";
        Passenger p;
        p.fullName = "Ann Berg";
        p.weightKg = enteredLoad(187);
        m.passengers << p;
        data.missions << m;
        const QJsonObject json = JsonDataStore::serialize(data);
        const QJsonObject saved = json["missions"].toArray()[0].toObject()["passengers"].toArray()[0].toObject();
        QCOMPARE(saved["baggageKg"].toInt(-1), 8);
        AppData read;
        QVERIFY(JsonDataStore::deserialize(json, read));
        QVERIFY(read.settings.loadsInPounds);
        QCOMPARE(shownLoad(read.missions.first().passengers.first().weightKg), 187);

        // A list in pounds, in kilograms by its heading, and mixed
        QCOMPARE(kgToLbs(parsePassengerCsv("Ann,Guest,,20,187\n").value(0).weightKg), 187);
        QCOMPARE(parsePassengerCsv("Name,Weight (kg)\nAnn,61\n").value(0).weightKg, 61.0);
        QCOMPARE(parsePassengerCsv("Name,Weight\nAnn,61 kg\n").value(0).weightKg, 61.0);
        setLoadUnit(LoadUnit::Kilograms);
        QCOMPARE(kgToLbs(parsePassengerCsv("Name,Weight (lbs)\nAnn,150\n").value(0).weightKg), 150);
        QCOMPARE(kgToLbs(parsePassengerCsv("Name,Weight\nAnn,150 lb\n").value(0).weightKg), 150);
    }

    void passengerListsAreRead() {
        QString err;
        // As a German or French spreadsheet saves it, in the Windows character set
        auto p = parsePassengerCsv(QByteArray("Notes;Last Name;First Name;Baggage (kg);Weight\r\n\"Window; left\";M\xfcller;Eva;12,4;61 kg\r\n;;;;\r\n;Roux;;;999\r\n"), &err);
        QVERIFY2(p.size() == 2, qPrintable(err));
        QCOMPARE(p[0].fullName, QString::fromUtf8("Eva M\xc3\xbcller"));
        QCOMPARE(p[0].notes, QString("Window; left"));
        QCOMPARE(p[0].baggageKg, 12.0);
        QCOMPARE(p[0].weightKg, 61.0);
        QCOMPARE(p[0].role, QString("Guest"));
        QCOMPARE(p[1].fullName, QString("Roux"));
        QCOMPARE(p[1].weightKg, double(kStandardPaxWeightKg)); // 999 kg is no weight
        p = parsePassengerCsv("\xef\xbb\xbf" "Ann Berg,vip,P123,0,70,\"Says \"\"hi\"\"\"\nBob Holm\n", &err); // without column names
        QCOMPARE(p.size(), 2);
        QCOMPARE(p[0].fullName, QString("Ann Berg"));
        QCOMPARE(p[0].role, QString("VIP"));
        QCOMPARE(p[0].documentRef, QString("P123"));
        QVERIFY(!p[0].hasCarryOn);
        QCOMPARE(p[0].notes, QString("Says \"hi\""));
        QVERIFY(parsePassengerCsv("", &err).isEmpty() && !err.isEmpty());
        err.clear();
        QVERIFY(parsePassengerCsv("name,role\n", &err).isEmpty() && !err.isEmpty());
    }

    void knownPassengersHaveTheirNewestDetails() {
        Mission older, newer;
        older.departureDateTimeUtc = "2026-11-01T08:00";
        newer.departureDateTimeUtc = "2026-12-01T08:00";
        Passenger ann;
        ann.id = "x";
        ann.fullName = "Ann Berg";
        ann.weightKg = 70;
        older.passengers = {ann};
        ann.fullName = "ann berg ";
        ann.weightKg = 66;
        newer.passengers = {ann, Passenger{}};
        const auto known = knownPassengers({newer, older});
        QCOMPARE(known.size(), 1);
        QCOMPARE(known.first().weightKg, 66.0);
        QVERIFY(known.first().id.isEmpty());
    }

    void trackFilesAreSavedAndPlayed() {
        QTemporaryDir dir;
        const QString path = dir.filePath("tracks/one.json");
        QVERIFY(loadTrackFile(path).isEmpty());
        TrackPoint a, b;
        a.epochSec = 1000000;
        a.latitude = 50.0;
        a.longitude = 179.5; // across the date line
        a.altitudeMslFt = 10000;
        a.groundSpeedKts = 300;
        b = a;
        b.epochSec += 60;
        b.longitude = -179.5;
        b.altitudeMslFt = 12000;
        b.groundSpeedKts = 320;
        QString err;
        QVERIFY2(saveTrackFile(path, {a, b}, &err), qPrintable(err));
        const auto track = loadTrackFile(path);
        QCOMPARE(track.size(), 2);
        const XPlaneAircraftState s = stateOnTrack(track, 1000030);
        QVERIFY(s.valid && std::abs(std::abs(s.longitude) - 180.0) < 0.01);
        QCOMPARE(qRound(s.altitudeMslFt), 11000);
        QCOMPARE(qRound(s.verticalSpeedFpm), 2000);
        QCOMPARE(qRound(s.headingTrueDeg / 10.0), 9);
        QCOMPARE(qRound(stateOnTrack(track, 0).altitudeMslFt), 10000);
        QCOMPARE(qRound(stateOnTrack(track, 2000000).altitudeMslFt), 12000);
        QVERIFY(!stateOnTrack({}, 5).valid);
        QCOMPARE(track.first().fuelLbs, -1.0);
        QVERIFY(!loadFlightLog(path).known());
        // With the figures of the debrief
        a.fuelLbs = 2500;
        FlightLog log;
        log.offBlock = {1000000, 30000, 0, 0, 90, 0, 0, 2550, 9000, 270, 12};
        log.landing = {1000060, 30060, 108.5, 104, 251.5, 4.5, -1.5, 2000, 8450, 240, 9};
        log.touchdown = {1, 215, 1.38, 2};
        log.iasAt50FtKts = 112;
        log.maxBumpG = 0.42;
        log.landingEstimated = true;
        QVERIFY(saveTrackFile(path, {a, b}, &err, log));
        QCOMPARE(loadTrackFile(path).first().fuelLbs, 2500.0);
        QVERIFY(loadFlightLog(path) == log);
        QVERIFY(parseTrack("{\"format\":\"other\",\"version\":1,\"points\":[[1,2,3]]}").isEmpty());
        QCOMPARE(parseTrack("{\"format\":\"apron-track\",\"version\":1,\"points\":[[9,1,2],[5,1,2],[7,999,2],3]}").size(), 2);
    }

    void aptDatParkingParserImportsAndSortsStands() {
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
        QCOMPARE(spots[0].name, QString("D Falcon 1"));
        QCOMPARE(spots[0].sizeCode, QString("C"));
        QVERIFY(std::abs(spots[0].headingTrueDeg - 206.1) < 0.01);
        QCOMPARE(spots[1].name, QString("G1_1"));
        QCOMPARE(spots[1].sizeCode, QString("B"));

        Airport apt;
        apt.icao = "LFPB";
        apt.parkingSpots = spots;
        QVERIFY(apt.findParkingSpot("d falcon 1") != nullptr);
        QCOMPARE(apt.findParkingSpot("d falcon 1")->name, QString("D Falcon 1"));
        QVERIFY(apt.findParkingSpot("nonexistent") == nullptr);
    }

    void radioComesFromXPlane() {
        QBuffer buf;
        buf.setData("I\n1200 Generated\n1 1411 0 0 LSGG Geneva\n1050 126500 ATIS\n1053 121905 GND\n1054 118705 TOWER\n1054 118705 TOWER 2\n1055 9 APP\n"
                    "1300 46.238 6.109 45.0 gate jets Gate 10\n1 500 0 0 LFLP Annecy\n54 11820 TWR\n5 nonsense\n"
                    "1 600 0 0 LFXX None\n1052 121800 DEL\n");
        QVERIFY(buf.open(QIODevice::ReadOnly));
        const auto parsed = parseAptDat(buf, {"LSGG", "LFLP"});
        QCOMPARE(parsed.size(), 2);
        Airport a;
        a.icao = "LSGG";
        a.frequencies = parsed["LSGG"].frequencies;
        QCOMPARE(radioLine(a), QString("ATIS 126.500 | GND 121.905 | TWR 118.705"));
        QCOMPARE(parsed["LSGG"].stands.size(), 1);
        QCOMPARE(parsed["LFLP"].frequencies.first().khz, 118200);

        const QByteArray nav = "I\n1200 Version\n\n"
            " 4  46.231000000    6.090000000   1365   10990    18   80463.900 INE  LSGG LS 04 ILS-cat-III\n"
            " 6  46.231000000    6.090000000   1365   10990    18  300045.000 INE  LSGG LS 04 GS\n"
            " 5  46.300000000    6.200000000   1365   11115    18   45.000 XYZ  LSGG LS 22L LOC\n"
            " 4  40.000000000    6.200000000   1365   11115    18   45.000 ELSE KJFK K6 22L ILS-cat-I\n"
            " 4  40.0\n";
        a.landingAids = parseLandingAids(nav, {"LSGG"}).value("LSGG");
        QCOMPARE(a.landingAids.size(), 2);
        QVERIFY(landingAidOf(a, "4") && !landingAidOf(a, "22R") && !landingAidOf(a, ""));
        QCOMPARE(landingAidText(*landingAidOf(a, "04")), QString("ILS CAT III 109.900, INE, 223\u00B0"));
        QCOMPARE(a.landingAids[1].courseMag, 45);

        // Saved with the airport, and on the briefing
        AppData data;
        data.airports = {a};
        QString error;
        AppData read;
        QVERIFY2(JsonDataStore::deserialize(JsonDataStore::serialize(data), read, &error), qPrintable(error));
        QCOMPARE(radioLine(read.airports.first()), radioLine(a));
        QCOMPARE(read.airports.first().landingAids.first().ident, QString("INE"));
        MissionInputs in;
        in.arr = &a;
        MissionMetrics met;
        RunwayEnd end;
        end.ident = "04";
        met.arrRunway.end = end;
        const auto radio = radioOf(in, met);
        QCOMPARE(radio.size(), 1);
        QVERIFY(radio.first().landingAid.startsWith("ILS CAT III"));
    }

    void newerReleaseIsFound() {
        QVERIFY(isNewerVersion("0.3.0", "0.2.9") && isNewerVersion("0.10.0", "0.9.0") && isNewerVersion("v0.3.0", "0.3.0-beta.4"));
        QVERIFY(isNewerVersion("0.3.0-beta.10", "0.3.0-beta.9") && isNewerVersion("0.3.0-rc.1", "0.3.0-beta.9"));
        for (const auto& [a, b] : {std::pair("0.3.0", "0.3.0"), {"0.3.0-beta.1", "0.3.0"}, {"0.3.0-beta.1", "0.3.0-beta.1"}, {"nightly", "0.1.0"}, {"0.1.0", ""}}) {
            QVERIFY2(!isNewerVersion(a, b), a);
        }
        const auto release = [](const QString& tag, bool beta, const QString& host = "github.com") {
            return QJsonObject{{"tag_name", tag}, {"prerelease", beta}, {"name", "Apron Dispatch " + tag}, {"html_url", "https://" + host + "/x/" + tag}};
        };
        const auto json = [](const QJsonArray& all) { return QJsonDocument(all).toJson(); };
        const QByteArray betas = json({release("v0.2.0-beta.3", true), release("v0.3.0-beta.1", true), release("v0.1.0-beta.4", true)});
        QCOMPARE(newerRelease(betas, "0.2.0-beta.3")->version, QString("0.3.0-beta.1"));
        QCOMPARE(newerRelease(betas, "0.2.0-beta.3")->page, QUrl("https://github.com/x/v0.3.0-beta.1"));
        QVERIFY(!newerRelease(betas, "0.3.0-beta.1") && !newerRelease(betas, "0.3.0"));
        // A beta is not for somebody with a final version
        const QByteArray both = json({release("v0.4.0-beta.1", true), release("v0.3.0", false)});
        QVERIFY(!newerRelease(both, "0.3.0"));
        QCOMPARE(newerRelease(both, "0.3.0-beta.2")->version, QString("0.4.0-beta.1"));
        QVERIFY(!newerRelease(json({release("v9.0.0", false, "example.com")}), "0.3.0")); // only GitHub's own page is opened
        QString error;
        QVERIFY(!newerRelease(R"({"message":"rate limit"})", "0.3.0", &error) && !error.isEmpty());
    }

    void nearestAirportsComeFromTheRunwayList() {
        const QByteArray csv =
            "\"id\",\"airport_ref\",\"airport_ident\",\"length_ft\",\"width_ft\",\"surface\",\"lighted\",\"closed\",\"le_ident\",\"le_latitude_deg\",\"le_longitude_deg\",\"le_elevation_ft\",\"le_heading_degT\",\"le_displaced_threshold_ft\",\"he_ident\",\"he_latitude_deg\",\"he_longitude_deg\",\"he_elevation_ft\",\"he_heading_degT\",\"he_displaced_threshold_ft\"\n"
            "1,1,\"LFAA\",5000,150,\"ASPH, grooved\",1,0,\"09\",45.0,5.0,100,90,,\"27\",45.0,5.02,110,270,\n"
            "2,1,\"LFAA\",8000,150,\"CON\",1,0,\"18\",45.02,5.0,120,180,,\"36\",45.0,5.0,,360,\n"
            "3,2,\"LFBB\",9000,150,\"ASP\",1,1,\"18\",45.5,5.0,,,,\"36\",45.4,5.0,,,\n"
            "4,3,\"LFCC\",7000,150,\"GRS\",1,0,\"18\",45.5,5.0,,,,\"36\",45.4,5.0,,,\n"
            "5,4,\"LF12\",7000,150,\"ASP\",1,0,\"18\",45.5,5.0,,,,\"36\",45.4,5.0,,,\n"
            "6,5,\"LFDD\",7000,150,\"ASP\",1,0,\"18\",,,,,,\"36\",,,,,\n"
            "7,6,\"LFEE\",4000,150,\"ASP\",1,0,\"18\",46.0,5.0,,,,\"36\",,,,,\r\n"
            "8,7,\"LFFF\",6000,150,\"ASP\",1,0,\"18\",44.0,5.0,,,,\"36\",44.0,5.0,,,";
        const QList<Airfield> world = parseAirfields(csv);
        QCOMPARE(world.size(), 3); // LFAA, LFEE, LFFF
        const auto a = std::find_if(world.cbegin(), world.cend(), [](const Airfield& f) { return f.icao == "LFAA"; });
        QVERIFY(a != world.cend());
        QCOMPARE(a->longestPavedFt, 8000);
        QCOMPARE(a->latitude, 45.01);
        QCOMPARE(a->elevationFt, std::optional<int>(120));
        QVERIFY(parseAirfields("no such file").isEmpty() && parseAirfields({}).isEmpty());

        Airport own; // an own runway counts, not the one of the list
        own.id = "e";
        own.icao = "LFEE";
        own.name = "Eastfield";
        own.latitude = 46.0;
        own.longitude = 5.0;
        own.longestRunwayFt = 5500;
        NearbyRequest request;
        request.latitude = 45.01;
        request.longitude = 5.0;
        request.minRunwayFt = 5000;
        QList<NearbyAirport> near = nearbyAirports(world, {own}, request);
        QCOMPARE(near.size(), 3);
        QCOMPARE(near[0].field.icao, QString("LFAA"));
        QCOMPARE(near[1].field.icao, QString("LFEE"));
        QCOMPARE(near[1].name, QString("Eastfield"));
        QCOMPARE(std::lround(near[1].distanceNm), 59L);
        QCOMPARE(std::lround(near[2].bearingTrueDeg), 180L);
        QVERIFY(near[2].airportId.isEmpty());
        request.fromNm = 10.0;
        request.without = {"LFEE"};
        near = nearbyAirports(world, {own}, request);
        QCOMPARE(near.size(), 1);
        request.minRunwayFt = 6500;
        QVERIFY(nearbyAirports(world, {own}, request).isEmpty());
    }

    void routesComeFromTheNavigationData() {
        // From LFMN north to LSGG: airway UM1 by day (MID1, MID2), a lower and shorter one for FL100 to 190 only (LOW1)
        const QByteArray fixes = "I\n1101 Version - data cycle 2112, build 20211202\n\n"
            " 44.200000000    7.200000000  OUTA  ENRT LF 4464713\n 44.800000000    7.400000000  MIDA  ENRT LF 4464713\n"
            " 45.300000000    7.300000000  MIDB  ENRT LI 4464713\n 45.800000000    6.700000000  ENDA  ENRT LS 4464713\n"
            " 44.900000000    6.800000000  LOWA  ENRT LF 4464713\n 10.000000000  100.000000000  MIDA  ENRT VT 4464713\n"
            " 46.100000000    6.300000000  TERM  LSGG LS 4464713\n99\n";
        const QByteArray beacons = "I\n1200 Version - data cycle 2112\n\n"
            " 3  45.900000000    6.500000000   3000   11570   130    1.000 VRA   ENRT LS SOMEWHERE VOR/DME\n"
            " 4  43.600000000    7.200000000     10   11035    18   40.000 NI    LFMN LF 04L ILS-cat-I\n99\n";
        const QByteArray airways = "I\n1100 Version - data cycle 2112\n\n"
            "OUTA LF 11 MIDA LF 11 N 2 195 460 UM1-UN5\nMIDA LF 11 MIDB LI 11 N 2 195 460 UM1\n MIDB LI 11 ENDA LS 11 F 2 195 460 UM1\n"
            "OUTA LF 11 LOWA LF 11 N 1 100 190 A3\nLOWA LF 11 ENDA LS 11 N 1 100 190 A3\nENDA LS 11 VRA LS 3 N 2 195 460 UZ9\n99\n";
        const NavData nav(fixes, beacons, airways);
        QCOMPARE(nav.size(), 7); // without the one of LSGG alone and the ILS
        QCOMPARE(nav.named("MIDA").size(), 2);

        RouteRequest r;
        r.departure.icao = "LFMN";
        r.departure.latitude = 43.6584;
        r.departure.longitude = 7.2159;
        r.arrival.icao = "LSGG";
        r.arrival.latitude = 46.2381;
        r.arrival.longitude = 6.1089;
        r.departureRunway = "04L";
        r.cruiseFt = 35000;
        const QByteArray sids = "SID:010,5,OUTA1A,RW04B, , , , ,;\nSID:020,5,OUTA1A,RW04B,MN101,LF,P,C,E;\nSID:030,5,OUTA1A,RW04B,OUTA,LF,E,A,E;\n"
                                "SID:010,5,OUTA1B,RW22L,OUTA,LF,E,A,E;\nSID:010,1,BIG2,RW04L,MN200,LF,P,C,E;\nSID:010,2,BIG2,ALL,LOWA,LF,E,A,E;\n"
                                "SID:010,3,BIG2,MIDA,LOWA,LF,E,A,E;\nSID:020,3,BIG2,MIDA,MIDA,LF,E,A,E;\nAPPCH:010,A,I04L,OUTA,OUTA,LF,E,A,E;\n";
        const QByteArray stars = "STAR:010,5,ENDA2R,RW22,ENDA,LS,E,A,E;\nSTAR:020,5,ENDA2R,RW22,TERM,LS,P,C,E;\n";
        const auto names = [](const QList<ProcedureEnd>& all) {
            QStringList out;
            for (const ProcedureEnd& p : all) out << p.procedure + "." + p.ident;
            out.sort();
            return out;
        };
        QCOMPARE(names(departuresOf(sids, "04L")), (QStringList{"BIG2.LOWA", "BIG2.MIDA", "OUTA1A.OUTA"}));
        QCOMPARE(names(departuresOf(sids, "22L")), QStringList{"OUTA1B.OUTA"});
        QCOMPARE(names(arrivalsOf(stars, "22")), QStringList{"ENDA2R.ENDA"});
        QVERIFY(arrivalsOf(stars, "04").isEmpty());

        r.departures = {{"OUTA1A", "OUTA", "LF"}};
        r.arrivals = arrivalsOf(stars, "22");
        const auto high = findRoute(nav, r);
        QVERIFY(high.has_value());
        QCOMPARE(high->routeString, QString("OUTA1A OUTA UM1 ENDA ENDA2R"));
        QCOMPARE(high->waypoints.size(), 6);
        QCOMPARE(high->waypoints[3].ident, QString("MIDB"));
        QCOMPARE(high->waypoints[3].airway, QString("UM1"));
        QVERIFY(high->routeDistanceNm > 165 && high->routeDistanceNm < 185);
        r.cruiseFt = 15000;
        QCOMPARE(findRoute(nav, r)->routeString, QString("OUTA1A OUTA A3 ENDA ENDA2R"));
        // Back: MIDB to ENDA goes one way only
        RouteRequest back = r;
        std::swap(back.departure, back.arrival);
        back.departures.clear();
        back.arrivals.clear();
        back.cruiseFt = 35000;
        const auto south = findRoute(nav, back);
        QVERIFY(south.has_value() && !south->routeString.contains("ENDA UM1"));
        QVERIFY(!findRoute(NavData(), r));

        // Typed by hand
        const auto typed = [&](const QString& text) { return readRoute(nav, r, text); };
        const TypedRoute whole = typed("lfmn/04L outa1a OUTA/N0420F350 UM1 ENDA DCT vra ENDA2R LSGG");
        QVERIFY2(whole.route.hasRoute, qPrintable(whole.error));
        QVERIFY2(whole.route.sid == "OUTA1A" && whole.route.star == "ENDA2R", qPrintable(whole.route.routeString));
        QCOMPARE(whole.route.routeString, QString("OUTA1A OUTA UM1 ENDA DCT VRA ENDA2R"));
        QCOMPARE(typed(whole.route.routeString).route.routeString, whole.route.routeString);
        const TypedRoute positions = typed("4430N00715E MIDA");
        QCOMPARE(positions.route.waypoints.size(), 4);
        QCOMPARE(positions.route.waypoints[1].latitude, 44.5);
        QVERIFY(positions.route.waypoints[2].latitude > 40.0); // the MIDA nearby
        QVERIFY(typed("OUTA NOWHERE").error.contains("NOWHERE"));
        QVERIFY(typed("ENDA UM1 OUTA").error.contains("does not lead"));
        QVERIFY(typed("OUTA UM1").error.contains("airway"));
        QCOMPARE(typed("DCT").route.waypoints.size(), 2);
    }

    void routeGoesToXPlane() {
        QTemporaryDir xplane;
        const auto write = [&](const QString& name, const QByteArray& bytes) {
            const QString path = xplane.filePath(name);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        Mission m;
        m.missionCode = "VA-2612-005";
        QString error;
        QVERIFY(!writeFmsPlan(m, xplane.path(), &error) && error.contains("no route"));
        QVERIFY(!buildFmsPlan(m, xplane.path(), &error));

        const auto point = [](const QString& ident, const QString& type, double lat, double lon) {
            RouteWaypoint w;
            w.ident = ident;
            w.type = type;
            w.latitude = lat;
            w.longitude = lon;
            return w;
        };
        ProposedRoute& r = m.proposedRoute;
        r.hasRoute = true;
        r.sourceFilePath = "/plans/a.lnmpln";
        r.departureIdent = "LFMN";
        r.departureRunway = "04L";
        r.destinationIdent = "EINN";
        r.sid = "NOVA1A";
        r.star = "OLD2B";
        r.waypoints = {point("LFMN", "AIRPORT", 43.6584, 7.2159), point("NOVAL", "WAYPOINT", 44.5, 6.25), point("DIN", "VORDME", 48.5, -2.0),
                       point("MY POINT", "USER", 49.5, -5.125), point("EINN", "AIRPORT", 52.702, -8.9248)};
        r.waypoints[2].airway = "UM616";
        QVERIFY(write("Resources/default data/earth_nav.dat", "I\n1200 Version - data cycle 2112, build 20211202, metadata NavXP1200.\n"));
        QVERIFY(write("Resources/default data/CIFP/LFMN.dat", "SID:010,5,OTHER1,RW04L,NOVAL;\nSID:010,5,NOVA1A,RW04L,NOVAL;\n"));
        QVERIFY(write("Resources/default data/CIFP/EINN.dat", "STAR:010,2,NEW1A,ALL,DIN;\nSID:010,5,OLD2B,RW06,DIN;\n"));
        const auto file = writeFmsPlan(m, xplane.path(), &error);
        QVERIFY2(file.has_value(), qPrintable(error));
        QCOMPARE(file->name, QString("VA2612005"));
        QCOMPARE(file->leftOutProcedures, QStringList{"OLD2B"});
        const auto built = buildFmsPlan(m, xplane.path(), &error); // for the cockpit plugin: the same, without a file
        QVERIFY(built && built->path.isEmpty() && built->text == file->text && built->text.contains("SID NOVA1A"));
        QFile out(xplane.filePath("Output/FMS plans/VA2612005.fms"));
        QVERIFY(out.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromLatin1(out.readAll()), QString("I\n1100 Version\nCYCLE 2112\nADEP LFMN\nDEPRWY RW04L\nSID NOVA1A\nADES EINN\nNUMENR 5\n"
            "1 LFMN ADEP 0.000000 43.658400 7.215900\n11 NOVAL DRCT 0.000000 44.500000 6.250000\n3 DIN DRCT 0.000000 48.500000 -2.000000\n"
            "28 +49.500_-005.125 DRCT 0.000000 49.500000 -5.125000\n1 EINN ADES 0.000000 52.702000 -8.924800\n"));

        // The user's own navigation data counts first
        QVERIFY(write("Custom Data/earth_nav.dat", "I\n1200 Version - data cycle 2612, build 20261201\n"));
        out.close(); // Windows does not replace a file that is open
        QVERIFY(writeFmsPlan(m, xplane.path(), &error).has_value());
        QVERIFY(out.open(QIODevice::ReadOnly) && out.readAll().contains("CYCLE 2612"));
    }

    void pluginIsInstalledForThisSystem() {
        QTemporaryDir from, xplane;
#if defined(Q_OS_WIN)
        const QString file = "win_x64/ApronDispatch.xpl";
#elif defined(Q_OS_MACOS)
        const QString file = "mac_x64/ApronDispatch.xpl";
#else
        const QString file = "lin_x64/ApronDispatch.xpl";
#endif
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        QString error;
        QVERIFY(!installXPlanePluginFrom({}, xplane.path(), &error) && error.contains(file));
        QVERIFY(write(from.filePath(file), "first") && write(from.filePath("version.txt"), "0.6.5\n"));
        QVERIFY(installedXPlanePluginVersion(xplane.path()).isEmpty());
        QVERIFY2(installXPlanePluginFrom(from.path(), xplane.path(), &error), qPrintable(error));
        QCOMPARE(installedXPlanePluginVersion(xplane.path()), QString("0.6.5"));
        QVERIFY(write(from.filePath(file), "second") && write(from.filePath("version.txt"), "0.6.6\n"));
        QVERIFY(installXPlanePluginFrom(from.path(), xplane.path(), &error));
        QCOMPARE(installedXPlanePluginVersion(xplane.path()), QString("0.6.6"));
        QFile installed(xplane.filePath("Resources/plugins/ApronDispatch/" + file));
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), QByteArray("second"));
    }
};

QTEST_GUILESS_MAIN(ServicesTest)
#include "tst_services.moc"
