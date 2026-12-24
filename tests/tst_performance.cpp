// Unit tests for aircraft files: reading and checking them, takeoff and flight profile from their tables, and the
// mission figures that depend on them. The figures come from the invented example aircraft that ships with the program.
#include "domain/Checklist.h"
#include "domain/AviationCalc.h"
#include "domain/BurnHistory.h"
#include "domain/ArrivalBrief.h"
#include "domain/NavLog.h"
#include "domain/FuelPlanner.h"
#include "domain/PerformanceTables.h"
#include "domain/RunwayPerformance.h"
#include "services/AircraftFileEditing.h"
#include "services/AircraftTypeFile.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>

using namespace apron;

namespace {

QByteArray exampleJson() {
    QFile f(QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json");
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The example after a change, as a file.
QByteArray changed(const std::function<void(QJsonObject&)>& change) {
    QJsonObject root = QJsonDocument::fromJson(exampleJson()).object();
    change(root);
    return QJsonDocument(root).toJson();
}

void setCell(QJsonObject& root, const QString& section, int row, int col, const QJsonValue& value) {
    QJsonObject table = root[section].toObject();
    QJsonArray rows = table["rows"].toArray();
    QJsonArray cells = rows[row].toArray();
    cells[col] = value;
    rows[row] = cells;
    table["rows"] = rows;
    root[section] = table;
}

Aircraft exampleAircraft() {
    Aircraft ac;
    ac.id = "ac-ex";
    ac.tailNumber = "F-TEST";
    ac.icaoType = "EXLJ";
    ac.model = "Example Light Jet";
    ac.cruiseSpeedKts = 390;
    ac.maxPassengers = 6;
    ac.maxPayloadKg = 900;
    return ac;
}

Airport airport(const QString& icao, double lat, double lon, int elevation, int runwayFt) {
    Airport a;
    a.id = "apt-" + icao;
    a.icao = icao;
    a.latitude = lat;
    a.longitude = lon;
    a.elevationFt = elevation;
    a.longestRunwayFt = runwayFt;
    return a;
}

} // namespace

class PerformanceTest : public QObject {
    Q_OBJECT

    PerformanceTables m_example;

private slots:
    void initTestCase() {
        QString err;
        const auto t = readAircraftType(exampleJson(), &err);
        QVERIFY2(t.has_value(), qPrintable(err));
        m_example = *t;
    }

    // ---- The file -------------------------------------------------------------------------------
    void aircraftFilesAreWrittenAndPastedInto() {
        const QJsonObject example = QJsonDocument::fromJson(exampleJson()).object();
        const QByteArray text = aircraftFileText(example);
        QCOMPARE(QJsonDocument::fromJson(text).object(), example);
        QVERIFY(text.contains("\n      [\"10\",false,\"dry\",0,0,9000,"));

        const AircraftFileTable* holding = nullptr;
        for (const AircraftFileTable& t : aircraftFileTables()) {
            QVERIFY2(example.contains(t.section), qPrintable(t.section)); // the example has every table
            QVERIFY(titleOfTable(t.section) != t.section && !hintOfTable(t.section).isEmpty());
            if (t.section == "holding") holding = &t;
        }
        QVERIFY(holding);
        QCOMPARE(holding->columns.size(), 5);
        QCOMPARE(holding->columns.first().kind, AircraftFileCell::Flag);

        const PastedCells named = readPastedCells("KIAS\taltitudeFt\n160\t5000\r\n\n170\t\n", *holding);
        QCOMPARE(named.problem, QString());
        QCOMPARE(named.columns, QStringList({"kias", "altitudeFt"}));
        QCOMPARE(named.rows, QList<QStringList>({{"160", "5000"}, {"170", ""}}));
        const PastedCells plain = readPastedCells("no;5000;\"9000\"", *holding);
        QVERIFY(plain.columns.isEmpty());
        QCOMPARE(plain.rows, QList<QStringList>({{"no", "5000", "9000"}}));
        QVERIFY(readPastedCells("kias,speed\n1,2", *holding).problem.contains("speed"));
        QVERIFY(!readPastedCells(" \n", *holding).problem.isEmpty());

        const auto number = [](const QString& t) { return cellValue(t, AircraftFileCell::Number); };
        QCOMPARE(number("12,500"), QJsonValue(12500));
        QCOMPARE(number("12 500"), QJsonValue(12500));
        QCOMPARE(number("0,85"), QJsonValue(0.85));
        QCOMPARE(number(QString(QChar(0x2212)) + "15"), QJsonValue(-15));
        QVERIFY(number("-").isNull() && number("").isNull());
        QVERIFY(number("fast").isString());
        QCOMPARE(cellValue("On", AircraftFileCell::Flag), QJsonValue(true));
        QCOMPARE(cellValue("10", AircraftFileCell::Text), QJsonValue("10"));
        QCOMPARE(cellText(true), QString("yes"));
        QCOMPARE(cellText(12500.0), QString("12500"));
        QCOMPARE(cellText(0.853), QString("0.853"));
    }

    void exampleFileIsComplete() {
        QCOMPARE(m_example.name, QString("Example Light Jet"));
        QCOMPARE(m_example.weights.mtowLbs, 12500);
        QCOMPARE(m_example.usableFuelLbs, 4200);
        QVERIFY(m_example.hasTakeoff());
        QVERIFY(m_example.hasProfile());
        QCOMPARE(m_example.flapSettings(), QStringList({"10", "UP"}));
        QCOMPARE(m_example.cruiseModes(), QStringList({"High speed", "Long range"}));
        QCOMPARE(m_example.cruiseAltitudes(), QList<int>({25000, 31000, 35000, 39000, 43000}));
        QCOMPARE(m_example.maxPayloadLbs, 1300);
        QCOMPARE(m_example.category, QString("Very Light Jet"));
        QCOMPARE(m_example.maxPassengers, 4);
        QCOMPARE(m_example.maxRangeNm, 1150);
        QCOMPARE(m_example.minRunwayFt, 3000);
        QCOMPARE(m_example.cruiseKtas, 340);
        QCOMPARE(m_example.fuelType, QString("jet")); // not in the file: jet fuel
        QVERIFY(!m_example.avgas());
    }

    void mistakesAreNamed_data() {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("expected");
        const auto with = [](const std::function<void(QJsonObject&)>& f) { return changed(f); };

        QTest::newRow("not JSON") << QByteArray("{\n \"format\": \n") << "line";
        QTest::newRow("another file") << QByteArray("{}") << "not an aircraft file";
        QTest::newRow("newer format") << with([](QJsonObject& r) { r["formatVersion"] = 2; }) << "another version";
        QTest::newRow("no type") << with([](QJsonObject& r) { r["icaoTypes"] = QJsonArray(); }) << "icaoTypes";
        QTest::newRow("no weights") << with([](QJsonObject& r) { r.remove("weights"); }) << "\"weights\" is missing";
        QTest::newRow("text for a number") << with([](QJsonObject& r) { setCell(r, "climb", 1, 5, "120"); })
                                           << "climb, row 2: fuelLbs must be a number";
        QTest::newRow("typing error") << with([](QJsonObject& r) { setCell(r, "cruise", 3, 3, 39000); })
                                      << "cruise, row 4: ktas is 39000";
        QTest::newRow("repeated row") << with([](QJsonObject& r) { setCell(r, "takeoff", 1, 5, 9000); })
                                      << "takeoff, row 2 repeats";
        QTest::newRow("half a takeoff row") << with([](QJsonObject& r) { setCell(r, "takeoff", 2, 9, QJsonValue()); })
                                            << "takeoff, row 3: give all";
        QTest::newRow("missing weight") << with([](QJsonObject& r) {
            QJsonObject t = r["takeoff"].toObject();
            QJsonArray rows = t["rows"].toArray();
            rows.removeAt(0);
            t["rows"] = rows;
            r["takeoff"] = t;
        }) << "some weights are missing for flaps 10";
        QTest::newRow("unknown column") << with([](QJsonObject& r) {
            QJsonObject t = r["holding"].toObject();
            t["columns"] = QJsonArray{"antiIce", "altitudeFt", "weightLbs", "kias", "kgPerHour"};
            r["holding"] = t;
        }) << "unknown column \"kgPerHour\"";
        QTest::newRow("unknown surface") << with([](QJsonObject& r) { setCell(r, "takeoff", 4, 2, "damp"); })
                                         << "takeoff, row 5: \"damp\" is not one of: dry, wet";
        QTest::newRow("unknown segment") << with([](QJsonObject& r) { setCell(r, "climbGradients", 0, 0, "third"); })
                                         << "climbGradients, row 1: \"third\"";
        QTest::newRow("half a landing row") << with([](QJsonObject& r) { setCell(r, "landing", 1, 5, QJsonValue()); })
                                            << "landing, row 2: give all";
        QTest::newRow("limit for other flaps") << with([](QJsonObject& r) { setCell(r, "takeoffLimits", 0, 0, "25"); })
                                               << "takeoffLimits, row 1: \"25\"";
        QTest::newRow("no descent") << with([](QJsonObject& r) { r.remove("descent"); }) << "belong together";
        QTest::newRow("unknown category") << with([](QJsonObject& r) {
            QJsonObject a = r["aircraft"].toObject();
            a["category"] = "Jumbo";
            r["aircraft"] = a;
        }) << "aircraft: \"category\" must be one of";
        QTest::newRow("payload above MTOW - BOW") << with([](QJsonObject& r) {
            QJsonObject w = r["weights"].toObject();
            w["maxPayloadLbs"] = 5000;
            r["weights"] = w;
        }) << "weights: maxPayloadLbs is 5000";
        QTest::newRow("unknown fuel type") << with([](QJsonObject& r) {
            QJsonObject a = r["aircraft"].toObject();
            a["fuelType"] = "diesel";
            r["aircraft"] = a;
        }) << "aircraft: \"fuelType\" must be \"jet\" or \"avgas\"";
        QTest::newRow("passengers as text") << with([](QJsonObject& r) {
            QJsonObject a = r["aircraft"].toObject();
            a["maxPassengers"] = "four";
            r["aircraft"] = a;
        }) << "aircraft: maxPassengers must be a number";
    }

    void mistakesAreNamed() {
        QFETCH(QByteArray, json);
        QFETCH(QString, expected);
        QString err;
        QVERIFY(!readAircraftType(json, &err));
        QVERIFY2(err.contains(expected), qPrintable(err));
    }

    void optionalPartsMayBeLeftOut() {
        QString err;
        const auto takeoffOnly = readAircraftType(changed([](QJsonObject& r) {
            for (const char* s : {"climb", "cruise", "descent", "holding", "returnSpeeds", "altitudeForDistance"}) r.remove(s);
        }), &err);
        QVERIFY2(takeoffOnly.has_value(), qPrintable(err));
        QVERIFY(computeTakeoff(*takeoffOnly, 10500, 0, 15).valid);
        QVERIFY(!computeFlightProfile(*takeoffOnly, 500, 35000, 10500).valid);

        const auto noAircraftSection = readAircraftType(changed([](QJsonObject& r) {
            r.remove("aircraft");
            QJsonObject w = r["weights"].toObject();
            w.remove("maxPayloadLbs");
            r["weights"] = w;
        }), &err);
        QVERIFY2(noAircraftSection.has_value(), qPrintable(err));
        QCOMPARE(noAircraftSection->maxPayloadLbs, 0);
        QVERIFY(noAircraftSection->category.isEmpty());
        QCOMPARE(noAircraftSection->maxPassengers, 0);

        const auto noRule = readAircraftType(changed([](QJsonObject& r) { r.remove("altitudeForDistance"); }), &err);
        QVERIFY2(noRule.has_value(), qPrintable(err));
        QCOMPARE(noRule->defaultCruiseAltitude(60), 25000);
        QVERIFY(noRule->defaultCruiseAltitude(400) > 25000);
        QCOMPARE(noRule->defaultCruiseAltitude(2000), 43000);
    }

    void folderReportsFilesItCannotUse() {
        QTemporaryDir dir;
        const auto put = [&](const QString& name, const QByteArray& json) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(json) == json.size();
        };
        QVERIFY(put("a.json", exampleJson()));
        QVERIFY(put("b.json", exampleJson()));
        QVERIFY(put("c.json", "{ not json"));
        QVERIFY(put("readme.txt", "nothing"));
        const AircraftTypes loaded = loadAircraftTypes({dir.path()});
        QCOMPARE(loaded.types.size(), 2);
        QCOMPARE(loaded.problems.size(), 2);
        QVERIFY(loaded.problems[0].contains("a.json already covers"));
        QVERIFY(loaded.problems[1].startsWith("c.json"));
        const Aircraft ac = exampleAircraft();
        QCOMPARE(findPerformanceTables(loaded.types, &ac)->fileName, QString("a.json"));
        QVERIFY(loadAircraftTypes({dir.filePath("none")}).types.isEmpty());
    }

    void firstFolderGoesBeforeTheSecond() {
        QTemporaryDir dir;
        const auto put = [&](const QString& name, const QByteArray& json) {
            QDir().mkpath(QFileInfo(dir.filePath(name)).path());
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(json) == json.size();
        };
        const QStringList folders{dir.filePath("documents"), dir.filePath("data")};
        QVERIFY(put("documents/z.json", exampleJson()));
        QVERIFY(put("data/a.json", exampleJson())); // the same file under another name: nothing to report
        AircraftTypes loaded = loadAircraftTypes(folders);
        QCOMPARE(loaded.types.size(), 1);
        QCOMPARE(loaded.types.first().fileName, QString("z.json"));
        QVERIFY(loaded.problems.isEmpty());

        QVERIFY(put("data/a.json", exampleJson() + "\n")); // another version
        loaded = loadAircraftTypes(folders);
        QCOMPARE(loaded.problems.size(), 1);
        QVERIFY2(loaded.problems.first().startsWith("a.json in "), qPrintable(loaded.problems.first()));
        QVERIFY(loaded.problems.first().contains("which z.json already covers"));
        const Aircraft ac = exampleAircraft();
        QCOMPARE(findPerformanceTables(loaded.types, &ac)->fileName, QString("z.json"));
    }

    void aircraftMatchByTypeThenModel() {
        PerformanceTables t = m_example;
        t.modelContains = {"Light Jet"};
        Aircraft ac = exampleAircraft();
        ac.icaoType = "exlj ";
        QVERIFY(t.matches(ac));
        ac.icaoType.clear();
        QVERIFY(t.matches(ac));
        ac.icaoType = "C25A"; // another type, though the model name fits
        QVERIFY(!t.matches(ac));
        QVERIFY(!findPerformanceTables({t}, nullptr));
    }

    // ---- Takeoff --------------------------------------------------------------------------------
    void takeoffReadsTheChart() {
        const TakeoffResult exact = computeTakeoff(m_example, 10500, 0, 15, "10", false, 4000);
        QVERIFY(exact.valid);
        QVERIFY(!exact.exceedsLimit);
        QCOMPARE(exact.v1Kias, 94);
        QCOMPARE(exact.vrKias, 97);
        QCOMPARE(exact.v2Kias, 106);
        QCOMPARE(exact.fieldLengthFt, 2860);
        QCOMPARE(exact.runwayMarginFt, 4000 - 2860);
        QCOMPARE(exact.enrouteClimbKias, 145);

        // Between two weights: interpolated. Between two altitudes or temperatures: the higher one.
        const TakeoffResult between = computeTakeoff(m_example, 9750, -500, 6);
        QCOMPARE(between.flaps, QString("10"));
        QCOMPARE(between.fieldLengthFt, qRound((2390 + 2860) / 2 / 10.0) * 10);
        QCOMPARE(computeTakeoff(m_example, 10500, 1, 15).fieldLengthFt, computeTakeoff(m_example, 10500, 3000, 15).fieldLengthFt);
        // Lighter than the chart: its lightest weight.
        QCOMPARE(computeTakeoff(m_example, 7000, 0, 15).fieldLengthFt, 2390);
        QVERIFY(computeTakeoff(m_example, 10500, 0, 15, "UP").fieldLengthFt > exact.fieldLengthFt);
    }

    void takeoffIsNeverExtrapolated() {
        for (const TakeoffResult& r : {computeTakeoff(m_example, 10500, 6100, 15), computeTakeoff(m_example, 10500, 0, 45),
                                       computeTakeoff(m_example, 12600, 0, 15), computeTakeoff(m_example, 10500, 0, 12, "10", true)}) {
            QVERIFY(r.valid);
            QVERIFY(r.exceedsLimit);
            QVERIFY(r.outOfChart);
            QCOMPARE(r.fieldLengthFt, 0);
            QVERIFY(!r.limitReason.isEmpty());
        }
        // The chart for 6000 ft stops at 30 C although the one for sea level goes to 40 C.
        const TakeoffResult hotAndHigh = computeTakeoff(m_example, 9000, 4000, 35);
        QVERIFY(hotAndHigh.outOfChart);
        QVERIFY(hotAndHigh.limitReason.contains("30 C at PA 6000 ft"));
        // Inside the chart, but it gives no figure.
        const TakeoffResult limit = computeTakeoff(m_example, 12000, 6000, 30);
        QVERIFY(limit.exceedsLimit);
        QVERIFY(!limit.outOfChart);
    }

    // ---- Wind, slope and surface ----------------------------------------------------------------
    void takeoffCountsWindSlopeAndSurface() {
        const auto field = [this](int headwind, double slope, const QString& surface) {
            return computeTakeoff(m_example, 10500, 0, 15, "10", false, 0, {headwind, slope, surface});
        };
        const int calm = field(0, 0, "dry").fieldLengthFt;
        QCOMPARE(calm, 2860);
        QCOMPARE(field(-10, 0, "dry").fieldLengthFt, qRound(2860 * 1.25 / 10.0) * 10);
        QVERIFY(field(-5, 0, "dry").fieldLengthFt > calm && field(-5, 0, "dry").fieldLengthFt < field(-10, 0, "dry").fieldLengthFt);
        QVERIFY(field(20, 0, "dry").fieldLengthFt < field(10, 0, "dry").fieldLengthFt);
        QCOMPARE(field(60, 0, "dry").fieldLengthFt, field(30, 0, "dry").fieldLengthFt); // no credit beyond the table
        QVERIFY(field(-11, 0, "dry").outOfChart);
        QVERIFY(field(-11, 0, "dry").limitReason.contains("tailwind 11 kt > 10 kt"));

        QVERIFY(field(0, 1.0, "dry").fieldLengthFt > calm);
        QVERIFY(field(0, 1.5, "dry").fieldLengthFt > field(0, 1.0, "dry").fieldLengthFt);
        QVERIFY(field(0, -1.0, "dry").fieldLengthFt < calm);
        QVERIFY(field(0, 2.5, "dry").outOfChart); // the table ends at 2 %

        const TakeoffResult wet = field(0, 0, "wet");
        QVERIFY(wet.fieldLengthFt > calm);
        QVERIFY(wet.v1Kias < field(0, 0, "dry").v1Kias);
        QVERIFY(field(0, 0, "Ice").fieldLengthFt > field(0, 0, "compact SNOW").fieldLengthFt);
        QVERIFY(field(0, 0, "Ice").notCounted.isEmpty());

        // A surface the file does not know is named, not ignored silently.
        const TakeoffResult mud = field(0, 0, "Mud");
        QCOMPARE(mud.fieldLengthFt, calm);
        QCOMPARE(mud.notCounted, QStringList{"mud runway"});
    }

    void tablesWithoutRunwayDataSayWhatIsMissing() {
        PerformanceTables plain = m_example;
        plain.runwaySlopes.clear();
        plain.runwayConditions.clear();
        plain.takeoff.removeIf([](const TakeoffRow& r) { return r.runway == kWetRunway; });
        for (TakeoffRow& r : plain.takeoff) r.fieldTw10Ft = r.fieldHw10Ft = 0;
        const TakeoffResult to = computeTakeoff(plain, 10500, 0, 15, {}, false, 0, {-8, 1.2, kWetRunway});
        QVERIFY(to.valid && !to.exceedsLimit);
        QCOMPARE(to.fieldLengthFt, 2860);
        QCOMPARE(to.notCounted, QStringList({"tailwind", "uphill slope", "wet runway"}));
        QVERIFY(computeTakeoff(plain, 10500, 0, 15, {}, false, 0, {0, -1.2, kDryRunway}).notCounted.isEmpty()); // downhill is on the safe side

        plain.landing.clear();
        QVERIFY(!computeLanding(plain, 10000, 0, 15).valid);
        QVERIFY(!landingRunwayLimitLbs(plain, 0, 15, 5000));
    }

    void landingDistanceAndPlanningRule() {
        const LandingResult dry = computeLanding(m_example, 10500, 0, 20, {}, {}, 5000);
        QVERIFY(dry.hasFigures());
        QCOMPARE(dry.flaps, QString("FULL"));
        QCOMPARE(dry.vrefKias, 103);
        QCOMPARE(dry.distanceFt, 2600);
        QCOMPARE(dry.planningDistanceFt, 4350); // 2600 x 1.67, rounded up
        QVERIFY(!dry.overPlanning());
        QCOMPARE(computeLanding(m_example, 10500, 0, 20, {}, {}, 5000, 1.0).planningDistanceFt, 2600);

        const LandingResult wet = computeLanding(m_example, 10500, 0, 20, {}, {0, 0.0, kWetRunway}, 5000);
        QCOMPARE(wet.dryDistanceFt, 2600);
        QCOMPARE(wet.distanceFt, 3380);
        QCOMPARE(wet.planningDistanceFt, 5000); // 2600 x 1.67 x 1.15, rounded up
        const LandingResult ice = computeLanding(m_example, 10500, 0, 20, {}, {0, 0.0, "Ice"}, 5000);
        QVERIFY(ice.tooLong() && ice.planningDistanceFt > ice.distanceFt);
        QVERIFY(!computeLanding(m_example, 10500, 0, 20, {}, {-5, 0.0, "Ice"}).hasFigures()); // no figures with a tailwind

        QVERIFY(computeLanding(m_example, 10500, 0, 20, {}, {-10, 0.0, kDryRunway}).distanceFt > dry.distanceFt);
        QVERIFY(computeLanding(m_example, 10500, 0, 20, {}, {0, -1.0, kDryRunway}).distanceFt > dry.distanceFt);
        QCOMPARE(computeLanding(m_example, 10500, 0, 20, {}, {0, 1.0, kDryRunway}).distanceFt, dry.distanceFt); // no credit uphill
        QVERIFY(computeLanding(m_example, 12000, 0, 20).outOfChart);
        QVERIFY(computeLanding(m_example, 10500, 0, 41).outOfChart);

        // The heaviest weight that fits is found, and one step more does not fit.
        const int limit = landingRunwayLimitLbs(m_example, 0, 20, 4200).value_or(0);
        QVERIFY(limit > 9000 && limit < 10500);
        QVERIFY(!computeLanding(m_example, limit, 0, 20, {}, {}, 4200).overPlanning());
        QVERIFY(computeLanding(m_example, limit + 60, 0, 20, {}, {}, 4200).overPlanning());
    }

    void weightLimitsNameTheReason() {
        QCOMPARE(takeoffClimbLimitLbs(m_example, 3000, 30).value_or(0), 11430);
        QCOMPARE(takeoffClimbLimitLbs(m_example, 2000, 20).value_or(0), 11430); // the next higher altitude and temperature
        QCOMPARE(takeoffClimbLimitLbs(m_example, 3000, 45).value_or(-1), 0);    // beyond the table: no takeoff
        QVERIFY(landingWeightLimitLbs(m_example, 6000, 40, {}, {0, -1.0, kDryRunway}).value_or(0) <
                landingWeightLimitLbs(m_example, 6000, 40).value_or(0));

        const auto limits = takeoffWeightLimits(m_example, m_example.weights, 3000, 30, 3300, 1200, 10000);
        QCOMPARE(limits.size(), 4);
        QVERIFY(std::is_sorted(limits.begin(), limits.end(), [](const WeightLimit& a, const WeightLimit& b) { return a.lbs < b.lbs; }));
        QCOMPARE(limits.first().reason, QString("RUNWAY"));
        QCOMPARE(limits.last().lbs, 12500);
        QVERIFY(computeTakeoff(m_example, limits.first().lbs, 3000, 30).fieldLengthFt <= 3300);
        QVERIFY(computeTakeoff(m_example, limits.first().lbs + 60, 3000, 30).fieldLengthFt > 3300);
        QCOMPARE(takeoffRunwayLimitLbs(m_example, 0, 15, 1500).value_or(-1), 0);
    }

    void climbWithOneEngine() {
        QCOMPARE(climbGradientPercent(m_example, "second", 0, 20, 9000, false, "10").value_or(-9), 4.7);
        const double between = climbGradientPercent(m_example, "second", 1500, 20, 10750, false, "10").value_or(-9);
        QVERIFY(between < 4.7 && between > 0.0);
        QVERIFY(!climbGradientPercent(m_example, "second", 0, 50, 9000));
        QVERIFY(!climbGradientPercent(m_example, "second", 0, 20, 13000));
        QCOMPARE(gradientFtPerNm(2.4), 146);
        QCOMPARE(isaTemperatureC(0), 15);
        QCOMPARE(isaTemperatureC(40000), -57);
        const int light = oneEngineCeilingFt(m_example, 9000);
        const int heavy = oneEngineCeilingFt(m_example, 12500);
        QVERIFY(light > heavy && heavy > 5000);
        QVERIFY(oneEngineCeilingFt(m_example, 12500, 0, true) < heavy);
    }

    void levelsRangeAndPointsOnTheWay() {
        const FlightProfile calm = computeFlightProfile(m_example, 800, 35000, 11000);
        const FlightProfile head = computeFlightProfile(m_example, 800, 35000, 11000, {}, {}, false, 60);
        const FlightProfile tail = computeFlightProfile(m_example, 800, 35000, 11000, {}, {}, false, -60);
        QVERIFY(head.totalFlightMin > calm.totalFlightMin && head.tripFuelLbs > calm.tripFuelLbs);
        QVERIFY(tail.totalFlightMin < calm.totalFlightMin && tail.tripFuelLbs < calm.tripFuelLbs);
        QCOMPARE(head.climbNm + head.cruiseNm + head.descentNm, 800);

        const auto levels = compareCruiseLevels(m_example, 800, 11000, 2500);
        QCOMPARE(levels.size(), 5);
        QCOMPARE(std::count_if(levels.begin(), levels.end(), [](const CruiseLevelOption& o) { return o.leastFuel; }), 1);
        for (const CruiseLevelOption& o : levels) {
            QVERIFY(computeFlightProfile(m_example, o.rangeNm, o.altitudeFt, 11000).tripFuelLbs <= 2500);
            QVERIFY(computeFlightProfile(m_example, o.rangeNm + 5, o.altitudeFt, 11000).tripFuelLbs > 2500);
        }

        QCOMPARE(decisionPoints(calm, 800, 4000).equalTimeNm, 400);
        QVERIFY(decisionPoints(head, 800, 4000, 60).equalTimeNm > 400); // against the wind going back is faster
        QCOMPARE(decisionPoints(calm, 800, 0).safeReturnNm, 0); // no fuel, no way out and back
        const DecisionPoints p = decisionPoints(calm, 800, 1500);
        QVERIFY(p.safeReturnNm > 0 && p.safeReturnNm < 800);
        QVERIFY(p.safeReturnMin > 0);
    }

    // ---- Runway from the airport and the weather --------------------------------------------------
    void surfaceComesFromTheMetar() {
        QVERIFY(!surfaceFromMetar("LFPB 151200Z 24012KT 9999 BKN030 12/08 Q1013 NOSIG").wet);
        QVERIFY(surfaceFromMetar("LFPB 151200Z 24012KT 4000 -RA BKN010 09/08 Q1003").wet);
        QVERIFY(surfaceFromMetar("METAR LFPB 151200Z 24012KT 3000 +SHRASN BKN010 01/00 Q1003").snowOrIce);
        QVERIFY(surfaceFromMetar("LFPB 151200Z 24012KT 3000 FZDZ OVC004 M01/M02 Q1013").snowOrIce);
        QVERIFY(!surfaceFromMetar("LFPB 151200Z 24012KT 9999 VCSH BKN030 12/08 Q1013").wet);
        QVERIFY(!surfaceFromMetar("LFPB 151200Z 24012KT 9999 BKN030 12/08 Q1013 TEMPO 3000 RA").wet);
        QVERIFY(!surfaceFromMetar("KTEB 151200Z 24012KT 10SM BKN030 12/08 A2992 RMK AO2 RAB05 SNE10").wet);
    }

    void missionCountsTheRunway() {
        const Airport dep = [] {
            Airport a = airport("LFPB", 48.9694, 2.4414, 218, 0);
            Runway r;
            r.leIdent = "07";
            r.heIdent = "25";
            r.lengthFt = 6000;
            r.leHeadingTrue = 67.0;
            r.leElevationFt = 200;
            r.heElevationFt = 290; // 1.5 % uphill on 07
            a.runways = {r};
            return a;
        }();
        Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 4300);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        m.departureRunway = "07";
        StationWeather wx;
        wx.icao = "LFPB";
        wx.metarRaw = "LFPB 200830Z 24708KT 4000 RA OVC010 08/07 Q1013";
        wx.windDirDegTrue = 247;
        wx.windSpeedKts = 8;
        m.weather.stations = {wx};
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        in.tables = &m_example;

        const auto has = [](const MissionMetrics& met, const QString& title) {
            return std::any_of(met.alerts.begin(), met.alerts.end(), [&](const MissionAlert& a) { return a.title.startsWith(title); });
        };
        const MissionMetrics met = computeMissionMetrics(m, in);
        QVERIFY(met.takeoff && met.landing);
        QCOMPARE(met.takeoff->runway.surface, kWetRunway);
        QCOMPARE(met.takeoff->runway.headwindKts, -8);
        QVERIFY(qAbs(met.takeoff->runway.slopePercent - 1.5) < 0.01);
        QVERIFY(met.takeoff->notCounted.isEmpty());
        QCOMPARE(met.depSurface.label(), QString("WET (METAR)"));
        QVERIFY(has(met, "LANDING MARGIN (LFMN)")); // 4300 ft is enough to stop but not to plan
        QVERIFY(!met.takeoffLimits.isEmpty());
        const QString text = buildPlainTextBriefing(m, in, met);
        QVERIFY(text.contains("RUNWAY       : WET (METAR) | TAILWIND 8 KT | 1.5 % UPHILL"));
        QVERIFY(text.contains("MAX TOW"));
        QVERIFY(text.contains("--- LANDING DATA (EXAMPLE LIGHT JET | FLAPS FULL"));

        // Chosen by the dispatcher: goes before the METAR. A headwind is not counted.
        m.departureSurface = "dry";
        m.departureRunway = "25";
        const MissionMetrics chosen = computeMissionMetrics(m, in);
        QCOMPARE(chosen.takeoff->runway.surface, kDryRunway);
        QCOMPARE(chosen.takeoff->runway.headwindKts, 0);
        QVERIFY(chosen.takeoff->runway.slopePercent < 0);
        QVERIFY(dispatchFingerprint(m) != [m]() mutable { m.departureSurface.clear(); return dispatchFingerprint(m); }());

        in.landingFactor = 1.0;
        QVERIFY(!has(computeMissionMetrics(m, in), "LANDING MARGIN"));
        arr.longestRunwayFt = 2000;
        QVERIFY(has(computeMissionMetrics(m, in), "LANDING DISTANCE"));
    }

    void icingNeedsColdAndMoisture() {
        const auto icing = [](const QString& metar, std::optional<double> tempC) {
            StationWeather wx;
            wx.metarRaw = metar;
            wx.tempC = tempC;
            return icingOnGround(wx);
        };
        QVERIFY(icing("LFPB 151200Z 24012KT 4000 RA OVC010 08/07 Q1013", 8));
        QVERIFY(icing("LFPB 151200Z 00000KT 0300 FG VV001 10/10 Q1013", 10));
        QVERIFY(icing("LFPB 151200Z 00000KT 0300 FZFG VV001 M02/M02 Q1013", -2));
        QVERIFY(icing("LFPB 151200Z 24012KT 3000 SN OVC004 Q1013", {})); // no temperature, but snow
        QVERIFY(!icing("LFPB 151200Z 24012KT 4000 RA OVC010 11/10 Q1013", 11));
        QVERIFY(!icing("LFPB 151200Z 24012KT 4000 RA OVC010 Q1013", {}));
        QVERIFY(!icing("LFPB 151200Z 24012KT CAVOK M05/M15 Q1030", -5));
        QVERIFY(!icing("LFPB 151200Z 24012KT 9999 VCFG BKN030 05/03 Q1013 TEMPO 0500 FG", 5));
    }

    void missionUsesItsFlapsAndAntiIce() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Airport alt = airport("LFML", 43.4367, 5.2150, 74, 11483);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.alternateAirportId = alt.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        StationWeather wx;
        wx.icao = "LFPB";
        wx.metarRaw = "LFPB 200830Z 00000KT 4000 RA OVC010 02/01 Q1013";
        wx.tempC = 2;
        m.weather.stations = {wx};
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.alt = &alt;
        in.ac = &ac;
        in.tables = &m_example;
        const auto has = [](const MissionMetrics& met, const QString& title) {
            return std::any_of(met.alerts.begin(), met.alerts.end(), [&](const MissionAlert& a) { return a.title.startsWith(title); });
        };

        const MissionMetrics standard = computeMissionMetrics(m, in);
        QCOMPARE(standard.takeoff->flaps, QString("10"));
        QVERIFY(!standard.takeoff->antiIce);
        QVERIFY(has(standard, "ICING AT DEP, ANTI-ICE OFF (LFPB)"));
        QVERIFY(!buildPlainTextBriefing(m, in, standard).contains("ANTI-ICE ON"));
        const QString signedAs = dispatchFingerprint(m);

        m.antiIce = true;
        QVERIFY(dispatchFingerprint(m) != signedAs);
        const MissionMetrics ice = computeMissionMetrics(m, in);
        QVERIFY(!has(ice, "ICING AT DEP"));
        QVERIFY(!has(ice, "FUEL WITHOUT ANTI-ICE"));
        QVERIFY(ice.takeoff->valid && ice.takeoff->antiIce);
        const TakeoffResult direct = computeTakeoff(m_example, ice.takeoff->inputWeightLbs, ice.takeoff->inputPressureAltFt, 2, "10", true,
                                                    ice.depRunway.availableFt, ice.takeoff->runway);
        QCOMPARE(ice.takeoff->fieldLengthFt, direct.fieldLengthFt);
        QVERIFY(ice.takeoff->fieldLengthFt > standard.takeoff->fieldLengthFt);
        QVERIFY(*ice.climbOutPercent < *standard.climbOutPercent);
        QVERIFY(ice.flightProfile->antiIce);
        QVERIFY(ice.fuel.tripFuelLbs > standard.fuel.tripFuelLbs);
        QVERIFY(ice.fuel.alternateFuelLbs > standard.fuel.alternateFuelLbs);
        const QString text = buildPlainTextBriefing(m, in, ice);
        QVERIFY(text.contains("FLAPS 10 | ANTI-ICE ON | PA"));
        QVERIFY(text.contains(" LB | ANTI-ICE ON) ---"));

        m.antiIce = false;
        m.takeoffFlaps = "UP";
        m.landingFlaps = m_example.landingFlapSettings().last();
        QVERIFY(dispatchFingerprint(m) != signedAs);
        const MissionMetrics flaps = computeMissionMetrics(m, in);
        QCOMPARE(flaps.takeoff->flaps, QString("UP"));
        QCOMPARE(flaps.landing->flaps, m.landingFlaps);
        QVERIFY(flaps.takeoff->fieldLengthFt != standard.takeoff->fieldLengthFt);

        // A setting that is not in the file gives no figures, and says so.
        m.takeoffFlaps = "99";
        m.landingFlaps = "99";
        const MissionMetrics unknown = computeMissionMetrics(m, in);
        QVERIFY(has(unknown, "NO TAKEOFF FIGURE (LFPB)"));
        QVERIFY(has(unknown, "NO LANDING FIGURE (LFMN)"));
        QVERIFY(unknown.takeoffLimits.isEmpty());

        m.takeoffFlaps.clear();
        m.landingFlaps.clear();
        QCOMPARE(dispatchFingerprint(m), signedAs); // releases from before these fields stay valid
    }

    void antiIceWithoutFiguresIsSaid() {
        PerformanceTables t = m_example;
        t.climb.removeIf([](const ClimbRow& r) { return r.antiIce; });
        t.takeoffLimits.removeIf([](const TakeoffLimitRow& r) { return r.antiIce; });
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        in.tables = &t;
        const auto has = [&](const QString& title) {
            const MissionMetrics met = computeMissionMetrics(m, in);
            return std::any_of(met.alerts.begin(), met.alerts.end(), [&](const MissionAlert& a) { return a.title.startsWith(title); });
        };
        const int without = computeMissionMetrics(m, in).fuel.totalRequiredLbs;
        QVERIFY(!has("FUEL WITHOUT ANTI-ICE") && !has("CLIMB LIMIT NOT KNOWN"));
        m.antiIce = true;
        QVERIFY(has("FUEL WITHOUT ANTI-ICE") && has("CLIMB LIMIT NOT KNOWN"));
        const MissionMetrics met = computeMissionMetrics(m, in);
        QCOMPARE(met.fuel.sourceLabel, QString("Perf. Tables")); // still the tables, not a guess for the category
        QCOMPARE(met.fuel.totalRequiredLbs, without);

        t = m_example;
        QVERIFY(!has("CRUISE FUEL WITHOUT ANTI-ICE"));
        t.antiIceFuelFactor = 1.0;
        QVERIFY(has("CRUISE FUEL WITHOUT ANTI-ICE"));

        t.takeoff.removeIf([](const TakeoffRow& r) { return r.antiIce; });
        QVERIFY(has("NO TAKEOFF FIGURE (LFPB)"));
    }

    // ---- Flight profile -------------------------------------------------------------------------
    void profileAddsUp() {
        const FlightProfile p = computeFlightProfile(m_example, 800, 35000, 11000);
        QVERIFY(p.valid);
        QCOMPARE(p.climbNm + p.cruiseNm + p.descentNm, 800);
        QCOMPARE(p.tripFuelLbs, p.climbFuelLbs + p.cruiseFuelLbs + p.descentFuelLbs);
        QCOMPARE(p.totalFlightMin, p.climbMin + p.cruiseMin + qRound(p.descentMin));
        QVERIFY(p.cruiseKtas >= 385 && p.cruiseKtas <= 400);
        QCOMPARE(p.holdingReserveLbs, qRound(p.holdingLph * 0.75));

        const FlightProfile slow = computeFlightProfile(m_example, 800, 35000, 11000, "Long range");
        QVERIFY(slow.tripFuelLbs < p.tripFuelLbs);
        QVERIFY(slow.totalFlightMin > p.totalFlightMin);
        const FlightProfile iced = computeFlightProfile(m_example, 800, 35000, 11000, {}, {}, true);
        QVERIFY(iced.tripFuelLbs > p.tripFuelLbs);

        const FlightProfile hop = computeFlightProfile(m_example, 50, 35000, 11000);
        QVERIFY(hop.valid);
        QCOMPARE(hop.cruiseNm, 0);
        QCOMPARE(hop.climbNm + hop.descentNm, 50);
        const PerformanceTables thirsty = withBurnCorrection(m_example, 10);
        const FlightProfile more = computeFlightProfile(thirsty, 800, 35000, 11000);
        QVERIFY(std::abs(more.tripFuelLbs - p.tripFuelLbs * 1.1) < p.tripFuelLbs * 0.005);
        QCOMPARE(more.totalFlightMin, p.totalFlightMin);
        QVERIFY(thirsty.identity().endsWith(", burn +10 %") && thirsty.identity() != m_example.identity());
        QVERIFY(!computeFlightProfile(m_example, 0, 35000, 11000).valid);
        QVERIFY(!computeFlightProfile(m_example, 800, 35000, 11000, "No such mode").valid);
    }

    void checklistsAreReadAndFilledIn() {
        const auto lists = parseChecklists("Battery..ON\n\n## Before takeoff\n Flaps ... {TO FLAPS}\nV1 | {v1}\nTrim\tSET\nDoors closed\n... SIGN\n#Empty\n");
        QCOMPARE(lists.size(), 2);
        QCOMPARE(lists[0].title, QString("Checklist"));
        QCOMPARE(lists[1].title, QString("Before takeoff"));
        const auto line = [&](int n) { return lists[1].items[n].text + "=" + lists[1].items[n].answer; };
        QCOMPARE((QStringList{lists[0].items[0].text, lists[0].items[0].answer, line(0), line(1), line(2), line(3), line(4)}),
                 (QStringList{"Battery", "ON", "Flaps={TO FLAPS}", "V1={v1}", "Trim=SET", "Doors closed=", "SIGN="}));
        QVERIFY(parseChecklists(" \n\n").isEmpty());

        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.weather.stations = {StationWeather{}};
        m.weather.stations[0].icao = "LFPB";
        m.weather.stations[0].qnhHpa = 1013.4;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        in.tables = &m_example;
        const MissionMetrics met = computeMissionMetrics(m, in);
        QVERIFY(met.takeoff && met.takeoff->v1Kias > 0);
        QCOMPARE(withMissionFigures("{DEP} {dep qnh} {ARR QNH} {ALT} {V1} {FUEL} {NOTHING}", m, in, met),
                 QString("LFPB 1013 hPa -- -- %1 %2 lb {NOTHING}").arg(met.takeoff->v1Kias).arg(met.fuel.totalRequiredLbs));
        // Every figure of the standard lists is known
        QVERIFY(!withMissionFigures(standardChecklists(), m, in, met).contains('{'));
        QVERIFY(parseChecklists(standardChecklists()).size() >= 7);
        QVERIFY(withMissionFigures(checklistFigures().join(' '), {}, {}, {}).contains("--")); // an empty mission

        // Emergency procedures of an aircraft file
        QTemporaryDir dir;
        QFile source(QStringLiteral(APRON_SOURCE_DIR) + "/aircraft-types/example-light-jet.json");
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray text = source.readAll();
        text.insert(text.indexOf('{') + 1, "\"emergencyChecklists\": [\"# Alarm\", \"Bell ... SILENCE\"],");
        QFile copy(dir.filePath("jet.json"));
        QVERIFY(copy.open(QIODevice::WriteOnly) && copy.write(text) == text.size());
        copy.close();
        const AircraftTypes loaded = loadAircraftTypes({dir.path()});
        QCOMPARE(loaded.types.size(), 1);
        QCOMPARE(parseChecklists(loaded.types[0].emergencyChecklists).value(0).title, QString("Alarm"));
    }

    void navLogAgreesWithThePlan() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Airport alt = airport("LFML", 43.4367, 5.2150, 74, 11483);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.alt = &alt;
        in.ac = &ac;
        in.tables = &m_example;
        QVERIFY(buildNavLog(m, in, computeMissionMetrics(m, in)).isEmpty()); // no route
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.cruisingAltFt = 35000;
        m.proposedRoute.waypoints = {RouteWaypoint{"LFPB", "", "AIRPORT", "", 48.9694, 2.4414, 218},
                                     RouteWaypoint{"NEAR", "", "WAYPOINT", "", 48.80, 2.55, 0},
                                     RouteWaypoint{"MID", "", "WAYPOINT", "UM975", 46.2, 4.9, 0},
                                     RouteWaypoint{"LFMN", "", "AIRPORT", "", 43.6653, 7.2150, 12}};
        for (const bool withTables : {true, false}) {
            in.tables = withTables ? &m_example : nullptr;
            const MissionMetrics met = computeMissionMetrics(m, in);
            const QList<NavLogRow> log = buildNavLog(m, in, met);
            QCOMPARE(log.size(), 4);
            QCOMPARE(log.first().fuelLbs, met.fuel.totalRequiredLbs - met.fuel.taxiFuelLbs);
            QCOMPARE(log.first().minutes, 0);
            QCOMPARE(log.last().minutes, met.estimatedMinutes);
            QCOMPARE(log.last().etoUtc, met.etaUtc);
            QVERIFY(std::abs(log.last().fuelLbs - (log.first().fuelLbs - met.fuel.tripFuelLbs)) <= 1);
            QVERIFY(std::abs(log.last().minimumFuelLbs - met.fuel.alternateFuelLbs - met.fuel.reserveFuelLbs) <= 1);
            for (int i = 1; i < log.size(); ++i) {
                QVERIFY(log[i].minutes > log[i - 1].minutes && log[i].fuelLbs < log[i - 1].fuelLbs);
                QVERIFY(log[i].fuelLbs >= log[i].minimumFuelLbs);
            }
            QCOMPARE(log[2].airway, QString("UM975"));
            QVERIFY(log[2].trackTrue > 135 && log[2].trackTrue < 155);
            QCOMPARE(log[2].altitudeFt, 35000);
            QVERIFY(log[1].altitudeFt > 218 && log[1].altitudeFt < 15000);
            QCOMPARE(log.last().altitudeFt, 12);
            QVERIFY(buildPlainTextBriefing(m, in, met).contains(QRegularExpression("MID +14\\d +\\d+ +FL350 +\\d\\d:\\d\\dZ")));
        }
        // In flight: as much as planned, and 200 lb less
        in.tables = &m_example;
        const MissionMetrics met = computeMissionMetrics(m, in);
        const NavLogRow mid = buildNavLog(m, in, met)[2];
        XPlaneAircraftState st;
        st.valid = true;
        st.latitude = 46.2;
        st.longitude = 4.9;
        st.altitudeMslFt = st.altitudeAglFt = 35000;
        st.groundSpeedKts = 400;
        st.onGround = false;
        st.fuelTotalLbs = mid.fuelLbs;
        const RouteProgress progress = computeRouteProgress(st, &m, &dep, &arr, &ac);
        const auto asPlanned = fuelOutlook(met, progress, st);
        QVERIFY(asPlanned);
        QVERIFY2(std::abs(asPlanned->againstPlanLbs) <= 5, qPrintable(describeFuelOutlook(*asPlanned)));
        QCOMPARE(asPlanned->minimumLbs, met.fuel.alternateFuelLbs + met.fuel.reserveFuelLbs);
        QVERIFY(asPlanned->atLandingLbs >= asPlanned->minimumLbs);
        st.fuelTotalLbs -= 200;
        const auto less = fuelOutlook(met, progress, st);
        QCOMPARE(less->atLandingLbs, asPlanned->atLandingLbs - 200);
        QVERIFY(describeFuelOutlook(*less).startsWith("-"));

        // The arrival from here: the landing weight follows the fuel, the report of now counts
        XPlaneAircraftState high = st;
        high.grossWeightLbs = 7000 + st.fuelTotalLbs;
        const auto calm = arrivalBrief(m, in, met, progress, high, {});
        QVERIFY(calm && calm->landing && calm->landing->hasFigures());
        QCOMPARE(calm->weightLbs, 7000 + less->atLandingLbs);
        QCOMPARE(calm->landing->inputWeightLbs, calm->weightLbs);
        QVERIFY(calm->descendInNm);
        const double needed = progress.distanceRemainingNm - *calm->descendInNm;
        QVERIFY2(std::abs(needed - met.path.descentNm * 35000.0 / met.path.cruiseFt) < 2.0, qPrintable(QString::number(needed)));
        QVERIFY2(describeDescent(*calm).startsWith("Descend in "), qPrintable(describeDescent(*calm)));
        QVERIFY2(describeLanding(*calm).startsWith("LFMN") && describeLanding(*calm).contains(QString("VREF %1").arg(calm->landing->vrefKias)), qPrintable(describeLanding(*calm)));
        RouteProgress close = progress;
        close.distanceRemainingNm = 60.0;
        QVERIFY(describeDescent(*arrivalBrief(m, in, met, close, high, {})).startsWith("Descend now, "));
        high.verticalSpeedFpm = -2000;
        QVERIFY(describeDescent(*arrivalBrief(m, in, met, close, high, {})).startsWith("Descent: "));
        high.altitudeMslFt = 1500;
        QCOMPARE(describeDescent(*arrivalBrief(m, in, met, close, high, {})), QString());
        Airport withRunway = arr;
        Runway runway;
        runway.leIdent = "09";
        runway.heIdent = "27";
        runway.lengthFt = 9000;
        withRunway.runways = {runway};
        MissionInputs there = in;
        there.arr = &withRunway;
        Mission planned = m;
        planned.arrivalRunway = "09";
        StationWeather west;
        west.icao = "LFMN";
        west.metarRaw = "LFMN 151200Z 27008KT 9999 RA SCT040 12/08 Q1013";
        west.windDirDegTrue = 270;
        west.windSpeedKts = 8;
        west.tempC = 12;
        const auto windy = arrivalBrief(planned, there, met, progress, high, west);
        QCOMPARE(windy->betterRunway, QString("27"));
        QVERIFY2(describeLanding(*windy).contains("tailwind 8 kt") && describeLanding(*windy).endsWith("wind favours 27"), qPrintable(describeLanding(*windy)));
        // Wet, with a tailwind
        QVERIFY2(windy->landing->hasFigures() && windy->landing->planningDistanceFt > calm->landing->planningDistanceFt,
                 qPrintable(QString("%1 against %2 ft %3").arg(windy->landing->planningDistanceFt).arg(calm->landing->planningDistanceFt).arg(windy->landing->limitReason)));

        st.onGround = true;
        QVERIFY(!arrivalBrief(m, in, met, progress, st, {}));
        QVERIFY(!fuelOutlook(met, progress, st));

        // Point by point: flown on time but with 100 lb less, then with NEAR left out
        const QList<NavLogRow> plan = buildNavLog(m, in, met);
        const QList<RouteNode> route = buildRouteNodes(&m, &dep, &arr);
        constexpr qint64 kTakeoff = 1000000;
        const auto fly = [&](const QList<int>& over, double upToMinutes) {
            QList<TrackPoint> track;
            for (int k = 1; k < over.size(); ++k) {
                const RouteNode &a = route[over[k - 1]], &b = route[over[k]];
                const NavLogRow &from = plan[over[k - 1]], &to = plan[over[k]];
                for (double minute = from.minutes; minute < to.minutes + (k + 1 == over.size() ? 2.0 : 0.0); minute += 0.25) {
                    if (minute > upToMinutes) break;
                    const double part = std::min(1.0, (minute - from.minutes) / (to.minutes - from.minutes));
                    TrackPoint p;
                    p.latitude = a.latitude + (b.latitude - a.latitude) * part;
                    p.longitude = a.longitude + (b.longitude - a.longitude) * part;
                    p.groundSpeedKts = part >= 1.0 ? 20.0 : 400.0;
                    p.epochSec = kTakeoff + std::llround(minute * 60.0);
                    p.fuelLbs = from.fuelLbs + (to.fuelLbs - from.fuelLbs) * part - 100.0;
                    track << p;
                }
            }
            return track;
        };
        QVERIFY(followNavLog(plan, route, {}, kTakeoff).isEmpty());
        const QList<FlownPoint> half = followNavLog(plan, route, fly({0, 1, 2, 3}, plan[2].minutes + 5), kTakeoff);
        QCOMPARE(half.size(), 4);
        QVERIFY(half[1].passed && half[2].passed && !half[3].passed);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(std::abs(half[i].minutes - plan[i].minutes) <= 1);
            QVERIFY2(std::abs(half[i].fuelLbs - plan[i].fuelLbs + 100) <= 25, qPrintable(QString::number(half[i].fuelLbs)));
        }
        const QList<FlownPoint> before = followNavLog(plan, route, fly({0, 1, 2, 3}, plan[2].minutes - 3), kTakeoff);
        QVERIFY(!before[2].passed);
        // The same for the window in the cockpit
        XPlaneAircraftState air = st;
        air.onGround = false;
        air.latitude = route[2].latitude + 0.5;
        air.longitude = route[2].longitude;
        const RouteProgress near = computeRouteProgress(air, &m, &dep, &arr, &ac);
        const QStringList lines = cockpitFlightLines(near, plan, before, fuelOutlook(met, near, air), air);
        QCOMPARE(lines.size(), 2);
        QVERIFY2(QRegularExpression("^Next MID: \\d+ NM, \\d+ min \\((on time|1 min (late|early))\\)   \\|   Then LFMN$").match(lines[0]).hasMatch(), qPrintable(lines[0]));
        QVERIFY2(lines[1].startsWith(QString("Fuel %1 lb: ").arg(std::lround(air.fuelTotalLbs))), qPrintable(lines[1]));
        QVERIFY(cockpitFlightLines(near, plan, before, {}, st).isEmpty()); // on the ground
        const QList<FlownPoint> all = followNavLog(plan, route, fly({0, 2, 3}, 1e6), kTakeoff);
        QVERIFY(all[2].passed && all[3].passed);
        QVERIFY(std::abs(all[3].minutes - plan[3].minutes) <= 1);
        const DebriefSection section = navLogSection(plan, all);
        QCOMPARE(section.rows.last().item, QString("LFMN"));
        QVERIFY(section.rows.last().difference.endsWith(" LB"));
        // A detour around MID: it was not flown
        QList<RouteNode> aside = route;
        aside[2].longitude += 3.0;
        const QList<FlownPoint> detour = followNavLog(plan, aside, fly({0, 1, 2, 3}, 1e6), kTakeoff);
        QVERIFY(detour[2].skipped && !detour[2].passed && detour[3].passed);

        // An entered time counts, longer or shorter
        in.tables = &m_example;
        for (const int minutes : {60, 200}) {
            m.estimatedFlightMinutes = minutes;
            const MissionMetrics met = computeMissionMetrics(m, in);
            const QList<NavLogRow> log = buildNavLog(m, in, met);
            QCOMPARE(log.last().minutes, minutes);
            QVERIFY(std::abs(log.last().fuelLbs - (log.first().fuelLbs - met.fuel.tripFuelLbs)) <= 1);
        }
    }

    // ---- Missions -------------------------------------------------------------------------------
    void missionUsesTheTablesOnlyWhenThereAreSome() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Airport alt = airport("LFML", 43.4367, 5.2150, 74, 11483);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.id = "msn";
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.alternateAirportId = alt.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        StationWeather wx;
        wx.icao = "LFPB";
        wx.tempC = 30;
        wx.qnhHpa = 1000;
        m.weather.stations = {wx};

        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.alt = &alt;
        in.ac = &ac;
        const MissionMetrics without = computeMissionMetrics(m, in);
        QVERIFY(!without.hasPerformanceTables);
        QVERIFY(!without.flightProfile);
        QVERIFY(!without.takeoff);
        QVERIFY(!without.wb.available);
        QCOMPARE(without.fuel.sourceLabel, QString("Category Est."));
        QVERIFY(!buildPlainTextBriefing(m, in, without).contains("V-SPEEDS"));

        in.tables = &m_example;
        const MissionMetrics with = computeMissionMetrics(m, in);
        QVERIFY(with.hasPerformanceTables);
        QVERIFY(with.flightProfile && with.flightProfile->valid);
        QCOMPARE(with.flightProfile->cruiseAltitudeFt, m_example.defaultCruiseAltitude(with.distanceNm));
        QCOMPARE(with.estimatedMinutes, with.flightProfile->totalFlightMin + with.fuel.routing.minutes);
        QCOMPARE(with.fuel.sourceLabel, QString("Perf. Tables"));
        QCOMPARE(with.fuel.tripFuelLbs, with.flightProfile->tripFuelLbs + with.fuel.routing.fuelLbs);
        const auto routeAlert = [](const MissionMetrics& x) {
            return std::any_of(x.alerts.cbegin(), x.alerts.cend(), [](const MissionAlert& a) { return a.title == "FUEL WITHOUT A ROUTE"; });
        };
        // The straight line and 10 %, and 10 minutes for the departure and the approach
        QCOMPARE(with.fuel.routing.extraNm, qRound(with.distanceNm * 0.1));
        QVERIFY(with.fuel.routing.minutes > kProcedureMinutes && with.fuel.routing.fuelLbs > 0);
        QVERIFY(routeAlert(with) && buildPlainTextBriefing(m, in, with).contains("MORE THAN THE STRAIGHT LINE"));
        // The route gives its real distance; the departure and the approach still come on top of it
        Mission routed = m;
        routed.proposedRoute.hasRoute = true;
        routed.proposedRoute.cruisingAltFt = with.cruiseAltitudeFt;
        routed.proposedRoute.routeDistanceNm = with.distanceNm * 13 / 10;
        const MissionMetrics onRoute = computeMissionMetrics(routed, in);
        QCOMPARE(onRoute.fuel.routing.extraNm, 0);
        QCOMPARE(onRoute.fuel.routing.minutes, kProcedureMinutes);
        QVERIFY(onRoute.fuel.totalRequiredLbs > with.fuel.totalRequiredLbs && !routeAlert(onRoute));
        // The arrival changed after that: the old route gives neither the distance nor the way
        routed.proposedRoute.departureIdent = "LFPB";
        routed.proposedRoute.destinationIdent = "LFMN";
        QVERIFY(routeFitsAirports(routed.proposedRoute, &dep, &arr) && !routeFitsAirports(routed.proposedRoute, &dep, &alt));
        MissionInputs changed = in;
        changed.arr = &alt;
        const MissionMetrics other = computeMissionMetrics(routed, changed);
        QVERIFY(!other.distanceFromRoute && !routeAlert(other));
        QCOMPARE(other.distanceNm, calculateDistanceNm(dep, alt));
        QVERIFY(std::any_of(other.alerts.cbegin(), other.alerts.cend(), [](const MissionAlert& a) {
            return a.title == "ROUTE IS FOR OTHER AIRPORTS" && a.level == AlertLevel::Danger;
        }));
        // An airport that Little Navmap calls something else, at the same place
        routed.proposedRoute.destinationIdent.clear();
        routed.proposedRoute.waypoints = {RouteWaypoint{"LFPB", "", "AIRPORT", "", 48.9694, 2.4414, 218},
                                          RouteWaypoint{"NCE", "", "AIRPORT", "", 43.66, 7.21, 12}};
        QVERIFY(routeFitsAirports(routed.proposedRoute, &dep, &arr) && !routeFitsAirports(routed.proposedRoute, &arr, &dep));
        QCOMPARE(buildRouteNodes(&routed, &dep, &alt).last().ident, QString("LFML"));
        // Extra fuel is carried to the landing, and a release signed without it is no longer valid
        Mission extra = m;
        extra.extraFuelLbs = 300;
        const MissionMetrics more = computeMissionMetrics(extra, in);
        QVERIFY(more.fuel.totalRequiredLbs >= with.fuel.totalRequiredLbs + 300);
        QVERIFY(more.wb.landing.weightLbs >= with.wb.landing.weightLbs + 300);
        QVERIFY(dispatchFingerprint(extra) != dispatchFingerprint(m));
        // The estimate for the category has the minutes of the departure and the approach in it already
        QCOMPARE(without.fuel.routing.extraNm, with.fuel.routing.extraNm);
        QVERIFY(!without.fuel.routing.procedures && with.fuel.routing.procedures);
        QVERIFY(!describeRouting(without.fuel.routing).contains("APPROACH"));
        QCOMPARE(with.fuel.usableFuelLbs, 4200);
        QCOMPARE(with.fuel.mtowLbs, 12500); // weights of the file, none were entered
        QVERIFY(with.fuel.alternateFuelLbs > 0);
        QVERIFY(with.takeoff && with.takeoff->valid);
        QCOMPARE(with.takeoff->inputOatC, 30); // from the METAR
        QVERIFY(with.takeoff->inputPressureAltFt > 218 + 300);
        const QString text = buildPlainTextBriefing(m, in, with);
        QVERIFY(text.contains("V-SPEEDS"));
        QVERIFY(text.contains("EXAMPLE LIGHT JET"));

        // The cruise level of a flight plan goes before the one for the distance.
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.cruisingAltFt = 31000;
        QCOMPARE(computeMissionMetrics(m, in).flightProfile->cruiseAltitudeFt, 31000);

        // Too hot for the chart: a danger, not a field length.
        m.weather.stations[0].tempC = 44;
        const MissionMetrics hot = computeMissionMetrics(m, in);
        QVERIFY(hot.takeoff->outOfChart);
        QVERIFY(std::any_of(hot.alerts.begin(), hot.alerts.end(), [](const MissionAlert& a) {
            return a.level == AlertLevel::Danger && a.title.contains("OUTSIDE CHART");
        }));
    }

    void fuelCoversALongerTimeAndALocalFlight() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9843);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9711);
        const Aircraft ac = exampleAircraft();
        Mission m;
        m.id = "msn";
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        in.tables = &m_example;
        const MissionMetrics normal = computeMissionMetrics(m, in);
        m.estimatedFlightMinutes = normal.estimatedMinutes + 30;
        const MissionMetrics longer = computeMissionMetrics(m, in);
        QVERIFY(qAbs(longer.fuel.routing.enteredMinutes - 30) <= 1);
        QVERIFY(longer.fuel.tripFuelLbs >= normal.fuel.tripFuelLbs + longer.flightProfile->cruiseFuelFlowLph * 0.45);
        QVERIFY(describeRouting(longer.fuel.routing).contains("FOR THE ENTERED TIME"));
        m.estimatedFlightMinutes = normal.estimatedMinutes - 20; // hope is no reason to take less
        QCOMPARE(computeMissionMetrics(m, in).fuel.totalRequiredLbs, normal.fuel.totalRequiredLbs);

        // Around the field: nothing to work with, then the entered time
        in.arr = &dep;
        m.arrivalAirportId = dep.id;
        m.estimatedFlightMinutes = std::nullopt;
        const MissionMetrics unknown = computeMissionMetrics(m, in);
        QVERIFY(!unknown.fuel.available);
        QVERIFY(std::any_of(unknown.alerts.cbegin(), unknown.alerts.cend(), [](const MissionAlert& a) { return a.detail.contains("enter the flight time"); }));
        m.estimatedFlightMinutes = 60;
        const MissionMetrics local = computeMissionMetrics(m, in);
        QCOMPARE(local.estimatedMinutes, 60);
        QVERIFY(local.fuel.available && !local.fuel.isCategoryEstimate && local.wb.available);
        QVERIFY(local.fuel.tripFuelLbs > local.flightProfile->cruiseFuelFlowLph / 2);
        in.tables = nullptr;
        const MissionMetrics estimate = computeMissionMetrics(m, in);
        QVERIFY(estimate.fuel.available && estimate.fuel.isCategoryEstimate && estimate.fuel.tripFuelLbs > 0);
    }

    // ---- Which value is used: the tail's, else the aircraft file's, else an estimate -------------------
    void tailValueGoesBeforeTheFile() {
        Aircraft ac = exampleAircraft(); // cruise 390, 6 PAX, 900 kg entered for the tail
        ac.wb.mtowLbs = 12000;
        const ResolvedAircraft r = resolveAircraft(ac, &m_example);
        QCOMPARE(r.aircraft.cruiseSpeedKts, 390);
        QCOMPARE(r.sources.cruiseSpeedKts, ValueSource::Tail);
        QCOMPARE(r.aircraft.maxPassengers, 6);
        QCOMPARE(r.aircraft.maxPayloadKg, 900.0);
        QCOMPARE(r.aircraft.wb.mtowLbs, 12000);
        QCOMPARE(r.sources.mtowLbs, ValueSource::Tail);
        // Each weight on its own: the others come from the file.
        QCOMPARE(r.aircraft.wb.bowLbs, 7600);
        QCOMPARE(r.sources.bowLbs, ValueSource::File);
        QCOMPARE(r.aircraft.wb.mzfwLbs, 9800);
        QCOMPARE(effectiveWeightSpec(ac, &m_example).mtowLbs, 12000);
        QCOMPARE(effectiveWeightSpec(ac, &m_example).mlwLbs, 11600);
    }

    void fileFillsWhatTheTailLeavesAtZero() {
        Aircraft ac;
        ac.icaoType = "EXLJ";
        ac.model = "Example Light Jet";
        const ResolvedAircraft r = resolveAircraft(ac, &m_example);
        QCOMPARE(r.aircraft.category, QString("Very Light Jet"));
        QCOMPARE(r.sources.category, ValueSource::File);
        QCOMPARE(r.aircraft.maxPassengers, 4);
        QCOMPARE(kgToLbs(r.aircraft.maxPayloadKg), 1300);
        QCOMPARE(r.sources.maxPayloadKg, ValueSource::File);
        QCOMPARE(r.aircraft.cruiseSpeedKts, 340);
        QCOMPARE(r.aircraft.maxRangeNm, 1150);
        QCOMPARE(r.aircraft.minRunwayFt, 3000);
        QCOMPARE(r.aircraft.limits.maxCrosswindKts, 25);
        QCOMPARE(r.sources.maxCrosswindKts, ValueSource::File);
        QCOMPARE(r.aircraft.wb.mtowLbs, 12500);
    }

    void payloadWithoutFigureIsAnEstimate() {
        PerformanceTables t = m_example;
        t.maxPayloadLbs = 0;
        t.cruiseKtas = 0;
        Aircraft ac;
        ac.icaoType = "EXLJ";
        const ResolvedAircraft r = resolveAircraft(ac, &t);
        QCOMPARE(kgToLbs(r.aircraft.maxPayloadKg), 9800 - 7600);
        QCOMPARE(r.sources.maxPayloadKg, ValueSource::Estimate);
        // Without cruiseKtas: the fastest of the first cruise mode at its highest level, still from the file.
        QVERIFY(r.aircraft.cruiseSpeedKts > 0);
        QCOMPARE(r.sources.cruiseSpeedKts, ValueSource::File);
    }

    void withoutFileTheCategoryGivesEstimates() {
        Aircraft ac;
        ac.category = "Turboprop";
        const ResolvedAircraft r = resolveAircraft(ac, nullptr);
        QCOMPARE(r.sources.category, ValueSource::Tail);
        QCOMPARE(r.sources.maxPassengers, ValueSource::Estimate);
        QCOMPARE(r.sources.maxPayloadKg, ValueSource::Estimate);
        QCOMPARE(r.aircraft.cruiseSpeedKts, 270);
        QCOMPARE(r.sources.maxCrosswindKts, ValueSource::None); // the common planning limit applies
        QCOMPARE(r.aircraft.limits.maxCrosswindKts, 0);
        QCOMPARE(r.aircraft.wb.mtowLbs, 0);
    }

    void capacityAlertsUseTheFileAndNameEstimates() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9000);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9000);
        Aircraft ac;
        ac.id = "ac-file";
        ac.tailNumber = "F-FILE";
        ac.icaoType = "EXLJ";
        ac.model = "Example Light Jet";
        Mission m;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        Passenger heavy;
        heavy.weightKg = 130;
        for (int i = 0; i < 5; ++i) m.passengers.append(heavy); // 5 PAX, 650 kg
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        in.tables = &m_example;
        const auto alert = [](const MissionMetrics& met, const QString& title) -> QString {
            for (const MissionAlert& a : met.alerts) if (a.title.startsWith(title)) return a.detail;
            return {};
        };

        // Limits from the file: 4 PAX and 1300 lb (590 kg).
        const MissionMetrics met = computeMissionMetrics(m, in);
        QVERIFY2(alert(met, "PAX CAPACITY EXCEEDED").contains("is 4 PAX."), qPrintable(alert(met, "PAX CAPACITY EXCEEDED")));
        QVERIFY2(alert(met, "MAX PAYLOAD EXCEEDED").contains("(590 kg)."), qPrintable(alert(met, "MAX PAYLOAD EXCEEDED")));

        // The file without them: an estimate for the category (4 PAX for a very light jet) and MZFW - BOW (998 kg).
        PerformanceTables noLimits = m_example;
        noLimits.maxPayloadLbs = 0;
        noLimits.maxPassengers = 0;
        in.tables = &noLimits;
        const MissionMetrics est = computeMissionMetrics(m, in);
        QVERIFY(alert(est, "PAX CAPACITY EXCEEDED").contains("4 PAX, estimate"));
        QVERIFY(alert(est, "MAX PAYLOAD EXCEEDED").isEmpty());

        // A value entered for the tail goes first.
        ac.maxPassengers = 6;
        ac.maxPayloadKg = 700;
        in.tables = &m_example;
        const MissionMetrics own = computeMissionMetrics(m, in);
        QVERIFY(alert(own, "PAX CAPACITY EXCEEDED").isEmpty());
        QVERIFY(alert(own, "MAX PAYLOAD EXCEEDED").isEmpty());
    }

    // ---- Fuel: from the aircraft file, else an estimate for the category that says so -------------------
    void fuelWithoutTablesIsACategoryEstimate() {
        const Airport dep = airport("LFPB", 48.9694, 2.4414, 218, 9000);
        const Airport arr = airport("LFMN", 43.6653, 7.2150, 12, 9000);
        Aircraft ac;
        ac.id = "ac-fuel";
        ac.tailNumber = "F-FUEL";
        ac.icaoType = "EXLJ";
        ac.model = "Example Light Jet";
        Mission m;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const auto estimateAlert = [](const MissionMetrics& met) {
            return std::any_of(met.alerts.begin(), met.alerts.end(),
                               [](const MissionAlert& a) { return a.title == "FUEL IS A CATEGORY ESTIMATE"; });
        };

        const MissionMetrics none = computeMissionMetrics(m, in); // no aircraft file
        QVERIFY(none.fuel.isCategoryEstimate);
        QCOMPARE(none.fuel.usableFuelLbs, categoryFuel("").usableLbs);
        QVERIFY(estimateAlert(none));

        in.tables = &m_example;
        const MissionMetrics file = computeMissionMetrics(m, in);
        QVERIFY(!file.fuel.isCategoryEstimate);
        QCOMPARE(file.fuel.usableFuelLbs, 4200);
        QCOMPARE(file.fuel.taxiFuelLbs, 100);
        QVERIFY(!estimateAlert(file));
        QCOMPARE(file.fuel.totalRequiredGal, static_cast<int>(std::lround(file.fuel.totalRequiredLbs / 6.7)));

        // A file without climb, cruise and descent tables: its usable and taxi fuel, an estimated trip.
        PerformanceTables takeoffOnly = m_example;
        takeoffOnly.climb.clear();
        takeoffOnly.cruise.clear();
        takeoffOnly.descent.clear();
        in.tables = &takeoffOnly;
        const MissionMetrics partial = computeMissionMetrics(m, in);
        QVERIFY(partial.fuel.isCategoryEstimate);
        QCOMPARE(partial.fuel.usableFuelLbs, 4200);
        QCOMPARE(partial.fuel.taxiFuelLbs, 100);
        QVERIFY(estimateAlert(partial));

        PerformanceTables piston = m_example;
        piston.fuelType = "avgas";
        in.tables = &piston;
        const MissionMetrics avgas = computeMissionMetrics(m, in);
        QCOMPARE(avgas.fuel.totalRequiredGal, static_cast<int>(std::lround(avgas.fuel.totalRequiredLbs / 6.0)));
    }
};

QTEST_GUILESS_MAIN(PerformanceTest)
#include "tst_performance.moc"
