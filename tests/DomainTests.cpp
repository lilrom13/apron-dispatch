#include "domain/AviationCalc.h"
#include "domain/Models.h"
#include "services/JsonDataStore.h"
#include "services/LnmPerfParser.h"
#include "services/LnmPlanParser.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

using namespace apron;

namespace {

int g_passed = 0;
int g_failed = 0;

void expect(bool cond, const char* expr, const char* detail = "") {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cerr << "[FAIL] " << expr;
        if (detail && detail[0] != '\0') std::cerr << " (" << detail << ")";
        std::cerr << "\n";
    }
}

#define CHECK(cond) expect((cond), #cond)
#define CHECK_MSG(cond, msg) expect((cond), #cond, msg)

void testGreatCircleAndUnits() {
    Airport lfpb;
    lfpb.id = "apt-lfpb";
    lfpb.icao = "LFPB";
    lfpb.name = "Paris-Le Bourget";
    lfpb.city = "Paris";
    lfpb.latitude = 48.9694;
    lfpb.longitude = 2.4414;
    lfpb.longestRunwayFt = 9843;

    Airport lsgg;
    lsgg.id = "apt-lsgg";
    lsgg.icao = "LSGG";
    lsgg.name = "Geneva";
    lsgg.city = "Geneva";
    lsgg.latitude = 46.2381;
    lsgg.longitude = 6.1090;
    lsgg.longestRunwayFt = 12795;

    const int distNm = calculateDistanceNm(lfpb, lsgg);
    CHECK_MSG(distNm >= 218 && distNm <= 225, "LFPB -> LSGG great-circle NM ~221 NM");
    const int brg = calculateInitialBearing(lfpb, lsgg);
    CHECK_MSG(brg >= 130 && brg <= 145, "LFPB -> LSGG bearing ~138 deg");
    CHECK(nmToKm(100) == 185);
    CHECK(kgToLbs(100) == 220);
    CHECK(lbsToKg(220) == 100);
    CHECK(formatDuration(95) == "1h 35m");
    CHECK(formatDuration(0) == "0h 00m");
}

void testMissionMetricsAlternateAndLnmAltitude() {
    Airport dep{"apt-dep", "LFPB", "LBG", "Paris-Le Bourget", "Paris", "France", "FR", "EU", "", "large_airport",
                48.9694, 2.4414, 218, 9843, "Signature", "", "", ""};
    Airport arr{"apt-arr", "EDDP", "LEJ", "Leipzig/Halle", "Leipzig", "Germany", "DE", "EU", "", "large_airport",
                51.4239, 12.2364, 465, 11811, "GAT", "", "", ""};
    Airport alt{"apt-alt", "EDDB", "BER", "Berlin Brandenburg", "Berlin", "Germany", "DE", "EU", "", "large_airport",
                52.3622, 13.5007, 157, 13123, "ExecuJet", "", "", ""};

    Aircraft jet;
    jet.id = "ac-jet";
    jet.tailNumber = "F-TEST";
    jet.cruiseSpeedKts = 340;
    jet.perf.hasFuelProfile = true;
    jet.perf.usableFuelLbs = 2600.0;
    jet.perf.taxiFuelLbs = 60.0;
    jet.perf.reserveFuelLbs = 450.0;
    jet.perf.contingencyPercent = 5.0;
    jet.perf.cruiseFuelFlowLph = 600.0;
    jet.perf.alternateSpeedKts = 280.0;
    jet.perf.alternateFuelFlowLph = 500.0;
    jet.wb.bowLbs = 5400;
    jet.wb.mtowLbs = 8700;

    Mission m;
    m.id = "msn-1";
    m.missionCode = "VA-2612-001";
    m.status = MissionStatus::Briefed;
    m.departureAirportId = dep.id;
    m.arrivalAirportId = arr.id;
    m.alternateAirportId = alt.id;
    m.aircraftId = jet.id;
    m.departureDateTimeUtc = "2026-12-15T09:00";

    Passenger p1;
    p1.fullName = "Claire Moreau";
    p1.hasCarryOn = true;
    p1.baggageKg = 20;
    m.passengers.append(p1);
    m.payload.baggageWeightKg = 20;

    // Attach proposed LNM route with explicit cruising altitude FL290 (29000 ft)
    m.proposedRoute.hasRoute = true;
    m.proposedRoute.flightRules = "IFR";
    m.proposedRoute.cruisingAltFt = 29000;
    m.proposedRoute.routeDistanceNm = 440;
    m.proposedRoute.routeString = "LFPB DCT RANUX UN858 BETEX DCT EDDP";

    const MissionMetrics withAlt = computeMissionMetrics(m, &dep, &arr, &jet, &alt);
    CHECK(withAlt.distanceNm == 440);
    CHECK(withAlt.alternateDistanceNm > 60 && withAlt.alternateDistanceNm < 100);
    CHECK(withAlt.fuel.available);
    CHECK(withAlt.fuel.alternateFuelLbs > 100);
    CHECK(withAlt.fuel.estimatedTowLbs > 5400);
    CHECK(withAlt.fuel.mtowLbs == 8700);

    // Compare against no alternate
    const MissionMetrics noAlt = computeMissionMetrics(m, &dep, &arr, &jet, nullptr);
    CHECK(noAlt.fuel.alternateFuelLbs == 0);
    CHECK(withAlt.fuel.totalRequiredLbs > noAlt.fuel.totalRequiredLbs);

    // Verify signed status helper covers Released as well as Briefed
    CHECK(isSignedMissionStatus("Briefed"));
    CHECK(isSignedMissionStatus("Released"));
    CHECK(isSignedMissionStatus("In Flight"));
    CHECK(isSignedMissionStatus("Completed"));
    CHECK(!isSignedMissionStatus("Draft"));
    CHECK(!isSignedMissionStatus("Scheduled"));
}

void testLnmPerfParser() {
    const QString perfPath = QStringLiteral(APRON_SOURCE_DIR) + "/profiles/Example-Light-Jet.lnmperf";
    QString err;
    const auto ac = loadLnmPerfFile(perfPath, &err);
    CHECK_MSG(ac.has_value(), err.toUtf8().constData());
    if (!ac) return;

    CHECK(ac->icaoType == "EXLJ");
    CHECK(ac->model == "Example Light Jet");
    CHECK(ac->cruiseSpeedKts == 340);
    CHECK(ac->minRunwayFt == 3000);
    CHECK(ac->perf.hasFuelProfile);
    CHECK(std::abs(ac->perf.usableFuelLbs - 4200.0) < 0.5);
    CHECK(std::abs(ac->perf.cruiseFuelFlowLph - 900.0) < 0.5);
    CHECK(std::abs(ac->perf.alternateSpeedKts - 320.0) < 0.5);
    CHECK(std::abs(ac->perf.alternateFuelFlowLph - 800.0) < 0.5);
}

void testLnmPlanParser() {
    const QByteArray sampleXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<LittleNavmap xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
  <Flightplan>
    <Header>
      <FlightplanType>IFR</FlightplanType>
      <CruisingAlt>31000</CruisingAlt>
    </Header>
    <Procedures>
      <SID>NURMO4G</SID>
      <STAR>GOLAT1A</STAR>
      <Approach>ILS26R</Approach>
    </Procedures>
    <Alternates>
      <Alternate>
        <Name>Berlin Brandenburg</Name>
        <Ident>EDDB</Ident>
        <Type>AIRPORT</Type>
        <Pos Lon="13.5007" Lat="52.3622" Alt="157"/>
      </Alternate>
    </Alternates>
    <Waypoints>
      <Waypoint>
        <Name>Paris-Le Bourget</Name>
        <Ident>LFPB</Ident>
        <Type>AIRPORT</Type>
        <Pos Lon="2.4414" Lat="48.9694" Alt="218"/>
      </Waypoint>
      <Waypoint>
        <Ident>NURMO</Ident>
        <Type>WAYPOINT</Type>
        <Pos Lon="3.9500" Lat="49.4000" Alt="22000"/>
      </Waypoint>
      <Waypoint>
        <Ident>DIK</Ident>
        <Type>VOR</Type>
        <Airway>UN858</Airway>
        <Pos Lon="6.1300" Lat="49.8600" Alt="31000"/>
      </Waypoint>
      <Waypoint>
        <Ident>BETEX</Ident>
        <Type>WAYPOINT</Type>
        <Airway>UN858</Airway>
        <Pos Lon="9.2000" Lat="50.7000" Alt="31000"/>
      </Waypoint>
      <Waypoint>
        <Name>Leipzig/Halle</Name>
        <Ident>EDDP</Ident>
        <Type>AIRPORT</Type>
        <Pos Lon="12.2364" Lat="51.4239" Alt="465"/>
      </Waypoint>
    </Waypoints>
  </Flightplan>
</LittleNavmap>)";

    QString err;
    const auto parsed = parseLnmPlanXml(sampleXml, "sample.lnmpln", &err);
    CHECK_MSG(parsed.has_value(), err.toUtf8().constData());
    if (!parsed) return;

    CHECK(parsed->route.hasRoute);
    CHECK(parsed->route.flightRules == "IFR");
    CHECK(parsed->route.cruisingAltFt == 31000);
    CHECK(parsed->route.departureIdent == "LFPB");
    CHECK(parsed->route.destinationIdent == "EDDP");
    CHECK(parsed->route.alternateIdent == "EDDB");
    CHECK(parsed->route.sid == "NURMO4G");
    CHECK(parsed->route.star == "GOLAT1A");
    CHECK(parsed->route.waypoints.size() == 5);
    CHECK(parsed->route.routeDistanceNm > 380 && parsed->route.routeDistanceNm < 460);
    CHECK(parsed->route.routeString.contains("UN858"));
    CHECK(parsed->departureAirport.has_value() && parsed->departureAirport->ident == "LFPB");
    CHECK(parsed->destinationAirport.has_value() && parsed->destinationAirport->ident == "EDDP");
    CHECK(parsed->alternateAirport.has_value() && parsed->alternateAirport->ident == "EDDB");
}

void testJsonDataStoreRoundTrip() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const QString path = tmp.filePath("test-apron.json");

    {
        JsonDataStore store(path);
        CHECK(!store.data().airports.isEmpty());
        CHECK(!store.data().aircraft.isEmpty());

        CHECK(store.saveSettings("SB-123456", store.data().settings).ok);
        Mission m = store.data().missions.first();
        m.status = MissionStatus::Released;
        m.dispatchReleaseCode = "REL-VA-TEST01";
        CHECK(store.saveMission(m).ok);
    }

    {
        JsonDataStore reloaded(path);
        CHECK(reloaded.data().defaultCaptain == "SB-123456");
        CHECK(reloaded.data().missions.first().status == MissionStatus::Released);
        CHECK(reloaded.data().missions.first().dispatchReleaseCode == "REL-VA-TEST01");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    testGreatCircleAndUnits();
    testMissionMetricsAlternateAndLnmAltitude();
    testLnmPerfParser();
    testLnmPlanParser();
    testJsonDataStoreRoundTrip();

    std::cout << "ApronDispatch Domain & Services Tests: "
              << g_passed << " passed, " << g_failed << " failed.\n";
    return g_failed == 0 ? 0 : 1;
}
