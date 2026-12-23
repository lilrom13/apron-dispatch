// Unit tests for the domain layer: lifecycle, runways & wind, weight & balance,
// post-flight records, logbook and maintenance.
#include "domain/AirportNotices.h"
#include "domain/Daylight.h"
#include "domain/FuelStops.h"
#include "domain/NearbyAirports.h"
#include "domain/QuickFind.h"
#include "domain/AtcFlightPlan.h"
#include "domain/SimFlight.h"
#include "domain/DepartureTimes.h"
#include "domain/OpeningHours.h"
#include "domain/Taf.h"
#include "domain/WeatherWords.h"
#include "domain/TechnicalLog.h"
#include "domain/ChartLink.h"
#include "domain/DepartureCheck.h"
#include "domain/Economy.h"
#include "domain/FlightStatistics.h"
#include "domain/Visibility.h"
#include "domain/AviationCalc.h"
#include "domain/Debrief.h"
#include "domain/FlightRecorder.h"
#include "domain/FlightTracking.h"
#include "domain/Geo.h"
#include "domain/MissionStatus.h"
#include "domain/NextStep.h"
#include "domain/PostFlight.h"
#include "domain/QrCode.h"
#include "domain/RouteWeather.h"
#include "domain/RunwayPlanning.h"
#include "domain/Scheduling.h"
#include "domain/SignificantWeather.h"
#include "domain/LittleNavmapLink.h"
#include "domain/SimBriefLink.h"
#include "domain/WeatherForecast.h"
#include "domain/WeatherLayers.h"
#include "domain/WeatherSection.h"
#include "domain/WeightBalance.h"

#include <QPoint>
#include <QTimeZone>
#include <QUrlQuery>
#include <QtTest>

using namespace apron;

namespace {

Airport makeAirport(const QString& icao, double lat, double lon, int elev = 0) {
    Airport a;
    a.id = "apt-" + icao.toLower();
    a.icao = icao;
    a.name = icao + " Test Field";
    a.city = "Test";
    a.country = "Testland";
    a.latitude = lat;
    a.longitude = lon;
    a.elevationFt = elev;
    return a;
}

Runway makeRunway(const QString& le, const QString& he, int lengthFt, double leHdg, double heHdg) {
    Runway r;
    r.leIdent = le;
    r.heIdent = he;
    r.lengthFt = lengthFt;
    r.widthFt = 148;
    r.surface = "ASP";
    r.leHeadingTrue = leHdg;
    r.heHeadingTrue = heHdg;
    return r;
}

Airport lfpb() {
    Airport a = makeAirport("LFPB", 48.9694, 2.4414, 218);
    a.runways = {makeRunway("03", "21", 7858, 26, 206), makeRunway("07", "25", 9843, 69, 249),
                 makeRunway("09", "27", 6060, 86, 266)};
    return a;
}

StationWeather wind(const QString& icao, int dir, int speed, std::optional<int> gust = std::nullopt) {
    StationWeather w;
    w.icao = icao;
    w.windDirDegTrue = dir;
    w.windSpeedKts = speed;
    w.windGustKts = gust;
    w.flightCategory = "VFR";
    return w;
}

Aircraft lightJet() {
    Aircraft ac;
    ac.id = "ac-jet";
    ac.tailNumber = "F-TEST";
    ac.icaoType = "EXLJ";
    ac.model = "Example Light Jet";
    ac.maxPassengers = 4;
    ac.maxPayloadKg = 590;
    ac.cruiseSpeedKts = 340;
    ac.maxRangeNm = 1150;
    ac.minRunwayFt = 3100;
    ac.wb.bowLbs = 5400;
    ac.wb.mtowLbs = 8700;
    ac.wb.mlwLbs = 8000;
    ac.wb.mzfwLbs = 6800;
    return ac;
}

PostFlightRecord flightRecord(const QString& off, const QString& to, const QString& ldg, const QString& on) {
    PostFlightRecord r;
    r.recorded = true;
    r.offBlockUtc = off;
    r.takeoffUtc = to;
    r.landingUtc = ldg;
    r.onBlockUtc = on;
    r.fuelOutLbs = 2000;
    r.fuelInLbs = 900;
    r.landings = 1;
    r.actualPic = "Capt. Test";
    return r;
}

} // namespace

class DomainTest : public QObject {
    Q_OBJECT

private slots:
    // ---- Mission lifecycle ------------------------------------------------------------
    void statusStringsRoundTrip() {
        for (MissionStatus s : allMissionStatuses()) {
            QVERIFY((missionStatusFromString(toString(s))) == (std::optional<MissionStatus>(s)));
        }
        QVERIFY((missionStatusFromString("in flight")) == (std::optional<MissionStatus>(MissionStatus::InFlight)));
        QVERIFY((missionStatusFromString("InFlight")) == (std::optional<MissionStatus>(MissionStatus::InFlight)));
        QVERIFY(!missionStatusFromString("Teleported").has_value());
    }

    void transitionsFollowLifecycle() {
        QVERIFY(canTransition(MissionStatus::Draft, MissionStatus::Scheduled));
        QVERIFY(canTransition(MissionStatus::Scheduled, MissionStatus::Briefed));
        QVERIFY(canTransition(MissionStatus::Briefed, MissionStatus::Released));
        QVERIFY(canTransition(MissionStatus::Released, MissionStatus::InFlight));
        QVERIFY(canTransition(MissionStatus::InFlight, MissionStatus::Completed));
        // No skipping the briefing, no leaving Completed, Cancelled only goes back to Draft.
        QVERIFY(!canTransition(MissionStatus::Draft, MissionStatus::Released));
        QVERIFY(!canTransition(MissionStatus::Scheduled, MissionStatus::InFlight));
        QVERIFY(allowedTransitions(MissionStatus::Completed).isEmpty());
        QVERIFY((allowedTransitions(MissionStatus::Cancelled)) == (QList<MissionStatus>{MissionStatus::Draft}));
        QVERIFY(isSignedStatus(MissionStatus::Released));
        QVERIFY(!isSignedStatus(MissionStatus::Scheduled));
    }

    // ---- Formatting & time ------------------------------------------------------------
    void coordinateRoundsToWholeMinutes() {
        QCOMPARE(formatCoordinate(45.99999, true), QString("46°00'N"));
        QCOMPARE(formatCoordinate(-2.5, false), QString("002°30'W"));
    }

    void utcParsingConvertsOffsets() {
        const QDateTime z = parseUtcDateTime("2026-12-15T10:00Z");
        const QDateTime offset = parseUtcDateTime("2026-12-15T12:00+02:00");
        const QDateTime naive = parseUtcDateTime("2026-12-15T10:00");
        QVERIFY(z.isValid() && offset.isValid() && naive.isValid());
        QCOMPARE(offset, z);
        QCOMPARE(naive, z);
        QCOMPARE(naive.toUTC().time().hour(), 10);
        QVERIFY(!parseUtcDateTime("not a date").isValid());
    }

    void pressureAltitudeAndIsa() {
        QCOMPARE(qRound(geo::pressureAltitudeFt(0, 1013.25)), 0);
        const double pa = geo::pressureAltitudeFt(1000, 1003.25); // 10 hPa below standard
        QVERIFY(pa > 1250 && pa < 1300);
        QCOMPARE(qRound(geo::isaTempC(0)), 15);
        QCOMPARE(qRound(geo::isaTempC(5000)), 5);
        QCOMPARE(geo::isaTempC(39000), -56.5); // constant above the tropopause
        QCOMPARE(geo::isaTempC(45000), -56.5);
    }

    // ---- Runways & wind -----------------------------------------------------------------
    void runwayIdentNormalization() {
        QCOMPARE(normalizeRunwayIdent("RW27"), QString("27"));
        QCOMPARE(normalizeRunwayIdent("rwy 9l"), QString("09L"));
        QCOMPARE(normalizeRunwayIdent(" 27R "), QString("27R"));
    }

    void windComponentsHeadAndCross() {
        const WindComponents head = windComponents(270, 270, 20);
        QCOMPARE(head.headwindKts, 20);
        QCOMPARE(head.crosswindKts, 0);

        const WindComponents cross = windComponents(270, 360, 20);
        QCOMPARE(cross.headwindKts, 0);
        QCOMPARE(cross.crosswindKts, 20);
        QVERIFY(cross.fromRight);

        const WindComponents tail = windComponents(270, 90, 10);
        QCOMPARE(tail.tailwindKts(), 10);
    }

    void runwayEndsUseHeadingsAndSkipClosed() {
        Airport a = lfpb();
        a.runways[2].closed = true;
        const QList<RunwayEnd> ends = runwayEnds(a);
        QCOMPARE(ends.size(), 4);
        const auto rw25 = findRunwayEnd(a, "RW25");
        QVERIFY(rw25.has_value());
        QCOMPARE(qRound(rw25->headingTrue), 249);
        QCOMPARE(rw25->lengthFt, 9843);
        QVERIFY(!findRunwayEnd(a, "27").has_value()); // closed
        QCOMPARE(longestRunwayFt(a), std::optional<int>(9843));
    }

    void runwayHeadingEstimatedFromIdentWhenMissing() {
        Airport a = makeAirport("XTST", 0, 0);
        a.runways = {makeRunway("09", "27", 5000, -1, -1)};
        const auto e = findRunwayEnd(a, "27");
        QVERIFY(e.has_value());
        QVERIFY(e->headingEstimated);
        QCOMPARE(qRound(e->headingTrue), 270);
    }

    void runwaySelectionTieGoesToLongerRunway() {
        // 260/15: both 25 and 27 give 15 kt of headwind after rounding; the longer 25 wins.
        const StationWeather w = wind("LFPB", 260, 15);
        const RunwaySelection s = selectRunway(lfpb(), "", "", &w);
        QCOMPARE(s.end->ident, QString("25"));
    }

    void runwaySelectionPrefersPavement() {
        for (const char* paved : {"ASP", "ASPH-G", "CON", "PEM", "Asphalt", "", "XYZ"}) QVERIFY2(isPavedRunway(paved), paved);
        for (const char* soft : {"GRS", "Grass", "TURF", "GRVL", "Gravel", "DIRT", "UNPAVED GRAVEL"}) QVERIFY2(!isPavedRunway(soft), soft);
        Airport a = makeAirport("XTST", 0, 0);
        a.runways = {makeRunway("09", "27", 5000, 90, 270), makeRunway("18", "36", 6500, 180, 360)};
        a.runways[0].surface = "ASP";
        a.runways[1].surface = "GRS";
        const StationWeather north = wind("XTST", 360, 15);
        QVERIFY(QStringList({"09", "27"}).contains(selectRunway(a, "", "", &north).end->ident));
        QVERIFY(QStringList({"09", "27"}).contains(selectRunway(a, "", "", nullptr).end->ident));
        QCOMPARE(selectRunway(a, "36", "", &north).end->ident, QString("36")); // chosen by hand
        a.runways.removeFirst();
        QCOMPARE(selectRunway(a, "", "", &north).end->ident, QString("36")); // there is nothing else
    }

    void runwaySelectionPriority() {
        const Airport a = lfpb();
        const StationWeather w = wind("LFPB", 270, 20);

        // Planned runway beats everything.
        RunwaySelection s = selectRunway(a, "03", "25", &w);
        QVERIFY((s.source) == (RunwaySource::Planned));
        QCOMPARE(s.end->ident, QString("03"));

        // The Little Navmap plan's runway beats wind.
        s = selectRunway(a, "", "RW07", &w);
        QVERIFY((s.source) == (RunwaySource::FlightPlan));
        QCOMPARE(s.end->ident, QString("07"));

        // Best headwind: wind 270/20 -> runway 27 (266°, 20 kt) beats 25 (249°, 19 kt);
        // 25 is chosen instead when 27 is shorter than the required length.
        s = selectRunway(a, "", "", &w);
        QVERIFY((s.source) == (RunwaySource::BestWind));
        QCOMPARE(s.end->ident, QString("27"));
        s = selectRunway(a, "", "", &w, 7000);
        QCOMPARE(s.end->ident, QString("25"));

        // No wind: longest runway.
        s = selectRunway(a, "", "", nullptr);
        QVERIFY((s.source) == (RunwaySource::Longest));
        QCOMPARE(s.end->lengthFt, 9843);
    }

    // ---- Weight & balance ---------------------------------------------------------------------
    void weightBalanceConditionsAndLanding() {
        const WeightBalanceSpec spec = lightJet().wb;
        WeightBalanceInput in;
        Passenger p;
        p.fullName = "A";
        p.weightKg = 100;
        in.passengers = {p, p, p, p};
        in.baggageKg = 50;
        in.rampFuelLbs = 2400;
        in.taxiFuelLbs = 100;
        in.tripFuelLbs = 300; // short hop: landing weight stays high
        const WeightBalanceResult r = computeWeightBalance(spec, in);
        QVERIFY(r.available);
        QCOMPARE(r.paxLbs, 4 * kgToLbs(100)); // converted per passenger
        QCOMPARE(r.zeroFuel.weightLbs, spec.bowLbs + r.payloadLbs);
        QCOMPARE(r.ramp.weightLbs, r.zeroFuel.weightLbs + 2400);
        QCOMPARE(r.takeoff.weightLbs, r.ramp.weightLbs - 100);
        QCOMPARE(r.landing.weightLbs, r.takeoff.weightLbs - 300);
        // ZFW 5400 + 880 + 110 = 6390 (MZFW 6800), TOW 8690 (MTOW 8700), LDW 8390 (MLW 8000).
        QVERIFY(!r.zeroFuel.overWeight());
        QVERIFY(!r.takeoff.overWeight());
        QVERIFY(r.landing.overWeight());
        QCOMPARE(r.landing.marginLbs(), 8000 - r.landing.weightLbs);
        QVERIFY(!r.cgComputed);            // no envelope entered
    }

    void weightBalanceCgEnvelope() {
        WeightBalanceSpec spec;
        spec.bowLbs = 2000;
        spec.bowArmIn = 100.0;
        spec.mtowLbs = 3000;
        spec.mlwLbs = 3000;
        spec.fuelArmIn = 100.0;
        LoadStation front{"Front Seats", "Pax", 90.0, 400, 2};
        LoadStation rear{"Rear Seats", "Pax", 140.0, 400, 2};
        LoadStation bags{"Baggage", "Baggage", 160.0, 100, 0};
        spec.stations = {front, rear, bags};
        spec.envelope = {{2000, 95.0, 110.0}, {3000, 98.0, 110.0}};

        WeightBalanceInput in;
        Passenger p;
        p.fullName = "X";
        p.weightKg = 80;
        in.passengers = {p, p};
        in.rampFuelLbs = 300;
        WeightBalanceResult r = computeWeightBalance(spec, in);
        QVERIFY(r.cgComputed);
        QVERIFY(r.takeoff.cgArmIn.has_value());
        QVERIFY(!r.takeoff.cgOutOfLimits());

        // Four heavy passengers and full baggage push the CG aft of the limit.
        p.weightKg = 120;
        in.passengers = {p, p, p, p};
        in.baggageKg = 45;
        r = computeWeightBalance(spec, in);
        QVERIFY(r.cgComputed);
        QVERIFY(r.takeoff.cgOutOfLimits());

        // More baggage than the compartment holds: flagged on the station.
        in.baggageKg = 80;
        r = computeWeightBalance(spec, in);
        bool overloaded = false;
        for (const auto& l : r.loads) overloaded = overloaded || l.overloaded();
        QVERIFY(overloaded || !r.cgComputed);
    }

    // ---- Mission metrics --------------------------------------------------------------------
    void metricsUseRunwayDataWeatherAndWeights() {
        Airport dep = lfpb();
        Airport arr = makeAirport("LSZS", 46.5341, 9.8841, 5600);
        arr.runways = {makeRunway("03", "21", 5905, 29, 209)};
        Aircraft ac = lightJet();

        Mission m;
        m.id = "msn-1";
        m.missionCode = "VA-TEST-001";
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.departureDateTimeUtc = "2026-12-20T09:00";
        m.status = MissionStatus::Scheduled;
        m.arrivalRunway = "21";
        m.weather.fetchedAtUtc = "2026-12-20T08:00Z";
        StationWeather depWx = wind("LFPB", 250, 12);
        depWx.tempC = 30;
        depWx.qnhHpa = 1000;
        StationWeather arrWx = wind("LSZS", 30, 30); // straight tailwind on 21
        m.weather.stations = {depWx, arrWx};

        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const MissionMetrics met = computeMissionMetrics(m, in);

        QVERIFY(met.depRunway.end.has_value());
        QVERIFY((met.depRunway.source) == (RunwaySource::BestWind));
        QCOMPARE(met.arrRunway.end->ident, QString("21"));
        QVERIFY((met.arrRunway.source) == (RunwaySource::Planned));
        QVERIFY(met.arrRunway.wind.has_value());
        QVERIFY(met.arrRunway.wind->tailwindKts() >= 29);

        // METAR temperature and QNH give the takeoff conditions.
        QVERIFY(met.takeoffConditions.tempFromMetar);
        QCOMPARE(met.takeoffConditions.oatC, 30);
        QVERIFY(met.takeoffConditions.pressureAltFt > 218 + 300);

        bool tailwindAlert = false;
        for (const auto& a : met.alerts) tailwindAlert = tailwindAlert || a.title.contains("TAILWIND");
        QVERIFY(tailwindAlert);
        QVERIFY(met.wb.available);
    }

    void unknownPlannedRunwayWarns() {
        Airport dep = lfpb();
        Airport arr = makeAirport("EDDP", 51.43, 12.24, 465);
        Aircraft ac = lightJet();
        Mission m;
        m.id = "msn-2";
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.departureRunway = "18";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const MissionMetrics met = computeMissionMetrics(m, in);
        bool warned = false;
        for (const auto& a : met.alerts) {
            warned = warned || (a.level == AlertLevel::Warning && a.detail.contains("18"));
        }
        QVERIFY(warned);
    }

    void fingerprintTracksPlanningFieldsOnly() {
        Mission m;
        m.missionCode = "VA-1";
        m.departureAirportId = "a";
        m.arrivalAirportId = "b";
        const QString base = dispatchFingerprint(m);

        Mission weatherOnly = m;
        weatherOnly.weather.fetchedAtUtc = "2026-01-01T00:00Z";
        weatherOnly.postFlight.recorded = true;
        weatherOnly.dispatcherName = "Someone";
        QCOMPARE(dispatchFingerprint(weatherOnly), base);

        Mission changed = m;
        changed.arrivalAirportId = "c";
        QVERIFY(dispatchFingerprint(changed) != base);
        Mission paxChanged = m;
        Passenger p;
        p.fullName = "New Pax";
        paxChanged.passengers = {p};
        QVERIFY(dispatchFingerprint(paxChanged) != base);
    }

    void signOffBlockHasNoInventedNames() {
        Mission m;
        m.status = MissionStatus::Briefed;
        const SignOffBlock b = signOffBlock(m, "2026-12-15 10:00Z");
        QVERIFY(b.isSigned);
        QCOMPARE(b.dispatcher, QString("NOT RECORDED"));
        QCOMPARE(b.releaseCode, QString("NOT ISSUED"));
    }

    // ---- Post-flight, logbook, maintenance ------------------------------------------------------
    void postFlightDurationsAndValidation() {
        PostFlightRecord r = flightRecord("2026-12-15T10:00", "2026-12-15T10:12", "2026-12-15T11:30", "2026-12-15T11:38");
        QCOMPARE(blockMinutes(r), std::optional<int>(98));
        QCOMPARE(airborneMinutes(r), std::optional<int>(78));
        QCOMPARE(fuelUsedLbs(r), 1100);
        QVERIFY(validatePostFlight(r).isEmpty());

        PostFlightRecord bad = r;
        bad.onBlockUtc = "2026-12-15T09:00";
        bad.fuelInLbs = 3000;
        bad.actualPic.clear();
        QVERIFY(validatePostFlight(bad).size() >= 3);
        QVERIFY(!blockMinutes(bad).has_value());

        PostFlightRecord overnight = flightRecord("2026-12-15T23:30", "", "", "2026-12-16T01:00");
        QCOMPARE(blockMinutes(overnight), std::optional<int>(90));
        QVERIFY(!airborneMinutes(overnight).has_value());
    }

    void logbookAndAirframeTotals() {
        AppData data;
        Airport a = makeAirport("LFPB", 48.97, 2.44);
        Airport b = makeAirport("EGLF", 51.27, -0.77);
        data.airports = {a, b};
        Aircraft ac = lightJet();
        ac.baseAirframeHours = 1000.0;
        ac.baseCycles = 800;
        data.aircraft = {ac};

        Mission done;
        done.id = "m-done";
        done.missionCode = "VA-DONE";
        done.status = MissionStatus::Completed;
        done.departureAirportId = a.id;
        done.arrivalAirportId = b.id;
        done.aircraftId = ac.id;
        done.postFlight = flightRecord("2026-12-10T08:00", "2026-12-10T08:10", "2026-12-10T09:10", "2026-12-10T09:15");
        done.postFlight.actualSic = "F/O Test";
        done.postFlight.landings = 2;

        Mission notDone = done;
        notDone.id = "m-open";
        notDone.status = MissionStatus::Released;
        data.missions = {done, notDone};

        const QList<LogbookEntry> log = buildLogbook(data);
        QCOMPARE(log.size(), 2); // PIC + SIC of the completed flight only
        QCOMPARE(log[0].departureIcao, QString("LFPB"));
        // Two flights of a day: the later one comes first, whatever its code is
        Mission evening = done;
        evening.id = "m-evening";
        evening.missionCode = "VA-ADDED";
        evening.postFlight = flightRecord("2026-12-10T18:00", "2026-12-10T18:10", "2026-12-10T19:10", "2026-12-10T19:15");
        AppData twice = data;
        twice.missions << evening;
        QCOMPARE(buildLogbook(twice).first().missionCode, QString("VA-ADDED"));
        for (const LogbookEntry& e : buildLogbook(twice)) {
            if (e.missionCode != "VA-ADDED") continue;
            QCOMPARE(e.nightMinutes, 75);
            QCOMPARE(e.nightLandings, e.role == "PIC" ? 1 : 0);
        }
        QVERIFY(log[0].nightMinutes == 0 && log[0].nightLandings == 0);
        QCOMPARE(pilotTotals(buildLogbook(twice)).first().nightMinutes, 75);

        const QList<PilotTotals> totals = pilotTotals(log);
        QCOMPARE(totals.size(), 2);
        for (const auto& t : totals) {
            QCOMPARE(t.flights, 1);
            QCOMPARE(t.blockMinutes, 75);
        }

        const AirframeTotals af = airframeTotals(ac, data.missions);
        QCOMPARE(af.trackedFlights, 1);
        QCOMPARE(af.cycles, 802);
        QVERIFY(qAbs(af.hours - 1001.0) < 0.01);
    }

    void weatherFetchTimestamps() {
        QCOMPARE(formatAgeMinutes(0), QString("JUST NOW"));
        QCOMPARE(formatAgeMinutes(12), QString("12 MIN"));
        QCOMPARE(formatAgeMinutes(125), QString("2 H 05 MIN"));
        QCOMPARE(formatAgeMinutes(3 * 24 * 60 + 5), QString("3 DAYS"));
        QCOMPARE(formatAgeAgo(0), QString("JUST NOW"));
        QCOMPARE(formatAgeAgo(12), QString("12 MIN AGO"));

        const QDateTime now(QDate(2026, 12, 15), QTime(10, 0), QTimeZone::utc());
        WeatherBriefing wx;
        QCOMPARE(weatherFetchStamp(wx, now), QString("NOT FETCHED"));
        QVERIFY(!weatherAgeMinutes(wx, now).has_value());

        StationWeather st;
        st.icao = "LFPB";
        st.observedUtc = "2026-12-15T07:30:00Z";
        wx.stations << st;
        wx.fetchedAtUtc = "2026-12-15T09:48:00Z";
        QCOMPARE(*weatherAgeMinutes(wx, now), 12);
        QCOMPARE(weatherFetchStamp(wx, now), QString("FETCHED 2026-12-15 09:48Z (12 MIN AGO)"));
        QVERIFY(!isWeatherStale(wx, now));
        QCOMPARE(metarObservedLabel(st), QString("07:30Z"));
        QCOMPARE(weatherFetchShort(wx, now), QString("09:48Z, 12 MIN AGO"));
        wx.source = "X-Plane real weather, 15 Dec 2026 04:45Z";
        QCOMPARE(weatherFetchShort(wx, now), QString("09:48Z, 12 MIN AGO (X-PLANE)"));
        QVERIFY(weatherFetchStamp(wx, now).endsWith("FROM X-PLANE REAL WEATHER, 15 DEC 2026 04:45Z"));
        wx.source.clear();
        const QDateTime nextDay = now.addDays(1);
        QCOMPARE(weatherFetchShort(wx, nextDay), QString("2026-12-15 09:48Z, 24 H 12 MIN AGO"));

        wx.fetchedAtUtc = "2026-12-15T08:00:00Z"; // 120 min old
        QVERIFY(isWeatherStale(wx, now));
        QCOMPARE(weatherFetchStamp(wx, now), QString("FETCHED 2026-12-15 08:00Z (2 H 00 MIN AGO)"));

        wx.fetchedAtUtc = "2026-12-15T10:00:30Z"; // clock skew: never negative
        QCOMPARE(*weatherAgeMinutes(wx, now), 0);
        QCOMPARE(weatherFetchStamp(wx, now), QString("FETCHED 2026-12-15 10:00Z (JUST NOW)"));
    }

    // Reads the code back the way a phone does: format, mask, zigzag, error check, text.
    static QByteArray readQrCode(const QrCode& qr) {
        const int n = qr.size;
        const int version = (n - 17) / 4;
        int format = 0;
        const QList<QPoint> places = {{8, 0}, {8, 1}, {8, 2}, {8, 3}, {8, 4}, {8, 5}, {8, 7}, {8, 8},
                                      {7, 8}, {5, 8}, {4, 8}, {3, 8}, {2, 8}, {1, 8}, {0, 8}};
        for (int i = 0; i < 15; ++i) format |= qr.dark(places[i].x(), places[i].y()) << i;
        // The eight strings of the standard for level L, masks 0 to 7
        const QList<int> known = {0x77C4, 0x72F3, 0x7DAA, 0x789D, 0x662F, 0x6318, 0x6C41, 0x6976};
        const int mask = static_cast<int>(known.indexOf(format));
        if (mask < 0) return "format";
        const auto flipped = [mask](int x, int y) {
            switch (mask) {
                case 0: return (x + y) % 2 == 0;
                case 1: return y % 2 == 0;
                case 2: return x % 3 == 0;
                case 3: return (x + y) % 3 == 0;
                case 4: return (y / 2 + x / 3) % 2 == 0;
                case 5: return (x * y) % 2 + (x * y) % 3 == 0;
                case 6: return ((x * y) % 2 + (x * y) % 3) % 2 == 0;
                default: return ((x + y) % 2 + (x * y) % 3) % 2 == 0;
            }
        };
        const auto isPattern = [n, version](int x, int y) {
            if (x == 6 || y == 6) return true;
            if ((x < 9 && y < 9) || (x >= n - 8 && y < 9) || (x < 9 && y >= n - 8)) return true;
            const int a = n - 7;
            return version > 1 && std::abs(x - a) <= 2 && std::abs(y - a) <= 2;
        };
        QByteArray bytes;
        int bits = 0, count = 0;
        bool up = true;
        for (int right = n - 1; right > 0; right -= 2, up = !up) {
            if (right == 6) --right;
            for (int i = 0; i < n; ++i) {
                const int y = up ? n - 1 - i : i;
                for (int x = right; x > right - 2; --x) {
                    if (isPattern(x, y)) continue;
                    bits = bits << 1 | (qr.dark(x, y) != flipped(x, y));
                    if (++count % 8 == 0) bytes += static_cast<char>(bits & 0xFF);
                }
            }
        }
        // Without an error the polynomial is zero at each power of two of the field
        const int check = QList<int>{7, 10, 15, 20, 26}[version - 1];
        QList<int> power = {1};
        for (int i = 1; i < 255; ++i) power << ((power.last() << 1) ^ (power.last() & 0x80 ? 0x11D : 0));
        const auto times = [&power](int a, int b) { return a && b ? power[(power.indexOf(a) + power.indexOf(b)) % 255] : 0; };
        for (int i = 0; i < check; ++i) {
            int sum = 0;
            for (const char b : bytes) sum = times(sum, power[i]) ^ static_cast<quint8>(b);
            if (sum) return "error check";
        }
        const auto nibble = [&bytes](int i) { return static_cast<quint8>(bytes[i / 2]) >> (i % 2 ? 0 : 4) & 15; };
        if (nibble(0) != 4) return "mode";
        QByteArray text;
        for (int i = 0, length = nibble(1) << 4 | nibble(2); i < length; ++i) text += static_cast<char>(nibble(3 + 2 * i) << 4 | nibble(4 + 2 * i));
        return text;
    }

    void qrCodesCanBeRead() {
        for (const QByteArray& text : {QByteArray("http://192.168.1.20:8770/?code=123456"), QByteArray("a"), QByteArray(17, 'x'), QByteArray(18, 'x'),
                                       QByteArray("http://192.168.100.200:65535/?code=000000"), QByteArray(78, 'q'), QByteArray(106, '\xFF')}) {
            const auto qr = encodeQrCode(text);
            QVERIFY(qr);
            QCOMPARE(readQrCode(*qr), text);
        }
        QCOMPARE(encodeQrCode(QByteArray(17, 'x'))->size, 21);
        QCOMPARE(encodeQrCode(QByteArray(18, 'x'))->size, 25);
        QVERIFY(!encodeQrCode(QByteArray(107, 'x')));
    }

    void trackKeepsTheWholeFlight() {
        QList<TrackPoint> track;
        for (int i = 0; i < 1000; ++i) {
            TrackPoint p;
            p.epochSec = i;
            track << p;
            thinTrack(track, 100);
            QVERIFY(track.size() <= 100);
        }
        QCOMPARE(track.first().epochSec, 0);
        QCOMPARE(track.last().epochSec, 999);
        QVERIFY(std::is_sorted(track.begin(), track.end(), [](const TrackPoint& a, const TrackPoint& b) { return a.epochSec < b.epochSec; }));
    }

    void badWeatherAtTheAlternateIsAnAlert() {
        const Airport dep = lfpb(), arr = makeAirport("LFMN", 43.67, 7.21, 12), alt = makeAirport("LFML", 43.44, 5.22, 74);
        const Aircraft ac = lightJet();
        Mission m;
        m.status = MissionStatus::Scheduled;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.alt = &alt;
        in.ac = &ac;
        const auto alerts = [&](const QString& atArrival, const QString& atAlternate) {
            m.weather.stations = {wind("LFMN", 0, 0), wind("LFML", 0, 0)};
            m.weather.stations[0].flightCategory = atArrival;
            m.weather.stations[1].flightCategory = atAlternate;
            QStringList out;
            for (const MissionAlert& a : computeMissionMetrics(m, in).alerts) {
                if (a.title.contains("LIFR") || a.title.contains("IMC")) out << a.title;
            }
            return out;
        };
        QCOMPARE(alerts("VFR", "VFR"), QStringList());
        QCOMPARE(alerts("IFR", "VFR"), QStringList()); // what an alternate is for
        QCOMPARE(alerts("VFR", "IFR"), QStringList());
        QCOMPARE(alerts("VFR", "LIFR"), QStringList({"LIFR AT ALT (LFML)"}));
        QCOMPARE(alerts("IFR", "IFR"), QStringList({"IMC AT ARR AND ALT (LFMN, LFML)"}));
        QCOMPARE(alerts("LIFR", "LIFR"), QStringList({"LIFR AT ARR (LFMN)", "LIFR AT ALT (LFML)"}));
        in.alt = &arr; // the destination is no alternate
        QCOMPARE(alerts("LIFR", "VFR"), QStringList({"LIFR AT ARR (LFMN)", "IMC AT ARR WITHOUT ALTERNATE (LFMN)"}));
    }

    void maintenanceFallingDueOnTheFlightIsAnAlert() {
        const Airport dep = makeAirport("LFPB", 48.97, 2.44, 218), arr = makeAirport("LFMN", 43.67, 7.21, 12);
        Aircraft ac;
        ac.id = "ac";
        ac.tailNumber = "F-TEST";
        ac.cruiseSpeedKts = 400;
        Mission m;
        m.departureDateTimeUtc = "2026-12-20T23:30";
        m.status = MissionStatus::Scheduled;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const auto alertFor = [&](MaintenanceStatus st) {
            in.maintenance = {st};
            for (const MissionAlert& a : computeMissionMetrics(m, in).alerts) {
                if (a.title.startsWith("MAINTENANCE")) return a.title;
            }
            return QString();
        };
        MaintenanceStatus st;
        st.state = MaintenanceState::DueSoon;
        st.hoursRemaining = 0.5; // the flight takes more than an hour
        QCOMPARE(alertFor(st), QString("MAINTENANCE DUE BEFORE ARRIVAL (F-TEST)"));
        st.hoursRemaining = 5.0;
        QCOMPARE(alertFor(st), QString("MAINTENANCE DUE SOON (F-TEST)"));
        st.cyclesRemaining = 0;
        QVERIFY(alertFor(st).startsWith("MAINTENANCE DUE BEFORE"));
        st.cyclesRemaining = 1;
        st.dueDate = QDate(2026, 12, 20); // arrival is after midnight
        QVERIFY(alertFor(st).startsWith("MAINTENANCE DUE BEFORE"));
        st.dueDate = QDate(2026, 12, 21);
        QVERIFY(alertFor(st).startsWith("MAINTENANCE DUE SOON"));
        m.status = MissionStatus::Completed;
        st.dueDate = QDate(2026, 12, 1);
        QVERIFY(alertFor(st).isEmpty());
    }

    void defectsKeepTheAircraftOnTheGround() {
        const Airport dep = makeAirport("LFPB", 48.97, 2.44, 218), arr = makeAirport("LFMN", 43.67, 7.21, 12);
        Aircraft ac;
        ac.id = "ac";
        ac.tailNumber = "F-TEST";
        ac.cruiseSpeedKts = 400;
        Defect d;
        d.id = "1";
        d.reportedOn = "2026-12-18";
        d.text = "Weather radar inoperative";
        Mission m;
        m.departureDateTimeUtc = "2026-12-20T23:30"; // lands on the 21st
        m.status = MissionStatus::Scheduled;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const auto alertFor = [&](const Defect& defect) {
            ac.defects = {defect};
            for (const MissionAlert& a : computeMissionMetrics(m, in).alerts) {
                if (a.title.contains("DEFECT")) return QString("%1 %2").arg(static_cast<int>(a.level)).arg(a.title);
            }
            return QString();
        };
        const auto level = [](AlertLevel l) { return QString::number(static_cast<int>(l)) + " "; };
        QCOMPARE(alertFor(d), level(AlertLevel::Danger) + "DEFECT NOT CLEARED (F-TEST)");
        d.deferredTo = "2026-12-20";
        QCOMPARE(alertFor(d), level(AlertLevel::Danger) + "DEFECT PAST ITS DATE (F-TEST)");
        d.deferredTo = "2026-12-21";
        QCOMPARE(alertFor(d), level(AlertLevel::Info) + "DEFERRED DEFECT (F-TEST)");
        d.restriction = "Not into storms";
        QCOMPARE(alertFor(d), level(AlertLevel::Warning) + "DEFERRED DEFECT (F-TEST)");
        d.maxFlightLevel = 50;
        QCOMPARE(alertFor(d), level(AlertLevel::Danger) + "CRUISE ABOVE THE LIMIT OF A DEFECT (F-TEST)");
        QCOMPARE(defectText(d, QDate(2026, 12, 20)), QString("Weather radar inoperative | DEFERRED TO 2026-12-21 | NOT ABOVE FL050 | Not into storms"));
        const QString briefing = buildPlainTextBriefing(m, in, computeMissionMetrics(m, in));
        QVERIFY(briefing.contains("TECH LOG     : Weather radar"));
        d.fixedOn = "2026-12-19";
        QCOMPARE(alertFor(d), QString());
        QVERIFY(unfixedDefects(ac).isEmpty());
        QVERIFY(!buildPlainTextBriefing(m, in, computeMissionMetrics(m, in)).contains("TECH LOG"));
    }

    void maintenanceDueStates() {
        AirframeTotals totals;
        totals.hours = 1095.0;
        totals.cycles = 500;
        const QDate today(2026, 12, 15);

        MaintenanceItem byHours;
        byHours.id = "h";
        byHours.name = "100 h inspection";
        byHours.intervalHours = 100;
        byHours.lastDoneHours = 1000;
        QVERIFY((maintenanceStatus(byHours, totals, today).state) == (MaintenanceState::DueSoon));

        byHours.lastDoneHours = 990;
        QVERIFY((maintenanceStatus(byHours, totals, today).state) == (MaintenanceState::Overdue));

        MaintenanceItem byDate;
        byDate.id = "d";
        byDate.name = "Annual";
        byDate.intervalDays = 365;
        byDate.lastDoneDate = "2026-06-01";
        QVERIFY((maintenanceStatus(byDate, totals, today).state) == (MaintenanceState::Ok));

        MaintenanceItem none;
        none.id = "n";
        none.name = "Untracked";
        QVERIFY((maintenanceStatus(none, totals, today).state) == (MaintenanceState::NotTracked));
    }

    // ---- X-Plane live flight tracking & route progress ------------------------------------------
    void flightTrackingProgressAndCrossTrack() {
        const Airport dep = makeAirport("LFPB", 48.9694, 2.4414, 218);
        const Airport arr = makeAirport("EDDP", 51.4239, 12.2364, 465);
        const Aircraft ac = lightJet();

        Mission m;
        m.id = "msn-trk";
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.aircraftId = ac.id;
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.cruisingAltFt = 35000;
        m.proposedRoute.waypoints = {
            RouteWaypoint{"LFPB", "Paris", "AIRPORT", "", 48.9694, 2.4414, 218},
            RouteWaypoint{"DIK", "Diekirch", "VOR", "", 49.8614, 6.1297, 35000},
            RouteWaypoint{"EDDP", "Leipzig", "AIRPORT", "", 51.4239, 12.2364, 465}
        };

        XPlaneAircraftState st;
        st.valid = true;
        st.receivedAtUtc = QDateTime(QDate(2026, 12, 15), QTime(18, 0), QTimeZone::utc());
        // Halfway between DIK and EDDP, slightly south (right of eastbound course)
        st.latitude = 50.55;
        st.longitude = 9.20;
        st.altitudeMslFt = 35000;
        st.altitudeAglFt = 34000;
        st.groundSpeedKts = 330;
        st.headingTrueDeg = 72;
        st.trackTrueDeg = 68;
        st.verticalSpeedFpm = 0;
        st.onGround = false;
        st.windDirTrueDeg = 250; // tailwind component on 068 deg track
        st.windSpeedKts = 30;
        st.cloudBaseMslFt[0] = 4000;
        st.cloudTopMslFt[0] = 8500;
        st.cloudCoverageRatio[0] = 0.65;

        const RouteProgress prog = computeRouteProgress(st, &m, &dep, &arr, &ac);
        QVERIFY(prog.hasRoute && prog.hasAircraft);
        QCOMPARE(prog.activeLegIndex, 1);
        QCOMPARE(prog.fromIdent, QString("DIK"));
        QCOMPARE(prog.toIdent, QString("EDDP"));
        QVERIFY(prog.crossTrackErrorNm > 1.0); // south = right of eastbound leg
        QVERIFY(prog.distanceFlownNm > 180.0);
        QVERIFY(prog.distanceRemainingNm > 100.0 && prog.distanceRemainingNm < 200.0);
        QVERIFY(prog.eteRemainingMin > 15 && prog.eteRemainingMin < 45);
        QVERIFY((prog.phase) == (FlightPhase::Cruise));
        QVERIFY(prog.aloftWind.isTailwind());
        QVERIFY(formatAircraftCloudSummary(st).contains("BKN"));

        // Just after takeoff the rest is not flown at the speed of the climb
        st.latitude = 49.0;
        st.longitude = 2.6;
        st.altitudeMslFt = 4000;
        st.groundSpeedKts = 180;
        st.verticalSpeedFpm = 2500;
        const RouteProgress climb = computeRouteProgress(st, &m, &dep, &arr, &ac);
        const int atCruiseSpeed = qRound(climb.distanceRemainingNm / ac.cruiseSpeedKts * 60.0);
        QCOMPARE(climb.eteRemainingMin, atCruiseSpeed);
        // On the approach the speed of now counts
        st.latitude = 51.40;
        st.longitude = 12.0;
        st.verticalSpeedFpm = -700;
        const RouteProgress approach = computeRouteProgress(st, &m, &dep, &arr, &ac);
        QCOMPARE(approach.eteRemainingMin, qRound(approach.distanceRemainingNm / 180.0 * 60.0));
    }

    void turbulenceIsMeasuredFromTheLoadFactor() {
        BumpMeter meter;
        const auto fly = [&meter](qint64 fromMs, double mean, double swing) {
            for (int i = 0; i < 400; ++i) meter.add(fromMs + i * 50, mean + (i % 2 ? swing : -swing)); // 20 s
        };
        QVERIFY(!meter.peakG());
        for (int i = 0; i < 100; ++i) meter.add(i * 50, 1.0);
        QVERIFY(!meter.peakG()); // 5 s are not enough
        fly(10000, 1.0, 0.02);
        QCOMPARE(describeBumps(*meter.peakG()), QString("smooth, 0.0 g"));
        fly(40000, 1.5, 0.02); // a steady turn
        QCOMPARE(describeBumps(*meter.peakG()), QString("smooth, 0.0 g"));
        fly(70000, 1.0, 0.3);
        QCOMPARE(describeBumps(*meter.peakG()), QString("light, 0.3 g"));
        fly(90000, 1.0, 0.7);
        QCOMPARE(describeBumps(*meter.peakG()), QString("moderate, 0.7 g"));
        fly(110000, 1.0, 1.1);
        QCOMPARE(describeBumps(*meter.peakG()), QString("severe, 1.1 g"));
        fly(130000, 1.0, 0.02); // smooth again: the bumps are forgotten
        QCOMPARE(describeBumps(*meter.peakG()), QString("smooth, 0.0 g"));
        meter.add(200000, 1.0); // after a pause
        QVERIFY(!meter.peakG());
        QCOMPARE(nearestTurbulenceLevel(9400.0), -1);
        QCOMPARE(nearestTurbulenceLevel(21098.0), 11);
        QCOMPARE(nearestTurbulenceLevel(45400.0), 35);
        QCOMPARE(nearestTurbulenceLevel(46000.0), -1);
        QCOMPARE(describeTurbulence(0.175), QString("light, EDR 0.17"));
        QCOMPARE(describeTurbulence(0.05), QString("EDR 0.05"));
    }

    void simWeatherTimeFollowsTheSimulatorClock() {
        const QDateTime now(QDate(2026, 12, 15), QTime(19, 0), QTimeZone::utc());
        XPlaneAircraftState st;
        st.longitude = 7.2;
        st.simLocalDayOfYear = 348; // 15 December
        st.simZuluSec = 6 * 3600;
        st.simLocalSec = 7 * 3600;
        QCOMPARE(simWeatherTimeUtc(st, now), now); // real-time weather ignores the simulator's clock
        st.weatherFollowsSimTime = true;
        QCOMPARE(simWeatherTimeUtc(st, now), QDateTime(QDate(2026, 12, 15), QTime(6, 0), QTimeZone::utc()));
        // Up to a day ahead X-Plane takes the day before; further ahead it is last year
        QCOMPARE(simWeatherTimeUtc(st, now.addDays(-1)), QDateTime(QDate(2026, 12, 14), QTime(6, 0), QTimeZone::utc()));
        QCOMPARE(simWeatherTimeUtc(st, now.addDays(-2)), QDateTime(QDate(2025, 12, 15), QTime(6, 0), QTimeZone::utc()));
        XPlaneAircraftState ahead = st; // as X-Plane asked for it: clock on 18 December 20:15 UTC, 17 December 19:41 UTC in reality
        ahead.simLocalDayOfYear = 351;
        ahead.simZuluSec = 20 * 3600 + 15 * 60;
        ahead.simLocalSec = ahead.simZuluSec + 3600;
        QCOMPARE(simWeatherTimeUtc(ahead, QDateTime(QDate(2026, 12, 17), QTime(19, 41), QTimeZone::utc())),
                 QDateTime(QDate(2026, 12, 17), QTime(20, 15), QTimeZone::utc()));
        st.longitude = -118.4; // Los Angeles, 14 December 22:00 local = 15 December 06:00 UTC
        st.simLocalDayOfYear = 347;
        st.simLocalSec = 22 * 3600;
        QCOMPARE(simWeatherTimeUtc(st, now), QDateTime(QDate(2026, 12, 15), QTime(6, 0), QTimeZone::utc()));

        const QDateTime lastDay(QDate(2026, 12, 31), QTime(20, 0), QTimeZone::utc());
        st.longitude = 151.2; // Sydney, 1 January 06:00 local = 31 December 20:00 UTC
        st.simLocalDayOfYear = 0;
        st.simZuluSec = 20 * 3600;
        st.simLocalSec = 6 * 3600;
        QCOMPARE(simWeatherTimeUtc(st, lastDay), lastDay);
        const QDateTime firstDay(QDate(2027, 1, 1), QTime(5, 0), QTimeZone::utc());
        st.longitude = -118.4; // Los Angeles, 31 December 21:00 local = 1 January 05:00 UTC
        st.simLocalDayOfYear = 364;
        st.simZuluSec = 5 * 3600;
        st.simLocalSec = 21 * 3600;
        QCOMPARE(simWeatherTimeUtc(st, firstDay), firstDay);
    }

    void weatherLayerBandsAndPressureAltitudes() {
        for (const WeatherLayerInfo& info : weatherLayers()) {
            QCOMPARE(weatherLayerInfo(info.layer).id, info.id);
            QVERIFY(info.levels.isEmpty() || info.defaultLevel < info.levels.size());
            for (int i = 1; i < info.bands.size(); ++i) QVERIFY(info.bands[i].from > info.bands[i - 1].from);
            QVERIFY(!info.band(std::nanf("")));
        }
        const WeatherLayerInfo& vis = weatherLayerInfo(WeatherLayer::Visibility);
        QCOMPARE(vis.band(0.5f)->label, QString("under 1"));
        QCOMPARE(vis.band(3.0f)->label, QString("3 to 5"));
        QVERIFY(!vis.band(6.0f)); // good visibility is not coloured
        QVERIFY(!weatherLayerInfo(WeatherLayer::CloudCover).band(5.0f));

        QVERIFY(std::abs(isaPressureAltitudeFt(101325.0)) < 1.0);
        QVERIFY(std::abs(isaPressureAltitudeFt(50000.0) - 18289.0) < 5.0);
        QVERIFY(std::abs(isaPressureAltitudeFt(20000.0) - 38662.0) < 10.0);
        QVERIFY(std::abs(isaPressurePa(18289.0) - 50000.0) < 10.0);
        QVERIFY(std::abs(isaPressurePa(isaPressureAltitudeFt(15000.0)) - 15000.0) < 0.1);
        QCOMPARE(weatherLayerInfo(WeatherLayer::Turbulence).levels.last(), QString("FL450"));
        QVERIFY(std::abs(turbulenceLevelPa(35) - 14750.0) < 10.0); // as in X-Plane's file
        QVERIFY(std::abs(turbulenceLevelPa(0) - 69680.0) < 10.0);
        QCOMPARE(altitudeLevelPa(0), 0);
        QCOMPARE(altitudeLevelPa(9), 25000);
        QCOMPARE(altitudeLevelPa(99), 0);
    }

    void forecastGridInterpolatesAndWrapsAround() {
        ForecastGrid g;
        g.columns = 4;
        g.rows = 3;
        g.stepDeg = 90.0;
        g.values = {0, 0, 0, 0, 10, 20, 30, 40, 0, 0, 0, 0};
        QVERIFY(g.isValid());
        QCOMPARE(g.sample(0.0, 90.0), 20.0f);
        QCOMPARE(g.sample(0.0, 45.0), 15.0f);
        QCOMPARE(g.sample(0.0, -45.0), 25.0f); // between 270 E and 0 E
        QCOMPARE(g.sample(45.0, 90.0), 10.0f);
        QCOMPARE(g.sample(90.0, 10.0), 0.0f);
    }

    void crossTrackFollowsTheGreatCircleOnLongLegs() {
        const Airport dep = makeAirport("LFPB", 48.9694, 2.4414, 218);
        const Airport arr = makeAirport("OMDW", 24.8967, 55.1614, 114);
        XPlaneAircraftState st;
        st.valid = true;
        st.onGround = false;
        st.altitudeMslFt = 41000;
        st.groundSpeedKts = 450;
        geo::greatCirclePoint(dep.latitude, dep.longitude, arr.latitude, arr.longitude, 0.5, st.latitude, st.longitude);
        Mission m;
        const RouteProgress prog = computeRouteProgress(st, &m, &dep, &arr, nullptr);
        QVERIFY(prog.hasRoute);
        QVERIFY(std::abs(prog.crossTrackErrorNm) < 0.5); // on course halfway through a 2,800 NM leg
        QVERIFY(std::abs(prog.progressFraction - 0.5) < 0.001);
        st.latitude -= 1.0; // south of a south-east bound course: right
        QVERIFY(computeRouteProgress(st, &m, &dep, &arr, nullptr).crossTrackErrorNm > 20.0);

        double lat = 0.0, lon = 0.0; // Tokyo -> San Francisco crosses the 180 degree meridian
        geo::greatCirclePoint(35.5494, 139.7798, 37.6189, -122.3750, 0.5, lat, lon);
        QVERIFY(lat > 45.0 && std::abs(lon) > 165.0);
    }

    void flightMilestonesCaptureOooi() {
        LiveFlightMilestones ms;
        const QDateTime t0(QDate(2026, 12, 15), QTime(14, 0), QTimeZone::utc());

        XPlaneAircraftState s;
        s.valid = true;
        s.onGround = true;
        s.parkingBrakeSet = true;
        s.engineRunning = true;
        s.fuelTotalLbs = 2100;
        updateFlightMilestones(ms, std::nullopt, s, t0);
        QVERIFY(ms.offBlockUtc.isEmpty());

        // Release parking brake -> Off-Block
        XPlaneAircraftState prev = s;
        s.parkingBrakeSet = false;
        s.groundSpeedKts = 8;
        updateFlightMilestones(ms, prev, s, t0.addSecs(5 * 60));
        QCOMPARE(ms.offBlockUtc, QString("2026-12-15T14:05"));
        QCOMPARE(ms.fuelOutLbs, 2100);

        // Liftoff -> Takeoff
        prev = s;
        s.onGround = false;
        s.groundSpeedKts = 120;
        s.fuelTotalLbs = 2040;
        updateFlightMilestones(ms, prev, s, t0.addSecs(15 * 60));
        QCOMPARE(ms.takeoffUtc, QString("2026-12-15T14:15"));
        QVERIFY(ms.airborneSeen);

        // Touchdown -> Landing
        prev = s;
        s.onGround = true;
        s.groundSpeedKts = 88;
        s.fuelTotalLbs = 1220;
        updateFlightMilestones(ms, prev, s, t0.addSecs(75 * 60));
        QCOMPARE(ms.landingUtc, QString("2026-12-15T15:15"));
        QCOMPARE(ms.landings, 1);

        // Park at FBO -> On-Block
        prev = s;
        s.groundSpeedKts = 0.0;
        s.parkingBrakeSet = true;
        s.fuelTotalLbs = 1190;
        updateFlightMilestones(ms, prev, s, t0.addSecs(82 * 60));
        QCOMPARE(ms.onBlockUtc, QString("2026-12-15T15:22"));
        QCOMPARE(ms.fuelInLbs, 1190);

        Mission m;
        m.captainName = "SB-999999";
        const PostFlightRecord rec = ms.toPostFlightRecord(m, "");
        QVERIFY(rec.recorded);
        QCOMPARE(rec.actualPic, QString("SB-999999"));
        QCOMPARE(blockMinutes(rec), std::optional<int>(77));
        QCOMPARE(airborneMinutes(rec), std::optional<int>(60));
    }

    // ---- Weather along the route ------------------------------------------------------------------
    static ForecastGrid worldGrid(const std::function<float(double lat, double lon)>& value) {
        ForecastGrid g;
        g.columns = 360;
        g.rows = 181;
        for (int r = 0; r < g.rows; ++r) {
            for (int c = 0; c < g.columns; ++c) g.values << value(90.0 - r, c > 180 ? c - 360.0 : c);
        }
        return g;
    }

    // 40 kt from the west at each altitude, storms between 5 and 7 degrees east, turbulence in the cold air.
    static WeatherFieldPtr sampleField(WeatherLayer layer, int level) {
        WeatherField f;
        f.layer = layer;
        f.level = level;
        f.validUtc = QDateTime(QDate(2026, 12, 15), QTime(21, 0), QTimeZone::utc());
        constexpr float none = std::numeric_limits<float>::quiet_NaN();
        const auto same = [](float v) { return worldGrid([v](double, double) { return v; }); };
        switch (layer) {
            case WeatherLayer::Wind:
                f.windEast = same(40.0f);
                f.windNorth = same(0.0f);
                f.values = same(40.0f);
                break;
            case WeatherLayer::Temperature: f.values = same(10.0f - 5.0f * level); break;
            case WeatherLayer::Storms: {
                const auto inCell = [](double lon) { return lon >= 5.0 && lon <= 7.0; };
                f.values = worldGrid([&](double, double lon) { return inCell(lon) ? 38000.0f : none; });
                f.stormBaseFt = worldGrid([&](double, double lon) { return inCell(lon) ? 3000.0f : none; });
                f.stormCoverPct = worldGrid([&](double, double lon) { return inCell(lon) ? 35.0f : none; });
                break;
            }
            case WeatherLayer::Turbulence: f.values = same(level > 23 ? 0.5f : 0.05f); break;
            case WeatherLayer::CloudCover: f.values = same(level == 1 ? 80.0f : 0.0f); break;
            case WeatherLayer::CloudBase: f.values = same(2000.0f); break;
            case WeatherLayer::CloudTops: f.values = same(6000.0f); break;
            default: f.values = same(0.0f); break;
        }
        return WeatherFieldPtr::create(f);
    }

    static RouteCrossSection sampleSection(double fromLon, double toLon) {
        RouteNode a, b;
        a.latitude = b.latitude = 48.0;
        a.longitude = fromLon;
        b.longitude = toLon;
        b.cumulativeNm = geo::greatCircleNm(48.0, fromLon, 48.0, toLon);
        return buildRouteCrossSection({a, b}, sampleField);
    }

    void routeWeatherFindsWindAndHazards() {
        const RouteCrossSection east = sampleSection(2.0, 10.0), west = sampleSection(10.0, 2.0);
        QVERIFY(east.isValid());
        QCOMPARE(east.lowCloud.size(), east.points.size());
        QVERIFY(east.lowCloud.first().present() && !east.midCloud.first().present());

        const RouteForecast f = summarizeRoute(east, "key");
        QCOMPARE(f.validUtc, QString("2026-12-15T21:00Z"));
        QVERIFY(routeWindAt(f, 35000)->headwindKts <= -39); // from the west: a tailwind going east
        QVERIFY(routeWindAt(summarizeRoute(west, "key"), 35000)->headwindKts >= 39);
        QVERIFY(!routeWindAt(RouteForecast{}, 35000));

        const auto level = [&](int ft) { return FlightPath{ft, east.totalNm(), 0.0, 0.0}; };
        const QList<RouteHazard> high = hazardsAlong(f, level(37000));
        QCOMPARE(std::count_if(high.begin(), high.end(), [](const RouteHazard& h) { return h.kind == RouteHazard::kStorm; }), 1);
        QVERIFY(std::any_of(high.begin(), high.end(), [](const RouteHazard& h) { return h.kind == RouteHazard::kTurbulence && h.severe; }));
        const RouteHazard storm = *std::find_if(high.begin(), high.end(), [](const RouteHazard& h) { return h.kind == RouteHazard::kStorm; });
        QVERIFY(storm.fromNm > 90 && storm.toNm < 230);
        QCOMPARE(storm.topFt, 38000);
        QVERIFY(hazardText(storm).startsWith("Storms from ") && hazardText(storm).contains("tops FL380"));
        for (const RouteHazard& h : hazardsAlong(f, level(43000))) QVERIFY(h.kind != RouteHazard::kStorm); // above them
        QVERIFY(std::none_of(f.hazards.begin(), f.hazards.end(), [](const RouteHazard& h) { return h.kind == RouteHazard::kTurbulence && h.topFt < 30000; }));
    }

    void turbulenceBetweenTheWindLevelsIsFound() {
        RouteNode from, to;
        from.latitude = to.latitude = 48.0;
        to.longitude = 10.0;
        to.cumulativeNm = geo::greatCircleNm(48.0, 0.0, 48.0, 10.0);
        for (const int cruise : {21000, 27000, 35000, 41000}) {
            // Severe at the cruise level and 1,000 ft around it only
            const auto section = buildRouteCrossSection({from, to}, [&](WeatherLayer layer, int level) {
                if (layer != WeatherLayer::Turbulence) return sampleField(layer, level);
                WeatherField f;
                f.layer = layer;
                f.level = level;
                const float edr = std::abs(10000 + level * 1000 - cruise) <= 1000 ? 0.6f : 0.0f;
                f.values = worldGrid([edr](double, double) { return edr; });
                return WeatherFieldPtr::create(f);
            });
            QVERIFY(section.isValid());
            const RouteForecast f = summarizeRoute(section, "key");
            const auto severe = [&](int ft) {
                const QList<RouteHazard> met = hazardsAlong(f, FlightPath{ft, section.totalNm(), 0.0, 0.0});
                return std::any_of(met.begin(), met.end(), [](const RouteHazard& h) { return h.kind == RouteHazard::kTurbulence && h.severe; });
            };
            QVERIFY2(severe(cruise), qPrintable(QString::number(cruise)));
            QVERIFY(!severe(cruise - 4000));
        }
    }

    void weatherSectionSaysWhereTheWeatherCameFrom() {
        WeatherBriefing wx;
        QCOMPARE(weatherSourceLine(wx), QString("Not fetched"));
        wx.stations = {StationWeather{}};
        wx.fetchedAtUtc = "2026-12-22T14:05:00Z";
        QVERIFY(weatherSourceLine(wx).startsWith("Real world (aviationweather.gov), fetched "));
        QVERIFY(weatherSourceLine(wx).contains("14:05"));
        wx.source = "X-Plane real weather, 22 Dec 14:00Z";
        QVERIFY(weatherSourceLine(wx).startsWith("X-Plane real weather, 22 Dec 14:00Z"));
        wx.source = "Weather of the mission briefing";
        QVERIFY(weatherSourceLine(wx).startsWith("X-Plane: Weather of the mission briefing"));
    }

    void weatherSectionRecommendsTheRunwayForTheWind() {
        const Airport a = lfpb();
        StationWeather wx;
        wx.icao = "LFPB";
        wx.metarRaw = "LFPB 221400Z 25015KT 9999 FEW030 08/02 Q1012";
        wx.windDirDegTrue = 250;
        wx.windSpeedKts = 15;
        wx.flightCategory = "VFR";
        const QString rwy = recommendedRunwayText(a, &wx, false, 0, {});
        QVERIFY2(rwy.startsWith("RWY 25  head 15 kt"), qPrintable(rwy));
        QVERIFY(!rwy.contains("planned"));
        QVERIFY(recommendedRunwayText(a, &wx, false, 0, "03").endsWith("(planned 03)"));
        QVERIFY(!recommendedRunwayText(a, &wx, false, 0, "25").contains("planned"));
        QVERIFY(recommendedRunwayText(a, nullptr, false, 0, {}).contains("(no wind: longest)"));

        const QString line = stationWeatherLine("DEP", a, &wx, rwy);
        QVERIFY2(line.startsWith("DEP LFPB  VFR "), qPrintable(line));
        QVERIFY(line.contains("250/15KT"));
        QVERIFY(line.endsWith(rwy));
        QVERIFY(stationWeatherLine("ALT", a, nullptr, "x").contains("---   no report"));
    }

    void weatherSectionPlacesTheHazards() {
        const auto wp = [](const QString& ident, const QString& type, double lon) {
            RouteWaypoint w;
            w.ident = ident;
            w.type = type;
            w.longitude = lon; // on the equator: 60 NM a degree
            return w;
        };
        const QList<RouteWaypoint> route = {wp("AAAA", "AIRPORT", 0), wp("ONE", "WAYPOINT", 1), wp("TWO", "VOR", 2),
                                            wp("BBBB", "AIRPORT", 3)};
        RouteHazard storm;
        storm.kind = RouteHazard::kStorm;
        storm.fromNm = 110;
        storm.toNm = 130;
        storm.topFt = 34000;
        storm.value = 40;
        QCOMPARE(hazardLocationText(storm, "AAAA", route),
                 QString("Storms 110-130 NM after AAAA, near TWO, tops FL340, up to 40 % of the area"));
        RouteHazard turb;
        turb.kind = RouteHazard::kTurbulence;
        turb.fromNm = turb.toNm = 175; // past the last waypoint, by the arrival airport
        turb.baseFt = 9000;
        turb.topFt = 11000;
        turb.severe = true;
        QCOMPARE(hazardLocationText(turb, "AAAA", route), QString("SEVERE turbulence 175 NM after AAAA, 9000 FT to 11000 FT"));
        QCOMPARE(hazardLocationText(turb, "AAAA", {}), QString("SEVERE turbulence 175 NM after AAAA, 9000 FT to 11000 FT"));
    }

    void weatherSectionRecommendsACruiseLevel() {
        RouteForecast f;
        f.winds = {{10000, 5, {}}, {20000, 30, {}}, {30000, 50, {}}};
        const FlightPath planned{25000, 400.0, 80.0, 100.0};
        QVERIFY(!recommendCruiseLevel(RouteForecast{}, planned, 90, 0));

        // The wind grows with height: the lowest level of the direction of flight, not far from the planned one
        auto east = recommendCruiseLevel(f, planned, 90, 0);
        QVERIFY(east);
        QCOMPARE(east->altitudeFt, 19000);
        QCOMPARE(east->plannedFt, 25000);
        QCOMPARE(east->plannedHeadwindKts, 40);
        QVERIFY(east->headwindKts < 30);
        QCOMPARE(levelAdviceText(*east),
                 QString("FL190 recommended: headwind %1 kt, no hazards (planned FL250: headwind 40 kt, no hazards).")
                     .arg(east->headwindKts));
        QCOMPARE(recommendCruiseLevel(f, planned, 270, 0)->altitudeFt, 20000); // even levels westbound

        // Severe turbulence low along the whole route: crossing it beats cruising in it
        RouteHazard turb;
        turb.kind = RouteHazard::kTurbulence;
        turb.fromNm = 0;
        turb.toNm = 400;
        turb.baseFt = turb.topFt = 17000;
        turb.severe = true;
        f.hazards = {turb};
        east = recommendCruiseLevel(f, planned, 90, 0);
        QCOMPARE(east->altitudeFt, 21000);

        // A jet does not go down to 4,000 ft for a little turbulence in the descent
        RouteForecast calm;
        calm.winds = {{3200, 3, {}}, {18300, 11, {}}, {34000, 18, {}}, {44600, 9, {}}};
        turb.fromNm = 797;
        turb.toNm = 807;
        turb.baseFt = turb.topFt = 13800;
        turb.severe = false;
        calm.hazards = {turb};
        QVERIFY(recommendCruiseLevel(calm, FlightPath{39000, 841.0, 89.0, 102.0}, 316, 43000)->altitudeFt >= 33000);

        // A tailwind higher up: no higher than the aircraft goes, and the planned level when nothing is better
        f.hazards.clear();
        f.winds = {{10000, 20, {}}, {20000, 0, {}}, {30000, -30, {}}};
        QCOMPARE(recommendCruiseLevel(f, planned, 90, 0)->altitudeFt, 25000);
        QVERIFY(recommendCruiseLevel(f, planned, 90, 0)->isPlanned());
        QVERIFY(levelAdviceText(*recommendCruiseLevel(f, planned, 90, 0)).startsWith("FL250 (planned) recommended: tailwind"));
        QCOMPARE(recommendCruiseLevel(f, planned, 90, 31000)->altitudeFt, 29000);
        // A short route does not reach the high levels
        QCOMPARE(recommendCruiseLevel(f, FlightPath{25000, 60.0, 30.0, 30.0}, 90, 31000)->altitudeFt, 25000);
    }

    void hazardsOfClimbAndDescentAreFound() {
        const FlightPath path{39000, 800.0, 100.0, 130.0};
        QCOMPARE(qRound(path.altitudeAt(50)), 19500);
        QCOMPARE(qRound(path.altitudeAt(400)), 39000);
        QCOMPARE(qRound(path.altitudeAt(735)), 19500);
        RouteForecast f;
        const auto turbulence = [](int fromNm, int toNm, int ft) {
            RouteHazard h;
            h.kind = RouteHazard::kTurbulence;
            h.fromNm = fromNm;
            h.toNm = toNm;
            h.baseFt = h.topFt = ft;
            h.value = 0.25;
            return h;
        };
        f.hazards = {turbulence(300, 500, 19000), turbulence(600, 800, 19000)};
        const auto found = hazardsAlong(f, path); // far below the cruise, then in the descent
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first().fromNm >= 728 && found.first().toNm <= 745);
        RouteHazard storm = turbulence(700, 800, 0); // low tops: only close to the arrival
        storm.kind = RouteHazard::kStorm;
        storm.topFt = 15000;
        f.hazards = {storm};
        QCOMPARE(hazardsAlong(f, path).size(), 1);
        QVERIFY(hazardsAlong(f, path).first().fromNm > 740);
        QVERIFY(hazardsAlong(f, FlightPath{39000, 800.0, 0.0, 0.0}).isEmpty());

        // A layer along the whole route, crossed in the climb and in the descent: the cruise is free of it
        f.hazards = {turbulence(0, 800, 19000), turbulence(0, 800, 20000)};
        const auto crossed = hazardsAlong(f, path);
        QCOMPARE(crossed.size(), 2);
        QVERIFY(crossed[0].fromNm >= 40 && crossed[0].toNm <= 60);
        QVERIFY(crossed[1].fromNm >= 720 && crossed[1].toNm <= 750);
        QCOMPARE(crossed[0].topFt, 20000); // both levels in one entry
        f.hazards = {turbulence(0, 800, 19000), turbulence(0, 800, 39000)};
        QCOMPARE(hazardsAlong(f, path).size(), 3);
        f.hazards = {turbulence(0, 800, 38000), turbulence(0, 800, 35000), turbulence(0, 800, 36500)};
        QCOMPARE(hazardsAlong(f, path).size(), 1); // the levels join into one stretch
    }

    void routeForecastCountsForItsRouteOnly() {
        const Airport dep = makeAirport("LFAA", 48.0, 2.0), arr = makeAirport("LFBB", 48.0, 10.0), other = makeAirport("LFCC", 45.0, 8.0);
        Aircraft ac;
        ac.id = "ac";
        ac.cruiseSpeedKts = 400;
        Mission m;
        m.status = MissionStatus::Scheduled;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const MissionMetrics calm = computeMissionMetrics(m, in);
        QVERIFY(!calm.cruiseWind);
        QCOMPARE(calm.cruiseAltitudeFt, 35000);

        m.weather.route = summarizeRoute(sampleSection(2.0, 10.0), routeKeyOf(m));
        const MissionMetrics windy = computeMissionMetrics(m, in);
        QVERIFY(windy.cruiseWind && windy.cruiseWind->headwindKts < 0);
        QVERIFY(windy.estimatedMinutes < calm.estimatedMinutes);
        const auto has = [](const MissionMetrics& x, const QString& title) {
            return std::any_of(x.alerts.begin(), x.alerts.end(), [&](const MissionAlert& a) { return a.title == title; });
        };
        QVERIFY(has(windy, "STORMS ON THE ROUTE") && has(windy, "TURBULENCE ON THE ROUTE"));

        m.arrivalAirportId = other.id; // another route: the forecast says nothing about it
        in.arr = &other;
        const MissionMetrics moved = computeMissionMetrics(m, in);
        QVERIFY(!moved.cruiseWind && !has(moved, "STORMS ON THE ROUTE"));
    }

    // ---- TAF ----------------------------------------------------------------------------------------
    void alternatesInBadWeatherComeLast() {
        QList<NearbyAirport> list;
        for (const char* category : {"LIFR", "", "IFR", "VFR", "MVFR"}) {
            NearbyAirport a;
            a.field.icao = QString("A%1").arg(list.size());
            a.weather.flightCategory = category;
            list << a;
        }
        badWeatherLast(list);
        QStringList order;
        for (const NearbyAirport& a : list) order << a.field.icao;
        QCOMPARE(order, QStringList({"A1", "A3", "A4", "A2", "A0"}));
    }

    void quickFindRanksTheTitleFirst() {
        const QList<FindItem> items{{"Mission", "m1", "VA-2612-005", "LFPB Paris to LFMN Nice, Scheduled"},
                                    {"Airport", "a1", "LFMN / NCE", QString::fromUtf8("Nice C\xc3\xb4te d'Azur Airport, Nice, France")},
                                    {"Command", "c1", "Nicer Things", "Menu View"},
                                    {"Airport", "a2", "LFPB / LBG", "Paris Le Bourget"}};
        const auto ids = [&](const QString& query) {
            QStringList out;
            for (const FindItem& i : quickFind(items, query)) out << i.id;
            return out;
        };
        QCOMPARE(ids(""), QStringList({"m1", "a1", "c1", "a2"}));
        QCOMPARE(ids("lfmn"), QStringList({"a1", "m1"}));
        QCOMPARE(ids("nice"), QStringList({"c1", "m1", "a1"}));
        QCOMPARE(ids("  Cote nice "), QStringList({"a1"}));
        QCOMPARE(ids("airport paris"), QStringList({"a2"}));
        QVERIFY(ids("nowhere").isEmpty());
        QCOMPARE(quickFind(items, "", 2).size(), 2);
    }

    void sunAndLocalTimes() {
        const auto utc = [](int year, int month, int day, int hour, int minute) { return QDateTime(QDate(year, month, day), QTime(hour, minute), QTimeZone::utc()); };
        const auto near = [](const QDateTime& a, const QDateTime& b) { return a.isValid() && std::abs(a.secsTo(b)) <= 180; };
        // Against almanacs: Paris and London, and Sydney, where the day begins in the evening of UTC
        const SunTimes paris = sunTimes(48.857, 2.352, utc(2026, 6, 21, 12, 0));
        QVERIFY2(near(paris.riseUtc, utc(2026, 6, 21, 3, 47)) && near(paris.setUtc, utc(2026, 6, 21, 19, 58)), qPrintable(paris.riseUtc.toString(Qt::ISODate) + paris.setUtc.toString(Qt::ISODate)));
        const SunTimes london = sunTimes(51.507, -0.128, utc(2026, 12, 21, 1, 0));
        QVERIFY2(near(london.riseUtc, utc(2026, 12, 21, 8, 4)) && near(london.setUtc, utc(2026, 12, 21, 15, 54)), qPrintable(london.riseUtc.toString(Qt::ISODate) + london.setUtc.toString(Qt::ISODate)));
        const SunTimes sydney = sunTimes(-33.868, 151.209, utc(2026, 12, 21, 2, 0));
        QVERIFY2(near(sydney.riseUtc, utc(2026, 12, 20, 18, 41)) && near(sydney.setUtc, utc(2026, 12, 21, 9, 5)), qPrintable(sydney.riseUtc.toString(Qt::ISODate) + sydney.setUtc.toString(Qt::ISODate)));
        QVERIFY(!sunTimes(69.65, 18.96, utc(2026, 12, 21, 12, 0)).riseUtc.isValid() && !sunTimes(69.65, 18.96, utc(2026, 12, 21, 12, 0)).upAllDay);
        QVERIFY(sunTimes(69.65, 18.96, utc(2026, 6, 21, 12, 0)).upAllDay);
        QVERIFY(!isNight(51.507, -0.128, utc(2026, 12, 21, 16, 15)) && isNight(51.507, -0.128, utc(2026, 12, 21, 16, 45))); // the twilight is no night
        QVERIFY(!isNight(0, 0, {}) && !sunTimes(0, 0, {}).riseUtc.isValid());

        Airport from = makeAirport("LFPB", 48.97, 2.44), to = makeAirport("EGLF", 51.27, -0.77);
        const int into = nightMinutes(from, to, utc(2026, 12, 21, 16, 0), utc(2026, 12, 21, 17, 0));
        QVERIFY2(into > 15 && into < 50, qPrintable(QString::number(into)));
        QCOMPARE(nightMinutes(from, to, utc(2026, 12, 21, 23, 0), utc(2026, 12, 21, 23, 47)), 47);
        QCOMPARE(nightMinutes(from, to, utc(2026, 12, 21, 11, 0), utc(2026, 12, 21, 10, 0)), 0);

        from.countryCode = "FR";
        QVERIFY(localZone(from) && localZone(from)->zone.standardTimeOffset(utc(2026, 1, 1, 0, 0)) == 3600);
        const LocalTimes winter = localTimes(from, utc(2026, 12, 21, 20, 40));
        QVERIFY2(winter.night && winter.time.endsWith("21:40 (UTC+1)"), qPrintable(localTimesText(winter)));
        QVERIFY(localTimes(from, utc(2026, 6, 21, 10, 0)).time.endsWith("12:00 (UTC+2)")); // summer time
        from.timeZone = "Asia/Kolkata";
        QCOMPARE(localTimes(from, utc(2026, 6, 21, 10, 0)).time, QString("15:30 (UTC+5:30)"));
        Airport kjfk = makeAirport("KJFK", 40.64, -73.78);
        QVERIFY(!localZone(kjfk) && localTimes(kjfk, utc(2026, 6, 21, 10, 0)).sun.endsWith("Z"));
        kjfk.countryCode = "US";
        QVERIFY(localTimes(kjfk, utc(2026, 1, 21, 15, 0)).time.startsWith("ABOUT 10:00"));

        // No lights at night
        Runway dark;
        dark.leIdent = "07";
        dark.heIdent = "25";
        dark.lengthFt = 9800;
        to.runways = {dark};
        Mission m;
        m.departureDateTimeUtc = "2026-12-21T20:00";
        const Aircraft jet = lightJet();
        MissionInputs in;
        in.dep = &from;
        in.arr = &to;
        in.ac = &jet;
        const auto warned = [&] {
            const MissionMetrics met = computeMissionMetrics(m, in);
            return std::any_of(met.alerts.cbegin(), met.alerts.cend(), [](const MissionAlert& a) { return a.title == "NIGHT, AND NO RUNWAY LIGHTS (ARR EGLF)"; });
        };
        QVERIFY(warned());
        m.departureDateTimeUtc = "2026-12-21T10:00";
        QVERIFY(!warned());
        m.departureDateTimeUtc = "2026-12-21T20:00";
        to.runways.first().lighted = true;
        QVERIFY(!warned());
    }

    void notamsAreRead() {
        const QString pasted = "(A1234/26 NOTAMN\nQ) LFFF/QMRLC/IV/NBO/A/000/999/4858N00226E005\nA) LFPB B) 2612200600 C) 2612251800\n"
                               "E) RWY 07/25 CLSD DUE TO WIP)\n\n"
                               "A1235/26 NOTAMR A1200/26\nA) LFPB LFPG B) 2612010000 C) PERM\nE) TWY B CLSD BTN RWY 07/25 AND APRON 2.\nSECOND LINE\nCREATED: 01 Dec 2026\n"
                               "A1236/26 NOTAMC A1100/26\nA) LFPB B) 2612010000\nE) RWY 03/21 REOPENED\n"
                               "B0007/26 NOTAMN\nA) LSGG B) 2612200000 C) 2612312359 EST D) DLY 2200-0500\nE) AD CLSD\n"
                               "!LAX 12/045 LAX RWY 07L/25R CLSD 2612010600-2612252359\n";
        const QList<NoticeOf> all = parseNotams(pasted);
        QCOMPARE(all.size(), 5);
        QCOMPARE(all[0].icao, QString("LFPB"));
        QCOMPARE(all[0].notice.number, QString("A1234/26"));
        QCOMPARE(all[0].notice.fromUtc, QString("2026-12-20T06:00"));
        QCOMPARE(all[0].notice.untilUtc, QString("2026-12-25T18:00"));
        QCOMPARE(all[0].notice.closes, QString("07/25"));
        QCOMPARE(all[0].notice.text, QString("RWY 07/25 CLSD DUE TO WIP"));
        QVERIFY(all[1].icao == "LFPB" && all[2].icao == "LFPG");
        QCOMPARE(all[2].notice.number, QString("A1235/26"));
        QVERIFY(all[2].notice.untilUtc.isEmpty() && all[2].notice.closes.isEmpty());
        QCOMPARE(all[2].notice.text, QString("TWY B CLSD BTN RWY 07/25 AND APRON 2. SECOND LINE"));
        QCOMPARE(all[3].notice.text, QString("(DLY 2200-0500) AD CLSD"));
        QVERIFY(all[3].notice.closes.isEmpty()); // only at night: the pilot judges
        QVERIFY(all[4].icao == "KLAX" && all[4].notice.closes == "07L/25R" && all[4].notice.untilUtc == "2026-12-25T23:59");
        QVERIFY(parseNotams("A) B) C) E)").isEmpty() && parseNotams({}).isEmpty());

        const struct { const char* text; const char* closes; } closures[] = {
            {"RWY 07L/25R AND 07R/25L CLSD", "07L/25R, 07R/25L"}, {"AD CLSD DUE SNOW", "AIRPORT"}, {"Runway 09 closed.", "09"},
            {"ILS RWY 25 U/S. RWY 07/25 CLSD.", "07/25"}, {"RWY 07/25 CLSD TO ACFT WINGSPAN MORE THAN 36M", ""}, {"RWY 07/25 CLSD BTN 2200 AND 0500", ""},
            {"TWY A CROSSING RWY 07/25 CLSD", ""}, {"RWY 07/25 CLSD EXC TAXIING", ""}, {"AD CLSD FOR VFR", ""}, {"RWY 07/25 RCLL U/S", ""}};
        for (const auto& c : closures) QCOMPARE(closedBy(c.text), QString(c.closes));

        QCOMPARE(noticeTime("2026-12-25T18:00:00Z"), QString("2026-12-25T18:00"));
        QCOMPARE(noticeTime("2026-12-25 18:00"), QString("2026-12-25T18:00"));
        QCOMPARE(noticeTime("202612251800"), QString("2026-12-25T18:00"));
        QCOMPARE(noticeTime(QString::number(QDateTime(QDate(2027, 1, 1), QTime(6, 0), QTimeZone::utc()).toSecsSinceEpoch())), QString("2027-01-01T06:00"));
        QVERIFY(noticeTime("PERM").isEmpty() && noticeTime("soon").isEmpty());
    }

    void noticesCloseRunwaysInThePlan() {
        Airport a;
        a.id = "a";
        a.icao = "LFPB";
        Runway one;
        one.leIdent = "07";
        one.heIdent = "25";
        one.lengthFt = 9800;
        Runway two = one;
        two.leIdent = "03";
        two.heIdent = "21";
        two.lengthFt = 8700;
        a.runways = {one, two};
        AirportNotice works;
        works.number = "A1/26";
        works.text = "RWY 07/25 CLSD";
        works.fromUtc = "2026-12-20T06:00";
        works.untilUtc = "2026-12-25T18:00";
        works.closes = "07/25";
        AirportNotice lights;
        lights.text = "PAPI U/S";
        a.notices = {lights, works};
        const auto at = [](int day, int hour) { return QDateTime(QDate(2026, 12, day), QTime(hour, 0), QTimeZone::utc()); };
        QCOMPARE(noticesAt(a, at(22, 0)).size(), 2);
        QCOMPARE(noticesAt(a, at(22, 0)).first().number, QString("A1/26")); // what closes something is first
        QCOMPARE(noticesAt(a, at(20, 4)).size(), 1);
        QCOMPARE(noticesAt(a, at(20, 5)).size(), 2); // the hour before
        QCOMPARE(noticesAt(a, at(25, 20)).size(), 1);
        QCOMPARE(runwayEnds(airportAt(a, at(22, 0))).size(), 2);
        QVERIFY(!isClosedAt(a, at(22, 0)));

        Airport b = a;
        b.id = "b";
        b.icao = "LFLL";
        b.latitude = 45.7;
        b.longitude = 5.1;
        a.latitude = 48.97;
        a.longitude = 2.44;
        b.notices = {};
        Mission m;
        m.departureDateTimeUtc = "2026-12-22T08:00";
        m.departureRunway = "25";
        MissionInputs in;
        in.dep = &a;
        in.arr = &b;
        applyNotices(in, m);
        QVERIFY(in.dep != &a && in.arr == &b);
        const MissionMetrics met = computeMissionMetrics(m, in);
        QVERIFY(met.depRunway.end && met.depRunway.end->ident != "25" && met.depRunway.end->ident != "07");
        QVERIFY(std::any_of(met.alerts.cbegin(), met.alerts.cend(), [](const MissionAlert& x) { return x.title == "RUNWAY CLOSED AT DEPARTURE (LFPB)"; }));
        QVERIFY(buildPlainTextBriefing(m, in, met).contains("NOTICES LFPB : CLOSED: A1/26, until 25 DEC 18:00Z: RWY 07/25 CLSD"));

        // The last runway too: the airport is closed, and the plan keeps its figures
        a.notices[0].closes = "03/21";
        QVERIFY(isClosedAt(a, at(22, 0)));
        MissionInputs closed;
        closed.dep = &a;
        closed.arr = &b;
        applyNotices(closed, m);
        const MissionMetrics none = computeMissionMetrics(m, closed);
        QVERIFY(none.depRunway.end && none.depRunway.end->ident == "25");
        QVERIFY(std::any_of(none.alerts.cbegin(), none.alerts.cend(), [](const MissionAlert& x) { return x.title == "DEPARTURE AIRPORT CLOSED (LFPB)" && x.level == AlertLevel::Danger; }));
        m.status = MissionStatus::Completed;
        MissionInputs flown;
        flown.dep = &a;
        applyNotices(flown, m);
        QVERIFY(flown.dep == &a);

        AirportNotice renewed = works;
        renewed.untilUtc = "2026-12-30T18:00";
        const QList<AirportNotice> merged = mergeNotices({works, lights}, {renewed, lights}, at(26, 0));
        QCOMPARE(merged.size(), 2);
        QCOMPARE(merged.first().untilUtc, QString("2026-12-30T18:00"));
        QCOMPARE(mergeNotices({works}, {}, at(26, 0)).size(), 0); // over
    }

    void tafIsReadForAMoment() {
        const QDateTime ref = at("2026-12-31T17:20");
        const Taf eu = parseTaf("TAF AMD LFMN 311700Z 3118/0124 24012KT 9999 SCT030 BKN045 TX12/0114Z TEMPO 3120/3124 3000 -SHRA BKN012 "
                                "PROB30 TEMPO 0102/0106 VRB20G35KT 1200 +TSRA BKN005CB BECMG 0108/0110 31018G28KT CAVOK=", ref);
        QVERIFY(eu.isValid());
        QCOMPARE(eu.icao, QString("LFMN"));
        QCOMPARE(eu.from, at("2026-12-31T18:00"));
        QCOMPARE(eu.to, at("2027-01-02T00:00")); // over the new year, and hour 24
        QCOMPARE(eu.groups.size(), 4);
        const auto evening = tafAt(eu, at("2026-12-31T18:30"));
        QVERIFY(evening && !evening->worseIsPossible());
        QCOMPARE(evening->expected.category(), QString("VFR"));
        QCOMPARE(evening->expected.ceilingFt, std::optional<int>(4500));
        QVERIFY(!evening->alternateNeeded());
        const auto showers = tafAt(eu, at("2026-12-31T19:30")); // within an hour of the TEMPO
        QCOMPARE(showers->possibleKind, QString("TEMPO"));
        QCOMPARE(showers->possible.category(), QString("IFR"));
        QCOMPARE(showers->possible.windDirDegTrue, std::optional<int>(240)); // what it does not mention stays
        QCOMPARE(showers->planningCategory(), QString("IFR"));
        QVERIFY(showers->alternateNeeded());
        const auto storm = tafAt(eu, at("2027-01-01T04:00"));
        QCOMPARE(storm->possibleKind, QString("PROB30"));
        QVERIFY(storm->possible.thunderstorm && storm->possible.windVariable);
        QCOMPARE(storm->possible.category(), QString("LIFR"));
        QCOMPARE(storm->planningCategory(), QString("VFR")); // not likely enough
        QVERIFY(!storm->alternateNeeded());
        QCOMPARE(tafAt(eu, at("2027-01-01T09:00"))->expected.ceilingFt, std::optional<int>(4500)); // still changing: the worse one
        QCOMPARE(tafAt(eu, at("2027-01-01T09:00"))->expected.gustKts, std::optional<int>(28)); // and the stronger wind
        const auto later = tafAt(eu, at("2027-01-01T15:00"));
        QCOMPARE(later->expected.gustKts, std::optional<int>(28));
        QVERIFY(!later->expected.ceilingFt);
        QCOMPARE(tafOutlookText(*later), QString("VFR, 310/18G28KT, CAVOK"));
        QVERIFY(!tafAt(eu, at("2027-01-02T01:00")) && !tafAt(eu, at("2026-12-31T17:00")));

        const Taf us = parseTaf("KBOS 151130Z 1512/1618 05015G25KT P6SM OVC025 WS020/08045KT FM151800 08010KT 1 1/2SM -RA BR OVC008 "
                                "FM160030 VRB03KT 1/4SM FG VV002", at("2026-12-15T12:00"));
        QCOMPARE(us.groups.size(), 3);
        QCOMPARE(tafAt(us, at("2026-12-15T17:59"))->expected.category(), QString("MVFR"));
        const auto rain = tafAt(us, at("2026-12-15T18:00"));
        QCOMPARE(rain->expected.visibilitySm, std::optional<double>(1.5));
        QCOMPARE(rain->expected.category(), QString("IFR"));
        QCOMPARE(tafOutlookText(*rain), QString("IFR, 080/10KT, 1 1/2SM, CEILING 800 FT, -RA BR"));
        QCOMPARE(tafAt(us, at("2026-12-16T01:00"))->expected.category(), QString("LIFR"));

        const Taf metric = parseTaf("TAF UUEE 151100Z 1512/1612 18005G12MPS 4000 BR OVC004", at("2026-12-15T12:00"));
        QCOMPARE(metric.groups.first().conditions.windKts, std::optional<int>(10));
        QCOMPARE(metric.groups.first().conditions.gustKts, std::optional<int>(23));
        for (const char* bad : {"", "TAF LFPB 151100Z NIL", "TAF LFPB 151100Z 1512/1612 CNL", "TAF LFPB 1512/1612 9999 TEMPO", "TAF LFPB 3545/3646 9999", "hello"}) {
            QVERIFY2(!parseTaf(bad, ref).isValid(), bad);
        }
    }

    void planningUsesTheForecastAtArrival() {
        Airport dep = makeAirport("LFPB", 48.97, 2.44), arr = makeAirport("LFMN", 43.66, 7.21), alt = makeAirport("LFML", 43.44, 5.21);
        Aircraft ac;
        ac.id = "ac";
        ac.tailNumber = "F-TEST";
        ac.cruiseSpeedKts = 400;
        ac.limits.maxCrosswindKts = 25;
        Mission m;
        m.departureAirportId = dep.id;
        m.arrivalAirportId = arr.id;
        m.status = MissionStatus::Scheduled;
        m.departureDateTimeUtc = "2026-12-15T18:00";
        m.estimatedFlightMinutes = 90;
        m.weather.fetchedAtUtc = "2026-12-15T12:05Z";
        StationWeather now;
        now.icao = "LFMN";
        now.observedUtc = "2026-12-15T12:00Z";
        now.flightCategory = "VFR";
        now.tafRaw = "TAF LFMN 151100Z 1512/1618 24008KT 9999 SCT030 FM151900 05030KT 0800 +TSRA BKN003CB";
        m.weather.stations = {now};
        arr.runways = {Runway{}};
        Runway& rwy = arr.runways.first();
        rwy.leIdent = "13";
        rwy.heIdent = "31";
        rwy.leHeadingTrue = 135;
        rwy.heHeadingTrue = 315;
        rwy.lengthFt = 9000;
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.ac = &ac;
        const auto titlesOf = [&]() { return titles(computeMissionMetrics(m, in).alerts); };
        QStringList found = titlesOf();
        QVERIFY2(found.contains("FORECAST LIFR AT ARR (LFMN)"), qPrintable(found.join(", ")));
        QVERIFY(found.contains("FORECAST IMC AT ARR WITHOUT ALTERNATE (LFMN)"));
        QVERIFY(found.contains("THUNDERSTORMS FORECAST AT ARR (LFMN)"));
        QVERIFY2(!found.filter("FORECAST CROSSWIND AT ARR").isEmpty(), qPrintable(found.join(", ")));
        QVERIFY(buildPlainTextBriefing(m, in, computeMissionMetrics(m, in)).contains("LFMN FORECAST: AT ETA 19:30Z  LIFR, 050/30KT, 0800 M, CEILING 300 FT, +TSRA"));

        // The limits of the airline
        in.minimums = {800, 1.0, 25};
        const auto minimums = [&]() { return found = titlesOf().filter("WEATHER MINIMUMS"); };
        QCOMPARE(minimums(), QStringList({"BELOW THE AIRLINE'S WEATHER MINIMUMS (ARR LFMN)"}));
        QStringList details;
        for (const MissionAlert& a : computeMissionMetrics(m, in).alerts) if (a.title == found.first()) details << a.detail;
        QCOMPARE(details, QStringList({"In the TAF: the ceiling is 300 ft, the airline wants 800 ft; the visibility is 0.5 SM, the airline wants 1 SM; "
                                       "the wind reaches 30 kt, the airline flies up to 25 kt."}));
        in.minimums = {300, 0.0, 30};
        QVERIFY(minimums().isEmpty());
        in.minimums = {};

        // Before the change it is fine
        m.departureDateTimeUtc = "2026-12-15T15:00";
        QVERIFY(titlesOf().filter("FORECAST").isEmpty());
        // The report of now is bad, but the forecast for the arrival is good
        m.weather.stations.first().flightCategory = "LIFR";
        QVERIFY(titlesOf().filter("LIFR AT ARR").isEmpty());
        m.departureDateTimeUtc = "2026-12-15T11:30"; // arrives within the hour of the report
        QVERIFY(titlesOf().contains("LIFR AT ARR (LFMN)"));
        // Low clouds that need an alternate, and one that has them too
        m.departureDateTimeUtc = "2026-12-15T15:00";
        m.weather.stations.first().tafRaw = "TAF LFMN 151100Z 1512/1618 24008KT 6000 BKN015";
        QVERIFY(titlesOf().contains("ALTERNATE NEEDED (LFMN)"));
        StationWeather other = now;
        other.icao = "LFML";
        other.tafRaw = "TAF LFML 151100Z 1512/1618 24008KT 0500 FG VV001";
        m.weather.stations << other;
        m.alternateAirportId = alt.id;
        in.alt = &alt;
        found = titlesOf();
        QVERIFY(!found.contains("ALTERNATE NEEDED (LFMN)"));
        QVERIFY2(found.contains("FORECAST LIFR AT ALT (LFML)"), qPrintable(found.join(", ")));
    }

    // ---- Schedule and crew --------------------------------------------------------------------------
    static Mission flight(const QString& code, const QString& from, const QString& to, const QString& departure, const QString& aircraft,
                          const QString& captain, MissionStatus status = MissionStatus::Scheduled) {
        Mission m;
        m.id = m.missionCode = code;
        m.status = status;
        m.departureAirportId = from;
        m.arrivalAirportId = to;
        m.departureDateTimeUtc = departure;
        m.aircraftId = aircraft;
        m.captainName = captain;
        return m;
    }
    static QDateTime at(const QString& utc) { return parseUtcDateTime(utc); }
    static QStringList titles(const QList<MissionAlert>& alerts) {
        QStringList out;
        for (const MissionAlert& a : alerts) out << a.title;
        return out;
    }

    void scheduleFindsConflicts() {
        AppData d;
        d.airports = {makeAirport("LFAA", 48, 2), makeAirport("LFBB", 48, 5)};
        const QString a = d.airports[0].id, b = d.airports[1].id;
        d.missions = {flight("M1", a, b, "2026-12-20T08:00", "jet", "Ann"), flight("M2", b, a, "2026-12-20T12:00", "jet", "Ann"),
                      flight("D1", a, b, "2026-12-20T12:10", "jet", "Ann", MissionStatus::Draft),
                      flight("C1", a, b, "2026-12-20T12:10", "jet", "Ann", MissionStatus::Cancelled)};
        const QHash<QString, QDateTime> arrivals{{"M1", at("2026-12-20T09:30")}, {"M2", at("2026-12-20T13:30")}, {"D1", at("2026-12-20T13:40")}, {"C1", at("2026-12-20T13:40")}};
        const Schedule s(d, arrivals);
        QCOMPARE(s.flights().size(), 3); // without the cancelled one
        QVERIFY(s.alertsFor(d.missions[0], arrivals["M1"]).isEmpty());
        QVERIFY(s.alertsFor(d.missions[1], arrivals["M2"]).isEmpty()); // a draft does not block it

        QCOMPARE(titles(s.alertsFor(flight("X", b, a, "2026-12-20T09:00", "jet", "ann "), at("2026-12-20T10:00"))),
                 QStringList({"AIRCRAFT DOUBLE BOOKED", "CREW DOUBLE BOOKED"}));
        QCOMPARE(titles(s.alertsFor(flight("X", b, a, "2026-12-20T09:00", "other", "Bob"), at("2026-12-20T10:00"))), QStringList());
        QCOMPARE(titles(s.alertsFor(flight("X", a, b, "2026-12-20T10:00", "jet", "Bob"), at("2026-12-20T11:00"))),
                 QStringList({"AIRCRAFT NOT AT DEPARTURE"})); // it is at LFBB after M1
        QVERIFY(s.alertsFor(flight("X", a, b, "2026-12-20T10:00", "jet", "Bob"), at("2026-12-20T11:00")).first().detail.contains("at LFBB, not at LFAA"));
        QCOMPARE(titles(s.alertsFor(flight("X", b, a, "2026-12-20T09:30", "jet", "Ann"), at("2026-12-20T12:00"))),
                 QStringList({"SHORT TURNAROUND"})); // one right after the other
        QVERIFY(s.alertsFor(flight("X", b, a, "2026-12-20T10:00", "jet", "Ann"), at("2026-12-20T12:00")).isEmpty());
        QVERIFY(s.alertsFor(flight("X", b, a, "2026-12-20T09:00", "jet", "Ann", MissionStatus::Completed), at("2026-12-20T10:00")).isEmpty());
    }

    void nextStepLeadsToTheLogbook() {
        Airport dep = makeAirport("LFPB", 48.97, 2.44), arr = makeAirport("LFMN", 43.66, 7.21);
        Aircraft ac;
        ac.id = "ac";
        ac.cruiseSpeedKts = 400;
        Mission m;
        m.status = MissionStatus::Draft;
        MissionInputs in;
        const QDateTime now = at("2026-12-15T12:00");
        const auto step = [&]() { return nextStepOf(m, in, computeMissionMetrics(m, in), now); };
        QCOMPARE(step().text, QString("Choose the airports."));
        in.dep = &dep;
        in.arr = &arr;
        QCOMPARE(step().text, QString("Choose an aircraft."));
        in.ac = &ac;
        QCOMPARE(step().text, QString("Choose the departure time."));
        m.departureDateTimeUtc = "2026-12-18T12:00";
        QCOMPARE(step().text, QString("Name the captain."));
        m.captainName = "Ann";
        QVERIFY2(step().text.startsWith("Attach a route"), qPrintable(step().text));
        m.proposedRoute.hasRoute = true;
        QCOMPARE(step().action, NextStep::ChangeStatus);
        QVERIFY(step().status == MissionStatus::Scheduled);
        m.status = MissionStatus::Scheduled;
        QCOMPARE(step().action, NextStep::Nothing); // the weather would be too early
        QVERIFY(step().text.contains("2026-12-17 12:00Z"));

        m.departureDateTimeUtc = "2026-12-15T14:00";
        QCOMPARE(step().action, NextStep::FetchWeather);
        StationWeather wx;
        wx.icao = "LFPB";
        m.weather.stations = {wx};
        m.weather.fetchedAtUtc = "2026-12-15T11:50Z";
        QVERIFY(step().status == MissionStatus::Briefed);
        m.status = MissionStatus::Briefed;
        QVERIFY(step().status == MissionStatus::Released);
        m.weather.fetchedAtUtc = "2026-12-15T08:00Z";
        QCOMPARE(step().action, NextStep::FetchWeather);
        m.weather.fetchedAtUtc = "2026-12-15T11:50Z";
        m.status = MissionStatus::Released;
        QVERIFY(step().status == MissionStatus::InFlight);
        m.status = MissionStatus::InFlight;
        QCOMPARE(step().action, NextStep::PostFlight);
        m.status = MissionStatus::Completed;
        QCOMPARE(step().action, NextStep::Debrief);
        m.status = MissionStatus::Scheduled;
        m.departureDateTimeUtc = "2026-12-14T14:00";
        QVERIFY(step().text.startsWith("The departure time has passed"));
    }

    void turnaroundsNeedTime() {
        AppData d;
        d.airports = {makeAirport("LFAA", 48, 2), makeAirport("LFBB", 48, 5)};
        const QString a = d.airports[0].id, b = d.airports[1].id;
        d.missions = {flight("M1", a, b, "2026-12-20T08:00", "jet", "Ann")};
        const QHash<QString, QDateTime> arrivals{{"M1", at("2026-12-20T09:30")}};
        const Mission next = flight("M2", b, a, "2026-12-20T10:00", "jet", "Ann");
        const auto alerts = [&]() { return Schedule(d, arrivals).alertsFor(next, at("2026-12-20T11:30")); };
        QVERIFY(alerts().isEmpty());
        d.settings.minTurnaroundMin = 45;
        QCOMPARE(titles(alerts()), QStringList({"SHORT TURNAROUND"}));
        QVERIFY(alerts().first().detail.contains("30 minutes on the ground, the airline plans 45"));
        d.settings.minTurnaroundMin = 0;
        QVERIFY(alerts().isEmpty());

        // It landed 40 minutes late: the next one cannot leave on time
        d.settings.minTurnaroundMin = 30;
        d.missions.first().status = MissionStatus::Completed;
        d.missions.first().postFlight = flightRecord("2026-12-20T08:40", "2026-12-20T08:50", "2026-12-20T10:00", "2026-12-20T10:10");
        QCOMPARE(titles(alerts()), QStringList({"SHORT TURNAROUND"}));
        QVERIFY2(alerts().first().detail.contains("Move it by 40 minutes"), qPrintable(alerts().first().detail));
        // Flown in the evening instead: that says nothing about the plan
        d.missions.first().postFlight = flightRecord("2026-12-20T18:40", "2026-12-20T18:50", "2026-12-20T20:00", "2026-12-20T20:10");
        QVERIFY(alerts().isEmpty());
    }

    void aFlightCanBeTypedInOneLine() {
        Airport p, g, n;
        p.id = "p"; p.icao = "LFPB"; p.iata = "LBG";
        g.id = "g"; g.icao = "LSGG"; g.iata = "GVA";
        n.id = "n"; n.icao = "LFMN";
        Aircraft jet;
        jet.id = "jet";
        jet.tailNumber = "F-HVLD";
        const QDateTime now = parseUtcDateTime("2026-12-23T10:20");
        const auto read = [&](const QString& text) {
            const auto f = readTypedFlight(text, {p, g, n}, {jet}, now);
            return f ? f->departureAirportId + f->arrivalAirportId + f->aircraftId + " " + f->departureUtc.toString("dd.MM.yy HH:mm") : QString();
        };
        QCOMPARE(read("LFPB LSGG"), QString("pg 23.12.26 12:00"));
        QCOMPARE(read("lbg gva 14:05"), QString("pg 23.12.26 14:05"));
        QCOMPARE(read("LFPB to LSGG 0830z"), QString("pg 24.12.26 08:30")); // that time has passed today
        QCOMPARE(read("LFPB LSGG today 0830"), QString("pg 23.12.26 08:30")); // but this was said
        QCOMPARE(read("fhvld LFMN LFPB tomorrow 930"), QString("npjet 24.12.26 09:30"));
        QCOMPARE(read("LFPB LFMN 5/1 0900"), QString("pn 05.01.27 09:00"));
        QCOMPARE(read("LFPB LFMN 2026-12-31"), QString("pn 31.12.26 12:00"));
        for (const QString& other : {QString(), QString("LFPB"), QString("LFPB nice"), QString("LFPB LSGG LFMN"), QString("LFPB LSGG 2561"), QString("LFPB LSGG 31/2"), QString("LFPB LSGG print")}) {
            QVERIFY2(read(other).isEmpty(), qPrintable(other));
        }
        const auto late = readTypedFlight("LFPB LSGG", {p, g}, {}, parseUtcDateTime("2026-12-31T23:10"));
        QCOMPARE(late->departureUtc, parseUtcDateTime("2027-01-01T01:00"));
    }

    void theDepartureIsCheckedAgainstThePlan() {
        Airport dep;
        dep.icao = "LFPB";
        dep.latitude = 48.97;
        dep.longitude = 2.44;
        MissionMetrics plan;
        plan.fuel.available = true;
        plan.fuel.taxiFuelLbs = 100;
        plan.fuel.tripFuelLbs = 900;
        plan.fuel.totalRequiredLbs = 1800;
        plan.wb.available = true;
        plan.wb.zeroFuel.weightLbs = 6200;
        plan.wb.takeoff.limitLbs = 8645;
        plan.wb.landing.limitLbs = 8000;
        XPlaneAircraftState st;
        st.latitude = dep.latitude;
        st.longitude = dep.longitude;
        const auto check = [&](double fuel, double zeroFuel) {
            st.fuelTotalLbs = fuel;
            st.grossWeightLbs = fuel + zeroFuel;
            return departureProblems(plan, &dep, nullptr, st).value_or(QStringList("nothing"));
        };
        QCOMPARE(check(1800, 6200), QStringList("nothing")); // X-Plane is not connected
        st.valid = true;
        QVERIFY(check(1800, 6200).isEmpty());
        QVERIFY(check(1790, 6230).isEmpty()); // not to the pound
        QCOMPARE(check(72, 6200), QStringList("Fuel 72 lb: 1728 lb less than planned."));
        QCOMPARE(check(1800, 5800), QStringList("Loaded 400 lb less than planned (without fuel)."));
        QCOMPARE(check(2800, 6200), QStringList("255 lb over the max takeoff weight."));
        plan.wb.landing.limitLbs = 7500;
        QCOMPARE(check(2400, 6200), QStringList("100 lb over the max landing weight on arrival."));
        st.engineRunning = true;
        QVERIFY(check(1705, 6200).isEmpty()); // the taxi fuel is on its way out
        st.latitude += 1.0;
        QCOMPARE(check(1705, 6200), QStringList("The aircraft is 60 NM away from LFPB."));
        st.onGround = false;
        QCOMPARE(check(1705, 6200), QStringList("nothing"));
    }

    void theAircraftInTheSimulatorIsCompared() {
        Aircraft ac;
        ac.icaoType = "c510";
        ac.wb.bowLbs = 5600;
        ac.wb.mtowLbs = 8645;
        QVERIFY(differencesFromSim(ac, {}).isEmpty()); // X-Plane says nothing
        QVERIFY(differencesFromSim(ac, {"C510", 5400, 8645}).isEmpty());
        QVERIFY(differencesFromSim(ac, {"", 5400, 8700}).isEmpty());
        QCOMPARE(differencesFromSim(ac, {"C172", 1600, 2550}), QStringList("X-Plane has a C172 loaded, planned is a C510."));
        QVERIFY(differencesFromSim(ac, {"C510", 5600, 8645}).value(0).contains("no room for a crew"));
        QVERIFY(differencesFromSim(ac, {"C510", 4000, 8645}).value(0).contains("1600 lb over empty"));
        QCOMPARE(differencesFromSim(ac, {"C510", 5700, 9600}).size(), 2);
        ac.wb = {};
        QVERIFY(differencesFromSim(ac, {"C510", 5400, 8645}).isEmpty()); // nothing to compare with
    }

    void reportsAreReadInPlainWords() {
        const auto one = [](const QString& raw) { return weatherInWords(raw).value(0); };
        QStringList lines = weatherInWords("METAR LFPB 151930Z AUTO 24012G22KT 210V270 3000 R27/0600V1200U -RADZ BR BKN008 OVC020CB 09/M02 Q1013 "
                                           "TEMPO FM2030 1500 +TSRAGR RMK 0500 FG");
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines[0], QString("Wind from the southwest (240°), 12 knots with gusts of 22; its direction between 210° and 270°; visibility 3,000 metres; "
                                   "on runway 27 a visual range of 600 to 1,200 metres; light rain and drizzle; mist; broken clouds at 800 feet; "
                                   "overcast at 2,000 feet (thunderclouds); 9 °C, dew point -2 °C; QNH 1013 hPa."));
        QCOMPARE(lines[1], QString("At times from 20:30Z: Visibility 1,500 metres; heavy thunderstorm with rain and hail."));
        QCOMPARE(one("KJFK 151951Z 00000KT 1 1/2SM VCSH VV002 A2992"),
                 QString("Calm wind; visibility 1 1/2 miles; showers nearby; sky not visible, vertical visibility 200 feet; altimeter 29.92 inches."));
        QVERIFY(one("EGLL 151920Z 09004KT CAVOK 21/11 Q1022 NOSIG=").endsWith("QNH 1022 hPa; no important change in the next two hours."));

        lines = weatherInWords("TAF LFMN 211100Z 2112/2218 36010KT 9999 SCT030 BECMG 2118/2120 32015KT PROB30 TEMPO 2202/2206 0400 FZFG FM231200 VRB02KT P6SM SKC");
        QCOMPARE(lines.size(), 4);
        QCOMPARE(lines[0], QString("Forecast from 12:00Z on the 21st to 18:00Z on the 22nd: Wind from the north (360°), 10 knots; visibility 10 km or more; "
                                   "scattered clouds at 3,000 feet."));
        QCOMPARE(lines[1], QString("Changing, 18:00Z to 20:00Z on the 21st: Wind from the northwest (320°), 15 knots."));
        QCOMPARE(lines[2], QString("30 % chance, at times, 02:00Z to 06:00Z on the 22nd: Visibility 400 metres; freezing fog."));
        QCOMPARE(lines[3], QString("From 12:00Z on the 23rd: Variable wind, 2 knots; visibility more than 6 miles; no clouds."));
        QVERIFY(weatherInWords("").isEmpty());
        QVERIFY(weatherInWords("nothing of this is a report ///// //// Q////").isEmpty());
    }

    void aPilotIsKnownAtAGlance() {
        AppData data;
        data.airports << makeAirport("LFPB", 48.97, 2.44) << makeAirport("LFMN", 43.67, 7.21);
        CrewMember ann;
        ann.name = "Ann Pilot";
        ann.licenceExpiry = "2026-12-10";
        ann.medicalExpiry = "2027-01-04";
        data.crew << ann;
        const auto flight = [&](const QString& code, const QString& from, const QString& to, MissionStatus status, int landings) {
            Mission m;
            m.id = code;
            m.missionCode = code;
            m.captainName = "ann pilot";
            m.firstOfficerName = "Bob";
            m.departureAirportId = "apt-lfpb";
            m.arrivalAirportId = "apt-lfmn";
            m.departureDateTimeUtc = from;
            m.status = status;
            if (status == MissionStatus::Completed) {
                m.postFlight.recorded = true;
                m.postFlight.offBlockUtc = from;
                m.postFlight.takeoffUtc = from;
                m.postFlight.landingUtc = to;
                m.postFlight.onBlockUtc = to;
                m.postFlight.landings = landings;
            }
            data.missions << m;
            return std::pair(code, parseUtcDateTime(to));
        };
        QHash<QString, QDateTime> arrivals;
        for (const auto& [id, to] : {flight("OLD", "2026-10-01T08:00", "2026-10-01T10:00", MissionStatus::Completed, 1),
                                     flight("TWO", "2026-12-01T08:00", "2026-12-01T11:00", MissionStatus::Completed, 1),
                                     flight("ONE", "2026-12-14T08:00", "2026-12-14T09:30", MissionStatus::Completed, 1),
                                     flight("LEFT", "2026-12-02T08:00", "2026-12-02T09:30", MissionStatus::Scheduled, 0), // never flown
                                     flight("NEXT", "2026-12-16T08:00", "2026-12-16T09:30", MissionStatus::Scheduled, 0),
                                     flight("IDEA", "2026-12-15T12:00", "2026-12-15T13:30", MissionStatus::Draft, 0)}) arrivals.insert(id, to);
        const QDateTime now(QDate(2026, 12, 14), QTime(12, 0), QTimeZone::utc());
        const Schedule schedule(data, arrivals);
        PilotStatus s = schedule.pilotStatus("Ann Pilot", now);
        QCOMPARE(s.lastCode + s.lastIcao, QString("ONELFMN"));
        QCOMPARE(s.nextCode, QString("NEXT"));
        QVERIFY(!s.inFlight);
        QCOMPARE(s.restedFrom, QDateTime(QDate(2026, 12, 14), QTime(21, 0), QTimeZone::utc())); // half an hour, ten hours, one hour
        QCOMPARE(s.minutes7Days, 90);
        QCOMPARE(s.minutes28Days, 270);
        QCOMPARE(s.landings, 3);
        QCOMPARE(s.currentUntil, QDate(2026, 12, 30)); // 90 days after the first of October
        QVERIFY(s.grounded);
        QCOMPARE(s.attention, QStringList({"the licence has expired", "the medical expires in 21 day(s)"}));
        s = schedule.pilotStatus("Bob", now); // a first officer: the landings count for the captain
        QCOMPARE(s.minutes7Days, 90);
        QVERIFY(s.attention.isEmpty());
        QCOMPARE(schedule.pilotStatus("Ann Pilot", now.addDays(20)).landings, 2);
        QVERIFY(schedule.pilotStatus("Ann Pilot", now.addDays(20)).attention.contains("fewer than 3 landings in 90 days"));
        QVERIFY(!schedule.pilotStatus("Nobody", now).lastEnd.isValid());
    }

    void aFlightForXPlaneSaysPlaceAndTime() {
        SimFlight f;
        f.aircraftFile = "Aircraft/C510/C510.acf";
        f.airport = "LFPB";
        f.stand = "K1";
        f.runway = "25"; // the stand wins
        Airport paris = makeAirport("LFPB", 48.97, 2.44);
        paris.timeZone = "Europe/Paris";
        const QDateTime when(QDate(2026, 12, 15), QTime(7, 30), QTimeZone::utc());
        f.localTime = airportClock(paris, when);
        QCOMPARE(simFlightJson(f), QByteArray("{\"aircraft\":{\"path\":\"Aircraft/C510/C510.acf\"},\"local_time\":{\"day_of_year\":348,\"time_in_24_hours\":8.5},"
                                              "\"ramp_start\":{\"airport_id\":\"LFPB\",\"ramp\":\"K1\"}}"));
        f.stand.clear();
        f.localTime.reset();
        QCOMPARE(simFlightJson(f), QByteArray("{\"aircraft\":{\"path\":\"Aircraft/C510/C510.acf\"},\"runway_start\":{\"airport_id\":\"LFPB\",\"runway\":\"25\"},"
                                              "\"use_system_time\":true}"));
        Airport unknown = makeAirport("XXXX", 10.0, -76.0); // no zone: five hours behind
        QCOMPARE(airportClock(unknown, when).time(), QTime(2, 30));
    }

    void departureTimesAreCompared() {
        const QDateTime planned(QDate(2026, 12, 15), QTime(20, 7), QTimeZone::utc());
        QList<QDateTime> times = departureTimesAround(planned, 2, 2, 60);
        QStringList clock;
        for (const QDateTime& t : times) clock << t.toString("HH:mm");
        QCOMPARE(clock, QStringList({"18:00", "19:00", "20:00", "20:07", "21:00", "22:00"}));
        QCOMPARE(departureTimesAround(planned.addSecs(-7 * 60), 0, 1, 30).size(), 3); // the planned time only once
        QCOMPARE(departureTimesAround(planned, 0, 0, 60).last(), planned);
        QVERIFY(departureTimesAround({}, 2, 2, 60).isEmpty());

        Mission m;
        m.departureDateTimeUtc = "2026-12-15T20:07";
        const Airport dep = makeAirport("LFPB", 48.97, 2.44);
        const DepartureComparison r = compareDepartures(m, &dep, nullptr, times, [](const Mission& then) {
            MissionMetrics met;
            const QDateTime etd = parseUtcDateTime(then.departureDateTimeUtc);
            met.etaUtc = etd.addSecs(3600);
            met.alerts << MissionAlert{AlertLevel::Danger, "TOO HEAVY", ""} << MissionAlert{AlertLevel::Info, "NOTE", ""};
            if (etd.time() < QTime(19, 0)) met.alerts << MissionAlert{AlertLevel::Warning, "CREW BUSY", ""};
            if (etd.time() > QTime(20, 0)) met.alerts << MissionAlert{AlertLevel::Danger, "CLOSED", ""};
            return met;
        });
        QCOMPARE(r.always, QStringList("TOO HEAVY"));
        QCOMPARE(r.best, 2); // 20:00 is as good as 19:00 and nearer
        QVERIFY(r.choices[3].planned && r.choices[3].dangers == 1 && r.choices[3].warnings == 0);
        QCOMPARE(r.choices[0].warnings, 1);
        QCOMPARE(r.choices[0].etaUtc, times[0].addSecs(3600));
        QVERIFY(r.choices[2].alerts.isEmpty() && r.choices[2].departure.night);
    }

    void openingHoursAreReadInLocalTime() {
        for (const char* wrong : {"", "always", "6-23", "Mon", "Mon-Fri", "25:00-26:00", "08:00-12:00, Sat", "SR-SR", "Foo 08:00-10:00"}) QVERIFY2(!parseOpeningHours(wrong), wrong);
        for (const char* good : {"H24", "0600-2300", "6:00 - 23:00", "sr-ss", "Mon-Fri 07:00-20:00; Sat 09:00-12:00 14:00-18:00", "SR-22:00", "Mon H24"}) QVERIFY2(parseOpeningHours(good), good);

        Airport a = makeAirport("LFPO", 48.72, 2.38);
        a.timeZone = "Europe/Paris"; // UTC+1 in December
        const auto utc = [](int day, int h, int min) { return QDateTime(QDate(2026, 12, day), QTime(h, min), QTimeZone::utc()); };
        QVERIFY(!openState(a, utc(15, 3, 0)).known);
        a.openingHours = "06:00-23:30";
        OpenState s = openState(a, utc(15, 3, 0)); // a Tuesday, 04:00
        QVERIFY(s.known && !s.open);
        QCOMPARE(s.nextOpen, utc(15, 5, 0));
        QCOMPARE(s.lastClose, utc(14, 22, 30));
        QCOMPARE(openTimeText(a, s.nextOpen), QString("TUE 06:00 LOCAL (05:00Z)"));
        s = openState(a, utc(15, 22, 29));
        QVERIFY(s.open);
        QCOMPARE(s.closes, utc(15, 22, 30));
        QVERIFY(!openState(a, utc(15, 22, 30)).open);

        a.openingHours = "Mon-Fri 08:00-12:00 14:00-18:00, Sat 09:00-12:00";
        QVERIFY(!openState(a, utc(15, 12, 0)).open);  // the lunch break
        QVERIFY(openState(a, utc(15, 13, 0)).open);
        s = openState(a, utc(19, 12, 0));             // Saturday afternoon
        QVERIFY(!s.open);
        QCOMPARE(s.nextOpen, utc(21, 7, 0));
        a.openingHours = "Fri-Sat 20:00-02:00";       // over midnight, counted to the day it starts on
        QVERIFY(openState(a, utc(20, 0, 30)).open);
        QVERIFY(!openState(a, utc(18, 0, 30)).open);
        a.openingHours = "Mon-Wed H24";               // three days are one time
        QCOMPARE(openState(a, utc(15, 3, 0)).closes, utc(16, 23, 0));
        a.openingHours = "H24";
        QVERIFY(openState(a, utc(15, 3, 0)).open && !openState(a, utc(15, 3, 0)).closes.isValid());
        a.openingHours = "SR-SS";
        QVERIFY(!openState(a, utc(15, 7, 0)).open);
        QVERIFY(openState(a, utc(15, 12, 0)).open);
        QVERIFY(!openState(a, utc(15, 17, 0)).open);
        a.latitude = 80.0;                            // no sun at all in December
        QVERIFY(!openState(a, utc(15, 12, 0)).open);
        QVERIFY(!openState(a, utc(15, 12, 0)).nextOpen.isValid());
    }

    void aMissionOutsideTheOpeningHoursGetsAnAlert() {
        Airport dep = makeAirport("LFPB", 48.97, 2.44), arr = makeAirport("LFPO", 48.72, 2.38);
        arr.timeZone = "Europe/Paris";
        arr.openingHours = "06:00-23:30";
        Mission m;
        m.status = MissionStatus::Scheduled;
        m.departureDateTimeUtc = "2026-12-15T22:40";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        const auto alert = [&](const QString& start) {
            const MissionMetrics met = computeMissionMetrics(m, in);
            for (const MissionAlert& a : met.alerts) if (a.title.startsWith(start)) return a.title + "|" + a.detail;
            return QString();
        };
        const QString closed = alert("AIRPORT NOT OPEN");
        QVERIFY(closed.startsWith("AIRPORT NOT OPEN AT THAT TIME (ARR LFPO)|LFPO is open 06:00-23:30 (local time)."));
        QVERIFY2(closed.contains("It opens on WED 06:00 LOCAL (05:00Z). Leave at 16 Dec 04:"), qPrintable(closed));
        m.departureDateTimeUtc = "2026-12-15T12:00";
        QVERIFY(alert("AIRPORT NOT OPEN").isEmpty() && alert("LFPO CLOSES").isEmpty());
        const MissionMetrics met = computeMissionMetrics(m, in);
        m.departureDateTimeUtc = QDateTime(QDate(2026, 12, 15), QTime(22, 20), QTimeZone::utc()).addSecs(-met.estimatedMinutes * 60).toString("yyyy-MM-ddTHH:mm");
        QVERIFY(alert("LFPO CLOSES 10 MIN AFTER THE ARRIVAL").contains("a delay does not fit"));
        m.departureDateTimeUtc = "2026-12-15T22:40";
        m.status = MissionStatus::Completed;
        QVERIFY(alert("AIRPORT NOT OPEN").isEmpty());
    }

    void theAtcFlightPlanHasTheIcaoForm() {
        Airport dep = makeAirport("LFPB", 48.97, 2.44), arr = makeAirport("LFMN", 43.67, 7.21), alt = makeAirport("LFML", 43.44, 5.22);
        Aircraft ac;
        ac.tailNumber = "F-HVLD";
        ac.icaoType = "C510";
        Mission m;
        m.departureDateTimeUtc = "2026-12-15T08:05";
        m.captainName = "Ann";
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.departureIdent = "LFPB";
        m.proposedRoute.destinationIdent = "LFMN";
        m.proposedRoute.routeString = "LFPB/25 NOVAN UM133 ABUDA DCT 47N005E LFMN";
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        in.alt = &alt;
        in.ac = &ac;
        in.airlineName = "Aéro-Taxi";
        MissionMetrics met;
        met.estimatedMinutes = 83;
        met.cruiseAltitudeFt = 35000;
        met.paxCount = 3;
        met.fuel.available = true;
        met.fuel.mtowLbs = 8645;
        met.fuel.taxiFuelLbs = 100;
        met.fuel.totalRequiredLbs = 1900;
        met.flightProfile = FlightProfile{};
        met.flightProfile->valid = true;
        met.flightProfile->cruiseKtas = 335;
        AtcFlightPlan plan = atcFlightPlan(m, in, met, {}, "New (pilot)");
        QCOMPARE(plan.text, QString("(FPL-FHVLD-IN\n-C510/L-SDFGRWY/S\n-LFPB0805\n-N0335F350 NOVAN UM133 ABUDA DCT 47N005E\n-LFMN0123 LFML\n"
                                    "-PBN/B2D2O2S1 DOF/261215 REG/FHVLD OPR/AERO TAXI RMK/NEW PILOT)"));
        QVERIFY(plan.problems.isEmpty());
        QCOMPARE(plan.persons, 4);
        QVERIFY(plan.enduranceMin > 60);
        const QUrl url = vatsimPrefileUrl(plan);
        QCOMPARE(url.host(), QString("my.vatsim.net"));
        QVERIFY(url.toEncoded().contains("raw=%28FPL-FHVLD-IN%20-C510%2FL-SDFGRWY%2FS%20"));
        QVERIFY(url.toEncoded().contains("&fuel_time=0"));

        // As the pilot files it, and with an airport and a type that have no code
        ac.atc = {"vla 12", "SGY/C", ""};
        ac.icaoType.clear();
        ac.model = "Home-Built";
        arr.icao = "LF0651";
        arr.name = "Pré";
        m.proposedRoute = {};
        met.fuel.mtowLbs = 40000;
        met.cruiseAltitudeFt = 9000;
        m.flightType = "Owner Flight";
        plan = atcFlightPlan(m, in, met);
        QCOMPARE(plan.text, QString("(FPL-VLA12-IG\n-ZZZZ/M-SGY/C\n-LFPB0805\n-N0335A090 DCT\n-ZZZZ0123 LFML\n"
                                    "-DEST/LF0651 PRE DOF/261215 REG/FHVLD TYP/HOME BUILT)"));
        QCOMPARE(plan.problems.size(), 2); // no type, no route

        plan = atcFlightPlan(Mission{}, MissionInputs{}, MissionMetrics{});
        QVERIFY(plan.text.startsWith("(FPL-") && plan.problems.size() >= 5);
    }

    void aFuelStopIsOnTheWay() {
        // Along the equator: 1200 NM, a degree is 60 NM
        const auto field = [](const QString& icao, double lat, double lon, int runway) { return Airfield{icao, lat, lon, runway, 0}; };
        const QList<Airfield> world{field("DEPA", 0, 0, 9000), field("ARRV", 0, 20, 9000), field("NEAR", 0, 2, 9000), field("HALF", 1, 10, 9000),
                                    field("SHRT", 0, 10, 2500), field("AWAY", 8, 10, 9000), field("THRD", 0, 7, 9000)};
        Airport own;
        own.id = "own";
        own.icao = "OWNE";
        own.latitude = 0.5;
        own.longitude = 13.0;
        own.longestRunwayFt = 8000;
        FuelStopRequest r;
        r.from = world[0];
        r.to = world[1];
        r.minRunwayFt = 4000;
        const auto codes = [&] {
            QStringList out;
            for (const FuelStopPlace& p : fuelStopPlaces(world, {own}, r)) out << p.field.icao;
            return out;
        };
        QCOMPARE(codes(), QStringList({"HALF", "OWNE", "THRD"})); // not too near, too short or out of the way
        r.longestLegNm = 700;
        QCOMPARE(codes(), QStringList({"HALF"}));
        const FuelStopPlace half = fuelStopPlaces(world, {}, r).first();
        QVERIFY(half.detourNm > 1.0 && half.detourNm < 10.0);
        QVERIFY(std::abs(half.firstNm - half.secondNm) < 1.0);

        Mission m;
        m.id = "m1";
        m.departureAirportId = "a";
        m.arrivalAirportId = "b";
        m.alternateAirportId = "c";
        m.arrivalFbo = "Jet Center";
        m.passengers << Passenger{};
        m.passengers.first().id = "p1";
        m.proposedRoute.hasRoute = true;
        m.agreedPrice = 10001;
        const SplitMission s = splitAt(m, "stop", 0.25);
        QCOMPARE(s.first.id, QString("m1"));
        QCOMPARE(s.first.arrivalAirportId, QString("stop"));
        QVERIFY(s.first.alternateAirportId.isEmpty() && s.first.arrivalFbo.isEmpty() && !s.first.proposedRoute.hasRoute);
        QVERIFY(s.second.id.isEmpty() && s.second.tripId == "m1");
        QCOMPARE(s.second.departureAirportId, QString("stop"));
        QCOMPARE(s.second.arrivalAirportId, QString("b"));
        QCOMPARE(s.second.alternateAirportId, QString("c"));
        QCOMPARE(s.second.arrivalFbo, QString("Jet Center"));
        QCOMPARE(s.second.passengers.size(), 1);
        QVERIFY(s.second.passengers.first().id.isEmpty());
        QCOMPARE(s.first.agreedPrice + s.second.agreedPrice, 10001);
        QVERIFY(s.first.agreedPrice < s.second.agreedPrice);
    }

    void passengersRateTheFlight() {
        Mission m;
        m.passengers << Passenger{};
        FlightLog log;
        QVERIFY(!ratePassengers(m, log, 0, false)); // no landing was seen
        log.touchdown.contacts = 1;
        log.touchdown.rateFpm = 80;
        const auto points = [&](std::optional<int> late, bool diverted) { return ratePassengers(m, log, late, diverted)->points; };
        QCOMPARE(points(0, false), 100);
        QCOMPARE(points({}, false), 95);
        QCOMPARE(points(10, false), 95);
        QVERIFY(points(20, false) > points(60, false));
        QVERIFY(points(600, false) >= 50);
        QCOMPARE(points(0, true), 55);
        log.maxBumpG = 1.2;
        QCOMPARE(points(0, false), 80);
        log.touchdown.rateFpm = 900;
        log.touchdown.contacts = 9;
        QCOMPARE(points(600, true), 0); // never below

        QList<FlownFlight> flights(2);
        flights[0].passengerPoints = flights[1].passengerPoints = 60;
        QVERIFY(!reputationOf(flights));
        flights << FlownFlight{} << flights[0];
        QCOMPARE(reputationOf(flights).value_or(0), 60);
        QCOMPARE(totalsOf(flights).passengerPoints.value_or(0), 60);
        for (int i = 0; i < 20; ++i) {
            FlownFlight good;
            good.passengerPoints = 100;
            flights << good;
        }
        QCOMPARE(reputationOf(flights).value_or(0), 100); // the old ones are forgotten
        QCOMPARE(pricePercentFor(80), 100);
        QCOMPARE(pricePercentFor(100), 110);
        QCOMPARE(pricePercentFor(0), 75);
    }

    void theFuelInTheTanksIsKnownFromTheFlightBefore() {
        const auto flight = [](const QString& id, const QString& etd, int fuelIn) {
            Mission m;
            m.id = m.missionCode = id;
            m.aircraftId = "ac";
            m.departureDateTimeUtc = etd;
            m.status = fuelIn > 0 ? MissionStatus::Completed : MissionStatus::Scheduled;
            m.postFlight.recorded = fuelIn > 0;
            m.postFlight.fuelInLbs = fuelIn;
            return m;
        };
        const Mission next = flight("C", "2026-12-20T10:00", 0);
        QList<Mission> all{flight("A", "2026-12-18T10:00", 600), next, flight("B", "2026-12-19T10:00", 847)};
        QCOMPARE(fuelInTanksBefore(all, next).lbs, 847);
        QCOMPARE(fuelInTanksBefore(all, next).from, QString("B"));
        QCOMPARE(fuelInTanksBefore(all, all[0]).lbs, 0); // flown
        all << flight("D", "2026-12-20T06:00", 0);       // still to fly in between
        QCOMPARE(fuelInTanksBefore(all, next).lbs, 0);
        all.last().status = MissionStatus::Cancelled;
        QCOMPARE(fuelInTanksBefore(all, next).lbs, 847);

        FuelPlan plan;
        plan.available = true;
        plan.totalRequiredLbs = 1800;
        plan.totalRequiredGal = 269;
        QCOMPARE(describeUplift(plan), QString());
        plan.inTanks = {847, "B"};
        QCOMPARE(describeUplift(plan), QString("953 LB (~142 GAL) more, 847 LB are left from B"));
        plan.inTanks.lbs = 2000;
        QCOMPARE(describeUplift(plan), QString("NONE, 2000 LB are left from B, 200 more than needed"));
    }

    void terminalsAreKnownFromEarlierMissions() {
        Mission a = flight("M1", "x", "y", "2026-12-20T08:00", "jet", "Ann"), b = a, c = flight("M3", "y", "x", "2026-12-20T08:00", "jet", "Ann");
        a.departureFbo = "Jet  Aviation ";
        a.arrivalFbo = "Other";
        b.departureFbo = "Signature";
        c.arrivalFbo = "signature";
        QCOMPARE(knownTerminals({a, b, c}, "x"), QStringList({"signature", "Jet Aviation"}));
        QVERIFY(knownTerminals({a, b, c}, "").isEmpty() && knownTerminals({a}, "z").isEmpty());
    }

    void aLateArrivalShowsOnTheNextFlight() {
        AppData d;
        d.airports = {makeAirport("LFAA", 48, 2), makeAirport("LFBB", 48, 5)};
        const QString a = d.airports[0].id, b = d.airports[1].id;
        const Mission now = flight("M1", a, b, "2026-12-20T08:00", "jet", "Ann", MissionStatus::InFlight);
        d.missions = {now, flight("M3", a, b, "2026-12-20T18:00", "jet", "Ann"), flight("M2", b, a, "2026-12-20T10:15", "jet", "Ann")};
        d.settings.minTurnaroundMin = 30;
        const QHash<QString, QDateTime> arrivals{{"M1", at("2026-12-20T09:30")}, {"M2", at("2026-12-20T11:30")}, {"M3", at("2026-12-20T19:30")}};
        const Schedule schedule(d, arrivals);
        auto o = schedule.arrivalOutlook(now, at("2026-12-20T09:25"));
        QVERIFY(o && o->delayMin == -5 && !o->nextIsLate);
        QCOMPARE(o->next, QString("M2 leaves at 10:15Z: 0h 50m on the ground"));
        o = schedule.arrivalOutlook(now, at("2026-12-20T09:55"));
        QVERIFY(o && o->delayMin == 25 && o->nextIsLate);
        QCOMPARE(o->next, QString("M2 leaves at 10:15Z: 0h 20m on the ground, the airline plans 30 min"));
        o = schedule.arrivalOutlook(now, at("2026-12-20T10:35"));
        QCOMPARE(o->next, QString("M2 leaves at 10:15Z: 0h 20m before this one lands"));
        QVERIFY(!schedule.arrivalOutlook(now, at("2026-12-20T14:00"))); // flown at another time
        QVERIFY(!schedule.nextOf(d.missions[1]));

        // The clock of the cockpit, on the nearest day
        XPlaneAircraftState st;
        QVERIFY(!cockpitClockUtc(st, at("2026-12-20T09:30")).isValid());
        st.simZuluSec = 23 * 3600 + 50 * 60;
        QCOMPARE(cockpitClockUtc(st, at("2026-12-20T00:10")), at("2026-12-19T23:50"));
        QCOMPARE(cockpitClockUtc(st, at("2026-12-20T23:10")), at("2026-12-20T23:50"));
        st.simZuluSec = 600;
        QCOMPARE(cockpitClockUtc(st, at("2026-12-20T23:50")), at("2026-12-21T00:10"));
    }

    void crewPapersAndLandingsAreChecked() {
        AppData d;
        CrewMember ann;
        ann.name = "Ann";
        ann.licenceExpiry = "2027-01-10";
        ann.medicalExpiry = "2026-12-19";
        d.crew = {ann};
        Mission flown = flight("F1", "a", "b", "2026-12-01T08:00", "jet", "Ann", MissionStatus::Completed);
        flown.postFlight = flightRecord("2026-12-01T08:00", "2026-12-01T08:10", "2026-12-01T08:50", "2026-12-01T09:00");
        flown.postFlight.actualPic = "Ann";
        flown.postFlight.landings = 2;
        d.missions = {flown};
        Mission next = flight("N", "a", "b", "2026-12-20T08:00", "other", "Ann");
        QCOMPARE(titles(Schedule(d, {}).alertsFor(next, {})), QStringList({"LICENCE EXPIRES SOON", "MEDICAL EXPIRED"}));
        next.passengers.append(Passenger{});
        QVERIFY(titles(Schedule(d, {}).alertsFor(next, {})).contains("LANDING CURRENCY"));
        // A landing in the dark, after landings by day only
        AppData night = d;
        night.airports = {makeAirport("LFAA", 48, 2), makeAirport("LFBB", 48, 5)};
        for (Mission* m : {&night.missions.first(), &next}) {
            m->departureAirportId = night.airports[0].id;
            m->arrivalAirportId = night.airports[1].id;
        }
        const auto atNight = [&](const char* arrival) { return titles(Schedule(night, {}).alertsFor(next, at(arrival))).contains("NIGHT CURRENCY"); };
        QVERIFY(!atNight("2026-12-20T11:00") && atNight("2026-12-20T21:00"));
        night.missions.first().postFlight.landingUtc = "2026-12-01T21:00";
        night.missions.first().postFlight.onBlockUtc = "2026-12-01T21:10";
        QVERIFY(!atNight("2026-12-20T21:00"));
        d.missions.first().postFlight.landings = 3;
        QVERIFY(!titles(Schedule(d, {}).alertsFor(next, {})).contains("LANDING CURRENCY"));
        d.missions.first().postFlight.actualPic.clear(); // the planned captain flew, as in the logbook
        QVERIFY(!titles(Schedule(d, {}).alertsFor(next, {})).contains("LANDING CURRENCY"));
        d.missions.first().postFlight.actualPic = "Carl"; // the logbook gives the landings to the captain
        d.missions.first().postFlight.actualSic = "Ann";
        QVERIFY(titles(Schedule(d, {}).alertsFor(next, {})).contains("LANDING CURRENCY"));
        next.captainName = "Carl";
        next.firstOfficerName = "Ann";
        QVERIFY(!titles(Schedule(d, {}).alertsFor(next, {})).contains("LANDING CURRENCY"));
        next.captainName = "Ann";
        next.firstOfficerName.clear();
        d.missions.first().postFlight.actualPic = "Ann";
        d.missions.first().postFlight.actualSic.clear();
        next.departureDateTimeUtc = "2026-12-19T08:00"; // valid on the last day
        QCOMPARE(titles(Schedule(d, {}).alertsFor(next, {})), QStringList({"LICENCE EXPIRES SOON", "MEDICAL EXPIRES SOON"}));
        next.captainName = "Bob"; // not in the list and no flights: nothing is known
        QVERIFY(Schedule(d, {}).alertsFor(next, {}).isEmpty());
    }

    void dutyAndFlightHoursAreLimited() {
        AppData d;
        QHash<QString, QDateTime> arrivals;
        const auto add = [&](const QString& id, const QString& from, const QString& to, MissionStatus status = MissionStatus::Scheduled) {
            d.missions << flight(id, "a", "b", from, id, "Ann", status);
            arrivals[id] = at(to);
        };
        const auto check = [&](const QString& from, const QString& to, const QString& pilot = "Ann") {
            return titles(Schedule(d, arrivals).alertsFor(flight("N", "a", "b", from, "jet", pilot), at(to)));
        };
        const QStringList tooLong{"CREW DUTY TOO LONG"};
        add("M1", "2026-12-20T07:00", "2026-12-20T09:00");
        QVERIFY(check("2026-12-20T17:00", "2026-12-20T18:30").isEmpty());        // 06:00 to 19:00, 13 h
        QCOMPARE(check("2026-12-20T17:00", "2026-12-20T18:31"), tooLong);
        QCOMPARE(check("2026-12-20T17:00", "2026-12-20T18:31", " ann "), tooLong);
        QVERIFY(check("2026-12-20T17:00", "2026-12-20T18:31", "Bob").isEmpty());
        QCOMPARE(check("2026-12-20T20:29", "2026-12-20T21:00"), tooLong);        // a minute less than 10 h of rest
        QVERIFY(check("2026-12-20T20:30", "2026-12-20T21:00").isEmpty());
        QCOMPARE(check("2026-12-22T06:00", "2026-12-22T17:31"), tooLong);        // one long flight
        Mission both = flight("N", "a", "b", "2026-12-22T06:00", "jet", "Bob");
        both.firstOfficerName = "Carl";
        const auto alerts = Schedule(d, arrivals).alertsFor(both, at("2026-12-22T17:31"));
        QCOMPARE(titles(alerts), tooLong); // one alert for the two of them
        QVERIFY(alerts.first().detail.startsWith("Bob and Carl are on duty from 2026-12-22 05:00Z"));
        add("M2", "2026-12-20T18:00", "2026-12-20T19:00", MissionStatus::Draft); // does not count
        QVERIFY(check("2026-12-21T04:00", "2026-12-21T05:00").isEmpty());
        d.missions.last().status = MissionStatus::Scheduled;
        QCOMPARE(check("2026-12-21T04:00", "2026-12-21T05:00"), tooLong);        // from the 20th on, over three flights
        QVERIFY(Schedule(d, arrivals).alertsFor(flight("N", "a", "b", "2026-12-21T04:00", "jet", "Ann"), at("2026-12-21T05:00")).first().detail.contains("over 3 flights"));
        // Recorded: as flown, by who flew it
        d.missions.last().postFlight = flightRecord("2026-12-20T10:00", "2026-12-20T10:10", "2026-12-20T10:50", "2026-12-20T11:00");
        d.missions.last().postFlight.actualPic = "Ann";
        QVERIFY(check("2026-12-21T04:00", "2026-12-21T05:00").isEmpty());
        d.missions.last().postFlight = flightRecord("2026-12-20T18:00", "2026-12-20T18:10", "2026-12-20T18:50", "2026-12-20T19:00");
        d.missions.last().postFlight.actualPic = "Carl";
        QVERIFY(check("2026-12-21T04:00", "2026-12-21T05:00").isEmpty());
        QCOMPARE(check("2026-12-21T04:00", "2026-12-21T18:00", "Carl"), tooLong);

        d.missions.clear();
        for (int day = 1; day <= 11; ++day) add(QString("L%1").arg(day), QString("2026-12-%1T06:00").arg(day, 2, 10, QChar('0')), QString("2026-12-%1T15:00").arg(day, 2, 10, QChar('0')));
        QVERIFY(check("2026-12-12T06:00", "2026-12-12T07:00").isEmpty()); // 100 h
        QCOMPARE(check("2026-12-12T06:00", "2026-12-12T07:01"), QStringList{"CREW FLIGHT HOURS"});
        QVERIFY(check("2026-12-29T15:00", "2026-12-29T17:00").isEmpty()); // the first is more than 28 days ago
        d.settings.crewLimits = {0, 0, 0};
        QVERIFY(check("2026-12-11T16:00", "2026-12-12T20:00").isEmpty());
    }

    void releaseNeedsFreshWeatherAndRunways() {
        Airport dep = makeAirport("LFAA", 48, 2), arr = makeAirport("LFBB", 48, 5);
        dep.runways = {makeRunway("07", "25", 8000, 70, 250)};
        Mission m = flight("M", dep.id, arr.id, "2026-12-20T08:00", "", "Ann");
        MissionInputs in;
        in.dep = &dep;
        in.arr = &arr;
        const QDateTime now = at("2026-12-20T07:00");
        QStringList c = releaseConcerns(m, in, computeMissionMetrics(m, in), now);
        QCOMPARE(c.size(), 2);
        QVERIFY(c[0].contains("not been fetched") && c[1].startsWith("LFBB has no runway data"));
        m.weather.fetchedAtUtc = "2026-12-20T02:00Z";
        StationWeather wx;
        wx.icao = "LFAA";
        wx.metarRaw = "LFAA 200200Z 24010KT";
        m.weather.stations = {wx};
        QVERIFY(releaseConcerns(m, in, computeMissionMetrics(m, in), now).first().startsWith("The weather is old"));
        m.weather.fetchedAtUtc = "2026-12-20T06:50Z";
        QCOMPARE(releaseConcerns(m, in, computeMissionMetrics(m, in), now).first(), QString("There is no weather report for LFBB."));
    }

    void statisticsAddUp() {
        const auto flown = [](const QString& day, int minutes, std::optional<int> late, std::optional<int> fpm, std::optional<int> fuel) {
            FlownFlight f;
            f.departureIcao = "LFAA";
            f.arrivalIcao = day.endsWith('1') ? "LFBB" : "LFCC";
            f.offBlockUtc = QDateTime(QDate::fromString(day, Qt::ISODate), QTime(23, 30), QTimeZone::utc());
            f.blockMinutes = minutes;
            f.distanceNm = 100;
            f.fuelUsedLbs = 500;
            f.arrivalDelayMin = late;
            f.landingFpm = fpm;
            f.fuelDifferencePct = fuel;
            return f;
        };
        const QList<FlownFlight> flights{flown("2026-01-31", 60, 15, 100, 4), flown("2026-12-01", 90, 16, 400, {}), flown("2026-12-31", 30, -20, 200, -3), flown("2025-12-31", 10, {}, {}, {})};
        const FlightTotals t = totalsOf(flights);
        QCOMPARE(t.flights, 4);
        QCOMPARE(t.blockMinutes, 190);
        QCOMPARE(t.distanceNm, 400);
        QCOMPARE(t.fuelUsedLbs, 2000);
        QCOMPARE(t.airports, 2);
        QCOMPARE(t.onTimePct, std::optional<int>(67));
        QCOMPARE(t.usualLandingFpm, std::optional<int>(200));
        QCOMPARE(t.usualFuelPct, std::optional<int>(1)); // 0.5
        QVERIFY(!totalsOf({}).onTimePct && !totalsOf({}).usualLandingFpm);

        const QList<MonthHours> months = hoursByMonth(flights, 12, QDate(2026, 12, 31));
        QCOMPARE(months.size(), 12);
        QCOMPARE(months.first().month, QDate(2026, 1, 1));
        QCOMPARE(months.first().minutes, 60);
        QCOMPARE(months.last().minutes, 120);
        QCOMPARE(months.last().flights, 2);
        QCOMPARE(months[5].flights, 0);
    }

    void flownRoutesCountBothDirections() {
        FlownFlight out;
        out.placed = true;
        out.departureIcao = "LSGG";
        out.arrivalIcao = "LFPB";
        out.departureLat = 46.2;
        out.arrivalLat = 48.9;
        FlownFlight back = out;
        std::swap(back.departureIcao, back.arrivalIcao);
        std::swap(back.departureLat, back.arrivalLat);
        FlownFlight local = out;
        local.arrivalIcao = "LSGG";
        FlownFlight unknown = out;
        unknown.placed = false;
        const QList<FlownRoute> routes = routesOf({out, local, back, unknown});
        QCOMPARE(routes.size(), 2);
        QCOMPARE(routes[0].icaoA, QString("LFPB"));
        QCOMPARE(routes[0].latA, 48.9);
        QCOMPARE(routes[0].flights, 2);
        QCOMPARE(routes[1].icaoB, QString("LSGG"));
        QCOMPARE(routes[1].flights, 1);
    }

    void chartLinksAreWebPages() {
        QCOMPARE(chartLink("https://chartfox.org/{icao}", "lfpb").toString(), QString("https://chartfox.org/LFPB"));
        QCOMPARE(chartLink(" https://example.com/?a={ICAO}&x=1 ", "KJFK").toString(), QString("https://example.com/?a=KJFK&x=1"));
        QVERIFY(!chartLink("", "LFPB").isValid());
        QVERIFY(!chartLink("https://chartfox.org/", "LFPB").isValid());
        QVERIFY(!chartLink("file:///home/{icao}", "LFPB").isValid());
        QVERIFY(!chartLink("javascript:alert({icao})", "LFPB").isValid());
        QVERIFY(!chartLink("https://chartfox.org/{icao}", "../a").isValid() && !chartLink("https://chartfox.org/{icao}", "").isValid());
    }

    void visibilityIsReadAsWritten() {
        const auto miles = [](const char* text) { return visibilitySm(text).value_or(-1.0); };
        QCOMPARE(miles("CAVOK"), 10.0);
        QCOMPARE(miles("10+"), 10.0);
        QCOMPARE(miles("6+"), 6.0);
        QCOMPARE(miles("3"), 3.0);
        QCOMPARE(miles("1 1/2 SM"), 1.5);
        QCOMPARE(miles("1 1/2"), 1.5);
        QCOMPARE(miles("1/4"), 0.25);
        QCOMPARE(miles("M1/4SM"), 0.25);
        QCOMPARE(miles("2.5SM"), 2.5);
        QVERIFY(std::abs(miles("0800") - 0.497) < 0.001 && std::abs(miles("4000 M") - 2.485) < 0.001);
        QCOMPARE(miles("9999"), 6.2);
        QVERIFY(!visibilitySm("").has_value() && !visibilitySm("////").has_value());
    }

    void moneyOfAFlight() {
        EconomySettings set;
        set.enabled = true;
        set.fuelPricePerGal = 5.0;
        set.crewCostPerHour = 100;
        set.airportFee = 300;
        Airport here, there;
        here.id = "a";
        there.id = "b";
        Aircraft jet;
        jet.charterPricePerHour = 3000;
        jet.costPerHour = 600;
        MissionInputs in;
        in.dep = &here;
        in.arr = &there;
        in.ac = &jet;
        MissionMetrics met;
        met.estimatedMinutes = 120;
        met.fuel.available = true;
        met.fuel.taxiFuelLbs = 100;
        met.fuel.tripFuelLbs = 1240; // 200 gallons with the taxi
        met.fuel.marginLbs = 3000;
        Mission m;
        m.flightType = "Charter";

        const auto plan = plannedMoney(set, m, in, met);
        QVERIFY(plan.has_value());
        QCOMPARE(plan->income, 6000);
        QCOMPARE(plan->fuel, 1000);
        QCOMPARE(plan->aircraft, 1200);
        QCOMPARE(plan->crew, 200);
        QCOMPARE(plan->fees, 300);
        QCOMPARE(plan->result(), 3300);
        QCOMPARE(describeMoney(*plan, "EUR"), QString("+3,300 EUR: 6,000 EUR less fuel 1,000, aircraft 1,200, crew 200 and fees 300"));
        m.flightType = "Ferry / Positioning";
        QCOMPARE(plannedMoney(set, m, in, met)->income, 0);
        m.agreedPrice = 750;
        QCOMPARE(plannedMoney(set, m, in, met)->income, 750);
        QVERIFY(!flownMoney(set, m, in, met));

        // The price stays as planned, the costs follow the flight
        m.agreedPrice = 0;
        m.flightType = "Charter";
        m.postFlight.recorded = true;
        m.postFlight.offBlockUtc = "2026-12-20T10:00";
        m.postFlight.onBlockUtc = "2026-12-20T13:00";
        m.postFlight.fuelOutLbs = 4000;
        m.postFlight.fuelInLbs = 1990;
        m.postFlight.landings = 2;
        const auto flown = flownMoney(set, m, in, met);
        QVERIFY(flown.has_value());
        QCOMPARE(flown->income, 6000);
        QCOMPARE(flown->fuel, 1500);
        QCOMPARE(flown->aircraft, 1800);
        QCOMPARE(flown->fees, 600);

        // Tankering: only towards dearer fuel, within the tanks and the weights
        met.wb.available = true;
        QVERIFY(!tankeringOffer(set, in, met));
        there.fuelPricePerGal = 8.0;
        auto offer = tankeringOffer(set, in, met);
        QVERIFY(offer.has_value());
        QCOMPARE(offer->extraLbs, 3000);
        QCOMPARE(offer->saving, 1057); // 447.8 gal, 8 % of it burned on the way
        met.wb.landing = {"LANDING", 9000, 9500};
        offer = tankeringOffer(set, in, met);
        QCOMPARE(offer->extraLbs, 500); // 543 lb at the takeoff are 500 lb at the landing
        there.fuelPricePerGal = 5.2; // less than what it costs to carry it
        QVERIFY(!tankeringOffer(set, in, met));
        set.enabled = false;
        QVERIFY(!plannedMoney(set, m, in, met));
    }

    void nextLegStartsWhereTheAircraftIs() {
        Mission m = flight("M", "a", "b", "2026-12-20T22:00", "jet", "Ann", MissionStatus::Released);
        m.arrivalFbo = "Jet Centre";
        m.passengers.append(Passenger{});
        const Mission next = nextLegOf(m, at("2026-12-20T23:32"));
        QCOMPARE(next.departureAirportId, QString("b"));
        QCOMPARE(next.departureFbo, QString("Jet Centre"));
        QCOMPARE(next.aircraftId, QString("jet"));
        QCOMPARE(next.captainName, QString("Ann"));
        QCOMPARE(next.departureDateTimeUtc, QString("2026-12-21T00:20"));
        QVERIFY(next.id.isEmpty() && next.missionCode.isEmpty() && next.arrivalAirportId.isEmpty() && next.passengers.isEmpty());
        QVERIFY(!isSignedStatus(next.status));
    }

    void automaticEndOfMissionChecksArrivalEnginesAndBrake() {
        Airport lsgg = makeAirport("LSGG", 46.2381, 6.1089, 1411);
        lsgg.id = "apt-lsgg";

        Mission m = flight("VA-2612-009", "apt-lfpb", lsgg.id, "2026-12-17T10:00", "jet", "Ann", MissionStatus::InFlight);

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
        st.latitude = 46.2450;
        st.longitude = 6.1120;

        // 1. Not eligible before landing
        LiveFlightMilestones airborneMs = ms;
        airborneMs.landingUtc.clear();
        QVERIFY(!evaluateMissionEnd(m, &lsgg, airborneMs, st).eligible);

        // 2. Engines still running -> NOT complete
        st.engineRunning = true;
        st.parkingBrakeSet = true;
        auto chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.eligible);
        QVERIFY(chk.arrivalAirportOk);
        QVERIFY(!chk.enginesOff);
        QVERIFY(!chk.shouldComplete());
        QVERIFY(chk.statusSummary().contains("shut down engines"));

        // 3. Engines off, parking brake NOT set -> NOT complete
        st.engineRunning = false;
        st.parkingBrakeSet = false;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.enginesOff);
        QVERIFY(!chk.parkingBrakeSet);
        QVERIFY(!chk.shouldComplete());
        QVERIFY(chk.statusSummary().contains("set parking brake"));

        // 4. Stopped far from arrival airport (> 5 NM) -> NOT complete
        st.parkingBrakeSet = true;
        st.latitude = 46.40;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(!chk.arrivalAirportOk);
        QVERIFY(chk.distanceToAirportNm > MissionEndCheck::kArrivalAirportMaxDistanceNm);
        QVERIFY(!chk.shouldComplete());

        // 5. At LSGG, engines off, parking brake set -> COMPLETE
        st.latitude = 46.2450;
        chk = evaluateMissionEnd(m, &lsgg, ms, st);
        QVERIFY(chk.arrivalAirportOk);
        QVERIFY(chk.enginesOff);
        QVERIFY(chk.parkingBrakeSet);
        QVERIFY(chk.shouldComplete());
        QVERIFY(chk.statusSummary().contains("LSGG"));
    }

    // ---- Weather charts: SignificantWeather & nearestAltitudeLevel --------------------------------
    void nearestAltitudeLevelPicksClosest() {
        QCOMPARE(weatherLayerInfo(WeatherLayer::Wind).levels.at(nearestAltitudeLevel(34000)), QString("FL340"));
        QCOMPARE(weatherLayerInfo(WeatherLayer::Wind).levels.at(nearestAltitudeLevel(10000)), QString("FL100"));
        QCOMPARE(nearestAltitudeLevel(500), 1); // never picks Surface (0)
        QCOMPARE(weatherLayerInfo(WeatherLayer::Wind).levels.at(nearestAltitudeLevel(52000)), QString("FL530"));
    }

    void significantWeatherFindsStormsTurbulenceAndIcing() {
        auto makeGrid = [](float fill) {
            ForecastGrid g;
            g.northLat = 90.0;
            g.westLon = 0.0;
            g.stepDeg = 1.0;
            g.columns = 360;
            g.rows = 181;
            g.values = QList<float>(static_cast<qsizetype>(g.columns) * g.rows, fill);
            return g;
        };
        auto setRect = [](ForecastGrid& g, int latFrom, int latTo, int lonFrom, int lonTo, float val) {
            for (int lat = latFrom; lat <= latTo; ++lat) {
                const int r = 90 - lat;
                for (int lon = lonFrom; lon <= lonTo; ++lon) {
                    const int c = ((lon % 360) + 360) % 360;
                    g.values[static_cast<qsizetype>(r) * g.columns + c] = val;
                }
            }
        };

        const float kNan = std::numeric_limits<float>::quiet_NaN();
        auto storms = QSharedPointer<WeatherField>::create();
        storms->layer = WeatherLayer::Storms;
        storms->values = makeGrid(kNan);
        storms->stormBaseFt = makeGrid(kNan);
        storms->stormCoverPct = makeGrid(0.0f);
        setRect(storms->values, 48, 50, 4, 6, 38000.0f);
        setRect(storms->stormBaseFt, 48, 50, 4, 6, 4000.0f);
        setRect(storms->stormCoverPct, 48, 50, 4, 6, 40.0f);

        auto turb = QSharedPointer<WeatherField>::create();
        turb->layer = WeatherLayer::Turbulence;
        turb->values = makeGrid(0.05f);
        setRect(turb->values, 52, 54, 1, 3, 0.50f); // off-route severe turbulence

        auto cover = QSharedPointer<WeatherField>::create();
        cover->layer = WeatherLayer::CloudCover;
        cover->values = makeGrid(0.0f);
        setRect(cover->values, 48, 50, 7, 9, 80.0f);

        auto base = QSharedPointer<WeatherField>::create();
        base->layer = WeatherLayer::CloudBase;
        base->values = makeGrid(kNan);
        setRect(base->values, 48, 50, 7, 9, 8000.0f);

        auto tops = QSharedPointer<WeatherField>::create();
        tops->layer = WeatherLayer::CloudTops;
        tops->values = makeGrid(kNan);
        setRect(tops->values, 48, 50, 7, 9, 18000.0f);

        const WeatherFieldSource src = [&](WeatherLayer layer, int level) -> WeatherFieldPtr {
            if (layer == WeatherLayer::Storms) return storms;
            if (layer == WeatherLayer::Turbulence && level == 24) return turb; // FL340
            if (layer == WeatherLayer::CloudCover && level == 2) return cover;
            if (layer == WeatherLayer::CloudBase && level == 2) return base;
            if (layer == WeatherLayer::CloudTops && level == 2) return tops;
            if (layer == WeatherLayer::Temperature && level >= 1) {
                auto t = QSharedPointer<WeatherField>::create();
                t->layer = WeatherLayer::Temperature;
                const double altFt = isaPressureAltitudeFt(altitudeLevelPa(level));
                t->values = makeGrid(static_cast<float>(geo::isaTempC(altFt)));
                return t;
            }
            return {};
        };

        RouteNode dep, arr;
        dep.ident = "LFPB"; dep.latitude = 49.0; dep.longitude = 2.0;
        arr.ident = "EDDP"; arr.latitude = 49.0; arr.longitude = 12.0;
        arr.cumulativeNm = geo::greatCircleNm(dep.latitude, dep.longitude, arr.latitude, arr.longitude);
        const ChartArea box{56.0, 44.0, -2.0, 16.0};
        const SignificantWeather wx = findSignificantWeather(box, 34000, {dep, arr}, src);
        QVERIFY(wx.isValid());
        QVERIFY(wx.missing.isEmpty());
        QVERIFY(wx.areas.size() >= 3);

        // On-route areas are sorted ahead of off-route areas
        QVERIFY(wx.areas.first().onRoute);
        bool sawStorm = false, sawSevTurb = false, sawIcing = false;
        for (const SignificantArea& a : wx.areas) {
            const QStringList lbl = significantAreaLabel(a);
            QCOMPARE(lbl.size(), 2);
            if (a.kind == SignificantArea::Kind::Storm) {
                sawStorm = true;
                QVERIFY(a.onRoute);
                QCOMPARE(lbl[0], QString("CB 40 %"));
                QCOMPARE(lbl[1], QString("TOP FL380"));
            } else if (a.kind == SignificantArea::Kind::Turbulence) {
                sawSevTurb = a.severe;
                QCOMPARE(lbl[0], QString("SEV TURB"));
            } else if (a.kind == SignificantArea::Kind::Icing) {
                sawIcing = true;
                QVERIFY(a.onRoute);
                QCOMPARE(lbl[0], QString("ICE"));
            }
        }
        QVERIFY(sawStorm && sawSevTurb && sawIcing);

        // Missing source reports missing categories cleanly
        const SignificantWeather empty = findSignificantWeather(box, 34000, {dep, arr},
                                                                [](WeatherLayer, int) { return WeatherFieldPtr{}; });
        QVERIFY(empty.isValid());
        QCOMPARE(empty.missing, (QStringList{"storms", "turbulence", "icing"}));
        QVERIFY(empty.areas.isEmpty());
        QVERIFY(wx.hasForecast() && !empty.hasForecast());
    }

    void flightRecorderFollowsOneFlight() {
        Airport dep, arr;
        dep.id = "d";
        dep.latitude = 48.0;
        dep.longitude = 2.0;
        arr.id = "a";
        arr.latitude = 45.0;
        arr.longitude = 2.0;
        const QDateTime t0(QDate(2026, 12, 20), QTime(9, 0), QTimeZone::utc());
        FlightRecorder rec;
        rec.reset("m-1");
        XPlaneAircraftState st;
        st.valid = true;
        st.longitude = 2.0;
        st.fuelTotalLbs = 5000;
        st.engineRunning = true;
        const auto at = [&](double lat, bool onGround, double kts, int sec) {
            st.latitude = lat;
            st.onGround = onGround;
            st.groundSpeedKts = kts;
            st.receivedAtUtc = t0.addSecs(sec);
            return rec.update(st, st.receivedAtUtc, &dep, &arr);
        };
        QVERIFY(!at(46.5, true, 5, 0).recorded); // parked somewhere else
        QVERIFY(rec.track().isEmpty() && !rec.milestones().hasAnyMilestone());
        QVERIFY(at(48.0, true, 10, 60).recorded);
        QCOMPARE(rec.milestones().offBlockUtc, QString("2026-12-20T09:01"));
        QVERIFY(at(48.0, false, 140, 600).tookOff);
        QVERIFY(!at(47.95, false, 300, 640).tookOff);
        // The link is lost at 46.0, and back when the aircraft is parked at the arrival
        for (int i = 1; i <= 39; ++i) at(47.95 - i * 0.05, false, 360, 640 + i * 30);
        const qsizetype points = rec.track().size();
        st.engineRunning = false;
        st.parkingBrakeSet = true;
        const auto step = at(45.0, true, 0, 1810 + 1800);
        QVERIFY(step.landingEstimated && !step.startedAgain && step.trackGrew);
        QCOMPARE(rec.track().size(), points + 1);
        QCOMPARE(rec.milestones().landings, 1);
        QCOMPARE(rec.milestones().takeoffUtc, QString("2026-12-20T09:10"));
        QCOMPARE(rec.milestones().landingUtc, QString("2026-12-20T09:40")); // 60 NM at 360 kt after 09:30
        QCOMPARE(rec.milestones().onBlockUtc, QString("2026-12-20T10:00"));

        // Completed by itself once for this landing
        QVERIFY(rec.canCompleteByItself());
        const PostFlightRecord done = rec.finish(Mission{}, "Capt. Test", st, st.receivedAtUtc, "LFML");
        QVERIFY(validatePostFlight(done).isEmpty());
        QVERIFY(done.remarks.contains("LFML") && done.remarks.contains("an estimate"));
        QVERIFY(!rec.canCompleteByItself());
        rec.allowCompletionAgain();
        QVERIFY(rec.canCompleteByItself());

        // Put into the air elsewhere, then on a ramp: each is a new start
        QVERIFY(at(10.0, false, 300, 3700).startedAgain);
        QCOMPARE(rec.milestones().landings, 0);
        QVERIFY(at(48.0, true, 0, 3701).startedAgain);
        QVERIFY(!rec.milestones().airborneSeen);
        QCOMPARE(rec.milestones().missionId, QString("m-1"));
    }

    void touchdownIsMeasuredWithItsBounces() {
        LandingProbe probe;
        qint64 ms = 1000;
        const auto fly = [&](double fpm, int steps, double g = 1.0) {
            for (int i = 0; i < steps; ++i, ms += 50) {
                probe.verticalSpeed(fpm);
                probe.loadFactor(ms, g);
                probe.ground(ms, false);
            }
        };
        const auto roll = [&](double g, int steps) {
            for (int i = 0; i < steps; ++i, ms += 50) {
                probe.verticalSpeed(0.0);
                probe.loadFactor(ms, g);
                probe.ground(ms, true);
            }
        };
        roll(1.0, 20);
        QCOMPARE(probe.reading().contacts, 0);
        fly(300, 20); // a skip of the takeoff run is no landing
        roll(1.0, 20);
        QCOMPARE(probe.reading().contacts, 0);
        fly(1500, 400);
        fly(-700, 40);
        fly(-240, 10);
        roll(1.45, 4);
        QCOMPARE(probe.reading().contacts, 1);
        QCOMPARE(probe.reading().rateFpm, 240.0); // the flare counts, not the approach before it
        QCOMPARE(probe.reading().peakG, 1.45);
        fly(150, 10);
        fly(-420, 5);
        roll(1.7, 100);
        QCOMPARE(probe.reading().contacts, 2);
        QCOMPARE(probe.reading().rateFpm, 420.0);
        QCOMPARE(probe.reading().peakG, 1.7);
        QCOMPARE(probe.reading().serial, 1);
        roll(2.5, 10); // a bump long after the contact
        QCOMPARE(probe.reading().peakG, 1.7);
        fly(1500, 400);
        fly(-100, 20);
        roll(1.1, 10);
        QCOMPARE(probe.reading().serial, 2);
        QCOMPARE(probe.reading().contacts, 1);
        QCOMPARE(probe.reading().rateFpm, 100.0);
        // The link comes back on the ground: that is no contact
        fly(1500, 400);
        probe.forgetPlace();
        roll(1.0, 10);
        QCOMPARE(probe.reading().serial, 2);

        QCOMPARE(describeLanding(120), QString("SMOOTH"));
        QCOMPARE(describeLanding(250), QString("NORMAL"));
        QCOMPARE(describeLanding(450), QString("FIRM"));
        QCOMPARE(describeLanding(650), QString("HARD"));
        QCOMPARE(describeLanding(450, true), QString("HARD"));
    }

    // One flight through the recorder and into the debrief. X-Plane's clock is 5 h behind the PC's.
    void debriefComparesTheFlightWithItsPlan() {
        Airport dep, arr;
        dep.id = "d";
        dep.icao = "LFPB";
        dep.latitude = 48.0;
        dep.longitude = 2.0;
        arr.id = "a";
        arr.icao = "LFMN";
        arr.latitude = 45.0;
        arr.longitude = 2.0;
        const QDateTime t0(QDate(2026, 12, 20), QTime(9, 0), QTimeZone::utc());
        FlightRecorder rec;
        rec.reset("m-1");
        XPlaneAircraftState st;
        st.valid = st.onGround = st.engineRunning = true;
        st.longitude = 2.0;
        st.headingTrueDeg = 180.0;
        st.grossWeightLbs = 10000;
        const auto at = [&](double lat, double ft, double kts, int sec, double fuel) {
            st.latitude = lat;
            st.onGround = ft <= 0.0;
            st.altitudeAglFt = std::max(0.0, ft);
            st.altitudeMslFt = 200.0 + st.altitudeAglFt;
            st.groundSpeedKts = st.iasKts = kts;
            st.fuelTotalLbs = fuel;
            st.receivedAtUtc = t0.addSecs(sec);
            st.simZuluSec = 4 * 3600 + sec;
            rec.update(st, st.receivedAtUtc, &dep, &arr);
        };
        at(48.0, 0, 0, 0, 3000);
        at(48.0, 0, 10, 1080, 3000);             // off block 04:18 by X-Plane
        at(47.99, 0, 10, 1200, 2960);
        at(47.98, 60, 110, 1680, 2900);          // takeoff 04:28
        for (int i = 1; i <= 10; ++i) at(47.98 - i * 0.05, i * 3000, 300, 1680 + i * 60, 2900 - i * 30);     // to 30,000 ft
        for (int i = 1; i <= 20; ++i) at(47.48 - i * 0.09, 30000, 360, 2280 + i * 60, 2600 - i * 20);        // level
        for (int i = 1; i <= 10; ++i) at(45.68 - i * 0.065, 30000 - i * 2950, 300, 3480 + i * 60, 2200 - i * 10);
        st.verticalSpeedFpm = -500;
        at(45.02, 45, 112, 4090, 2095);
        QCOMPARE(rec.log().iasAt50FtKts, 112.0);
        st.touchdown = {1, 210, 1.3, 1};
        at(45.0, 0, 100, 4100, 2095);            // 05:08
        st.touchdown = {1, 390, 1.6, 2};         // the bounce comes with a later state
        at(45.0, 40, 98, 4102, 2095);
        at(45.0, 0, 96, 4104, 2095);
        QCOMPARE(rec.milestones().landings, 1);
        QCOMPARE(rec.log().landing.iasKts, 100.0);
        QCOMPARE(rec.log().touchdown.contacts, 2);
        at(44.999, 0, 15, 4300, 2090);
        st.engineRunning = false;
        st.parkingBrakeSet = true;
        at(44.999, 0, 0, 4400, 2080);            // 05:13
        Mission m;
        m.missionCode = "VA-1";
        m.departureDateTimeUtc = "2026-12-20T04:00";
        m.postFlight = rec.finish(m, "Capt. Test", st, st.receivedAtUtc, "LFMN");
        m.postFlight.recorded = true;
        MissionMetrics plan;
        plan.estimatedMinutes = 45;
        plan.etaUtc = QDateTime(QDate(2026, 12, 20), QTime(4, 45), QTimeZone::utc());
        plan.distanceNm = 180;
        plan.cruiseAltitudeFt = 30000;
        plan.fuel.available = true;
        plan.fuel.taxiFuelLbs = 100;
        plan.fuel.tripFuelLbs = 1000;
        plan.fuel.reserveFuelLbs = 600;
        plan.fuel.totalRequiredLbs = 3000;

        const Debrief d = buildDebrief(m, plan, &dep, &arr, rec.flownTrack(), rec.log());
        QVERIFY(d.available && d.measured);
        QCOMPARE(d.departureDelayMin.value_or(-1), 18);
        QCOMPARE(d.arrivalDelayMin.value_or(-1), 23);
        QVERIFY2(d.headline.contains("DEPARTED 18 MIN LATE") && d.headline.contains("LANDING 390 FPM, FIRM"), qPrintable(d.headline));
        const auto row = [&d](const QString& section, const QString& item) {
            for (const DebriefSection& s : d.sections) {
                for (const DebriefRow& r : s.rows) {
                    if (s.title == section && r.item == item) return r;
                }
            }
            return DebriefRow{};
        };
        QCOMPARE(row("ON TIME", "Off block").flown, QString("04:18Z"));
        QCOMPARE(row("ON TIME", "Off block").tone, DebriefTone::Bad);
        QCOMPARE(row("ON TIME", "Takeoff").difference, QString("TAXI OUT 10 MIN"));
        QVERIFY2(d.sections.first().note.contains("departure +18, taxi out +10, flight -5"), qPrintable(d.sections.first().note));
        QCOMPARE(row("FUEL", "Taxi out").flown, QString("100 LB"));
        QCOMPARE(row("FUEL", "Takeoff to landing").difference, QString("-195 LB"));
        QCOMPARE(row("FUEL", "Final reserve").flown, QString("KEPT"));
        QCOMPARE(row("LANDING", "Bounces").flown, QString("1"));
        QCOMPARE(row("LANDING", "Runway").flown, QString("HEADING 180"));
        QCOMPARE(d.phases.size(), 5);
        QCOMPARE(d.phases[1].name, QString("CLIMB"));
        QCOMPARE(d.phases[1].minutes(), 10);
        QCOMPARE(d.phases[1].fuelLbs.value_or(0), 300);
        QCOMPARE(d.phases[2].name, QString("CRUISE"));
        QCOMPARE(d.phases[2].minutes(), 20);
        QCOMPARE(d.phases[2].fuelLbs.value_or(0), 400);
        QCOMPARE(d.phases[3].toSec, rec.log().landing.epochSec);
        QVERIFY(debriefText(d).contains("CRUISE"));
        // 23 minutes late, firm, one bounce: only with people on board
        QVERIFY(!d.passengers);
        Mission withGuests = m;
        withGuests.passengers << Passenger{};
        const Debrief rated = buildDebrief(withGuests, plan, &dep, &arr, rec.flownTrack(), rec.log());
        QCOMPARE(rated.passengers.value_or(PassengerRating{}).points, 90 - 9 - 15 - 5);
        QCOMPARE(rated.sections.last().title, QString("PASSENGERS"));
        QCOMPARE(rated.sections.last().rows.first().flown, QString("3.1 OF 5"));

        // Corrected by hand: the PC's times count, which are far from the ETD
        Mission corrected = m;
        corrected.postFlight.landingUtc = "2026-12-20T10:12";
        const Debrief byHand = buildDebrief(corrected, plan, &dep, &arr, rec.flownTrack(), rec.log());
        QVERIFY(!byHand.departureDelayMin && !byHand.arrivalDelayMin);
        QVERIFY(byHand.sections.first().note.contains("another time"));

        // A record without a recording, and a mission without a record
        const Debrief bare = buildDebrief(corrected, plan, nullptr, nullptr, {}, {});
        QVERIFY(bare.available && !bare.measured && bare.phases.isEmpty());
        QCOMPARE(bare.sections.size(), 2);
        QVERIFY(!buildDebrief(Mission{}, plan, &dep, &arr, {}, {}).available);
    }

    void phasesOfAFlightThatNeverLevelsOff() {
        QList<TrackPoint> track;
        for (int i = 0; i <= 20; ++i) {
            TrackPoint p;
            p.latitude = 48.0 + i * 0.02;
            p.longitude = 2.0;
            p.altitudeMslFt = 500.0 + 500.0 * std::min(i, 20 - i);
            p.epochSec = 1000 + i * 60;
            track << p; // of an older version: no fuel
        }
        const auto phases = flightPhases(track, 1000, 2200);
        QCOMPARE(phases.size(), 2);
        QCOMPARE(phases.first().toSec, qint64(1600));
        QVERIFY(!phases.first().fuelLbs);
        QVERIFY(flightPhases({}, 1000, 2200).isEmpty());
    }

    void landingThatWasNotSeen() {
        Airport dep, arr;
        dep.id = "d";
        dep.latitude = 48.0;
        dep.longitude = 2.0;
        arr.id = "a";
        arr.latitude = 45.0;
        arr.longitude = 2.0;
        TrackPoint last;
        last.latitude = 46.0; // 60 NM from the arrival, 120 NM from the departure
        last.longitude = 2.0;
        last.groundSpeedKts = 360.0;
        last.epochSec = 10000;
        XPlaneAircraftState st;
        st.valid = st.onGround = true;
        st.longitude = 2.0;
        const auto landed = [&](double lat, qint64 afterSec, const Airport* to) {
            st.latitude = lat;
            return landedSince(last, st, last.epochSec + afterSec, &dep, to);
        };
        QVERIFY(landed(45.99, 1, &arr));      // seen
        QVERIFY(!landed(45.0, 1, &arr));      // put there
        QVERIFY(!landed(45.0, 60, &arr));     // too fast
        QVERIFY(landed(45.0, 900, &arr));
        QVERIFY(landed(45.5, 900, &arr));     // a diversion
        QVERIFY(!landed(48.0, 7200, &arr));   // started again at the departure
        QVERIFY(landed(48.0, 7200, &dep));    // a round trip
        st.latitude = 45.0;
        QVERIFY(std::abs(estimatedLandingSec(last, st, last.epochSec + 5000) - (last.epochSec + 600)) < 10);
        QCOMPARE(estimatedLandingSec(last, st, last.epochSec + 300), last.epochSec + 300);
    }

    void teleportResetAndZeroCoordStandRules() {
        // H4: 15 NM jump in 1 s is a teleport, and airborne->onGround with >2 NM jump must not log landingUtc
        TrackPoint prev;
        prev.latitude = 48.97;
        prev.longitude = 2.44;
        prev.epochSec = 1000;
        QVERIFY(isTrackTeleportJump(prev, 49.22, 2.44, 1001)); // ~15 NM in 1 s

        LiveFlightMilestones ms;
        ms.missionId = "m-tele";
        ms.airborneSeen = true;
        ms.takeoffUtc = "2026-12-18T10:00";
        XPlaneAircraftState air;
        air.valid = true;
        air.onGround = false;
        air.latitude = 49.22;
        air.longitude = 2.44;
        air.altitudeMslFt = 8000.0;
        air.groundSpeedKts = 220.0;
        XPlaneAircraftState ramp;
        ramp.valid = true;
        ramp.onGround = true;
        ramp.latitude = 48.97; // ~15 NM jump back to ramp
        ramp.longitude = 2.44;
        ramp.groundSpeedKts = 0.0;
        ramp.engineRunning = false;
        ramp.parkingBrakeSet = true;
        updateFlightMilestones(ms, air, ramp, QDateTime(QDate(2026, 12, 18), QTime(10, 5), QTimeZone::utc()));
        QVERIFY(ms.landingUtc.isEmpty());
        QCOMPARE(ms.landings, 0);

        // H3: Arrival stand saved at (0, 0) must not block auto-completion at the airport
        Airport arr;
        arr.id = "apt-arr";
        arr.icao = "LFPB";
        arr.latitude = 48.9694;
        arr.longitude = 2.4414;
        ParkingSpot zeroStand;
        zeroStand.name = "Stand 1";
        zeroStand.latitude = 0.0;
        zeroStand.longitude = 0.0;
        arr.parkingSpots = {zeroStand};

        Mission m;
        m.id = "m-zero";
        m.status = MissionStatus::InFlight;
        m.arrivalAirportId = arr.id;
        m.arrivalParking = "Stand 1";

        ms.landingUtc = "2026-12-18T10:45";
        ms.landings = 1;
        const MissionEndCheck chk = evaluateMissionEnd(m, &arr, ms, ramp);
        QVERIFY(chk.eligible);
        QVERIFY(chk.arrivalAirportOk);
        QVERIFY(!chk.arrivalParkingRequired);
        QVERIFY(chk.shouldComplete());
    }

    // The values below are the ones SimBrief's dispatch page was seen to keep (docs/rfcs/simbrief-flight-plan-creation.md).
    void simBriefLinkFromAFullMission() {
        Airport dep, arr, altn;
        dep.icao = "lfml";
        arr.icao = "LFPO";
        altn.icao = "LFPG";
        Aircraft ac;
        ac.icaoType = "A320";
        ac.tailNumber = "F-HBXA";
        Mission m;
        m.id = "msn-12ab";
        m.departureDateTimeUtc = "2026-12-22T09:05";
        m.departureRunway = "31r";
        m.arrivalRunway = "AUTO";
        m.captainName = "J. Pilot";
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.routeString = "LFML MTL UN852 BADAM LFPO";
        m.proposedRoute.cruisingAltFt = 35000;
        MissionMetrics met;
        met.paxCount = 120;
        met.cargoWeightKg = 2500;
        met.wb.available = true;
        met.wb.zeroFuel.weightLbs = 132277; // 60,000 kg

        const SimBriefRequest r = simBriefRequestFor(m, &dep, &arr, &altn, &ac, &met);
        QCOMPARE(r.route, QString("MTL UN852 BADAM"));
        QCOMPARE(r.destRwy, QString()); // AUTO is no runway
        QCOMPARE(r.staticId, QString("AD_msn_12ab"));
        QString error;
        const QUrlQuery q(simBriefDispatchUrl(r, &error));
        QVERIFY(error.isEmpty());
        QCOMPARE(q.queryItemValue("orig"), QString("LFML"));
        QCOMPARE(q.queryItemValue("dest"), QString("LFPO"));
        QCOMPARE(q.queryItemValue("altn"), QString("LFPG"));
        QCOMPARE(q.queryItemValue("type"), QString("A320"));
        QCOMPARE(q.queryItemValue("reg"), QString("F-HBXA"));
        QCOMPARE(q.queryItemValue("date"), QString("22DEC26"));
        QCOMPARE(q.queryItemValue("deph"), QString("9"));
        QCOMPARE(q.queryItemValue("depm"), QString("5"));
        QCOMPARE(q.queryItemValue("route", QUrl::FullyDecoded), QString("MTL UN852 BADAM"));
        QCOMPARE(q.queryItemValue("fl"), QString("35000"));
        QCOMPARE(q.queryItemValue("origrwy"), QString("31R"));
        QVERIFY(!q.hasQueryItem("destrwy"));
        QCOMPARE(q.queryItemValue("pax"), QString("120"));
        // With a zero-fuel weight the cargo is not sent: SimBrief would ignore it and warn.
        QCOMPARE(q.queryItemValue("manualzfw"), QString("60"));
        QVERIFY(!q.hasQueryItem("cargo"));
        QCOMPARE(q.queryItemValue("units"), QString("KGS"));
        setLoadUnit(LoadUnit::Pounds);
        const QUrlQuery inPounds(simBriefDispatchUrl(r, &error));
        setLoadUnit(LoadUnit::Kilograms);
        QCOMPARE(inPounds.queryItemValue("units"), QString("LBS"));
        QCOMPARE(inPounds.queryItemValue("manualzfw"), QString("132.277"));
        QCOMPARE(q.queryItemValue("cpt", QUrl::FullyDecoded), QString("J. Pilot"));
    }

    void littleNavmapRouteFromAMission() {
        Airport dep, arr;
        dep.icao = "lfml";
        arr.icao = "LFPO";
        Mission m;
        m.departureRunway = "AUTO";
        MissionMetrics met;
        RunwayEnd wind;
        wind.ident = "31R";
        met.depRunway.end = wind; // the briefing's choice for the wind
        wind.ident = "06";
        met.arrRunway.end = wind;
        QCOMPARE(littleNavmapRouteDescription(m, &dep, &arr, &met), QString("LFML/31R LFPO/06"));
        m.arrivalRunway = "rwy 7"; // planned: before the wind
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.routeString = "LFML DCT MTL UN852 BADAM DCT LFPO";
        QCOMPARE(littleNavmapRouteDescription(m, &dep, &arr, &met), QString("LFML/31R MTL UN852 BADAM LFPO/07"));
        QCOMPARE(littleNavmapRouteDescription(Mission{}, &dep, &arr, nullptr), QString("LFML LFPO"));
        // As imported from a plan with runways: the airports are not sent twice
        m.proposedRoute.routeString = "LFML/31R SID1 MTL LFPO/06";
        QCOMPARE(littleNavmapRouteDescription(m, &dep, &arr, nullptr).count("LFML"), 1);
        QCOMPARE(littleNavmapRouteDescription(m, &dep, &arr, nullptr).count("LFPO"), 1);
        QCOMPARE(simBriefRequestFor(m, &dep, &arr, nullptr, nullptr, nullptr).route, QString("SID1 MTL"));
        QCOMPARE(routeWithoutAirports("LFMLX MTL LFPO", "LFML", "LFPO"), (QStringList{"LFMLX", "MTL"}));
        QVERIFY(littleNavmapRouteDescription(m, &dep, nullptr, &met).isEmpty());
        QCOMPARE(littleNavmapArguments("LFML LFPO"), (QStringList{"--force", "--flight-plan-descr", "LFML LFPO"}));
    }

    void simBriefLinkFromABareMission() {
        Airport dep, arr;
        dep.icao = "LFMA";
        arr.icao = "LFMA";
        Aircraft ac;
        ac.icaoType = "C172";
        Mission m;
        m.proposedRoute.hasRoute = true;
        m.proposedRoute.routeString = "LFMA DCT LFMA"; // only direct: SimBrief chooses
        MissionMetrics met;
        met.cargoWeightKg = 25;
        const QUrlQuery q(simBriefDispatchUrl(simBriefRequestFor(m, &dep, &arr, nullptr, &ac, &met)));
        QVERIFY(!q.hasQueryItem("route"));
        QVERIFY(!q.hasQueryItem("fl"));
        QVERIFY(!q.hasQueryItem("date"));
        QVERIFY(!q.hasQueryItem("altn"));
        QVERIFY(!q.hasQueryItem("manualzfw"));
        QCOMPARE(q.queryItemValue("cargo"), QString("0.025"));

        QString error;
        QVERIFY(simBriefDispatchUrl(simBriefRequestFor(m, &dep, nullptr, nullptr, nullptr, nullptr), &error).isEmpty());
        QCOMPARE(error, QString("SimBrief needs the destination and the aircraft type."));
    }
};

QTEST_GUILESS_MAIN(DomainTest)
#include "tst_domain.moc"
