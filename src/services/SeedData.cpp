#include "JsonDataStore.h"
#include "domain/AviationCalc.h"
#include "domain/WeightBalance.h"

#include <QDateTime>

// What a new data file starts with. All names and registrations are made up.

namespace apron {

AppData JsonDataStore::createSeedData() {
    const QString now = nowIsoUtc();
    AppData db;
    db.schemaVersion = AppData::kCurrentSchemaVersion;
    db.settings.dispatcherName = "J. Mercier";
    db.settings.dispatcherLicense = "FDL-FR-48219";
    db.settings.stationId = "LFPB-OPS-01";

    db.airports = {
        {"apt-eglf", "EGLF", "FAB", "Farnborough Airport", "Farnborough / London", "United Kingdom", "GB", "EU", "England", "medium_airport",
         51.2758, -0.7763, 238, 8005, "Farnborough Terminal",
         "Dedicated business aviation airport serving London. Operating hours 0700-2200L weekdays.", now, now},
        {"apt-kteb", "KTEB", "TEB", "Teterboro Airport", "New York / Teterboro", "United States", "US", "NA", "New Jersey", "medium_airport",
         40.8501, -74.0608, 9, 7000, "Jet Aviation Teterboro",
         "12 miles from Midtown Manhattan. 100,000 lb weight restriction.", now, now},
        {"apt-lfmn", "LFMN", "NCE", "Nice Cote d'Azur Airport", "Nice", "France", "FR", "EU", "Provence-Alpes-Cote d'Azur", "large_airport",
         43.6584, 7.2159, 12, 9711, "Swissport Executive Nice",
         "Helicopter transfer to Monaco available directly from GA terminal.", now, now},
        {"apt-lfpb", "LFPB", "LBG", "Paris-Le Bourget Airport", "Paris", "France", "FR", "EU", "Ile-de-France", "large_airport",
         48.9694, 2.4414, 218, 9843, "Signature Aviation LBG",
         "Primary European business aviation hub. Night curfew restrictions apply.", now, now},
        {"apt-lira", "LIRA", "CIA", "Rome Ciampino Airport", "Rome", "Italy", "IT", "EU", "Lazio", "large_airport",
         41.7994, 12.5949, 427, 7241, "Universal Aviation Rome",
         "Primary executive airport for Rome. Parking slots limited during peak summer.", now, now},
        {"apt-lsgg", "LSGG", "GVA", "Geneva Airport", "Geneva", "Switzerland", "CH", "EU", "Geneva", "large_airport",
         46.2381, 6.1089, 1411, 12795, "Jet Aviation Geneva",
         "Slot mandatory (PPR). High winter ski-season traffic.", now, now},
        {"apt-lszs", "LSZS", "SMV", "Samedan Airport (Engadin)", "St. Moritz", "Switzerland", "CH", "EU", "Grisons", "small_airport",
         46.5341, 9.8841, 5600, 5906, "Engadin Airport Handling",
         "High-altitude alpine airfield (5,600 ft). Special VFR briefing required; daylight ops only.", now, now},
        {"apt-omdw", "OMDW", "DWC", "Al Maktoum International Airport", "Dubai", "United Arab Emirates", "AE", "AS", "Dubai", "large_airport",
         24.8964, 55.1614, 171, 14764, "Jetex VIP Terminal",
         "24/7 operations. Dedicated VIP terminal with rapid customs clearance.", now, now}
    };

    Aircraft sample;
    sample.id = "ac-fhvld";
    sample.tailNumber = "F-HVLD";
    sample.icaoType = "EXLJ";
    sample.model = "Example Light Jet";
    sample.category = "Very Light Jet";
    sample.maxPassengers = 4;
    sample.maxPayloadKg = 590;
    sample.cruiseSpeedKts = 340;
    sample.maxRangeNm = 1150;
    sample.minRunwayFt = 3000;
    sample.homeBaseIcao = "LFPB";
    sample.notes =
        "Invented numbers: this aircraft does not exist. They match aircraft-types/example-light-jet.json.\n"
        "Cruise FL350, no wind, standard temperature. Alternate at long range speed. Reserve: about 45 min.\n"
        "For flight simulation only.";
    sample.perf.hasFuelProfile = true;
    sample.perf.jetFuel = true;
    sample.perf.runwayType = "HARD";
    sample.perf.usableFuelLbs = 4200.0;
    sample.perf.taxiFuelLbs = 100.0;
    sample.perf.reserveFuelLbs = 550.0;
    sample.perf.extraFuelLbs = 0.0;
    sample.perf.contingencyPercent = 5.0;
    sample.perf.climbSpeedKts = 220.0;
    sample.perf.climbVertSpeedFpm = 2000.0;
    sample.perf.climbFuelFlowLph = 1200.0;
    sample.perf.cruiseFuelFlowLph = 900.0;
    sample.perf.descentSpeedKts = 300.0;
    sample.perf.descentVertSpeedFpm = 2000.0;
    sample.perf.descentFuelFlowLph = 550.0;
    sample.perf.alternateSpeedKts = 320.0;
    sample.perf.alternateFuelFlowLph = 800.0;
    {
        // Weights only: arms and envelope are for the user to enter.
        sample.wb.bowLbs = 7600;
        sample.wb.maxRampLbs = 12600;
        sample.wb.mtowLbs = 12500;
        sample.wb.mlwLbs = 11600;
        sample.wb.mzfwLbs = 9800;
    }
    // Sample airframe history and maintenance programme so the Maintenance tab has content.
    sample.baseAirframeHours = 1250.4;
    sample.baseCycles = 982;
    sample.limits.maxCrosswindKts = 20;
    sample.limits.maxTailwindKts = 10;
    sample.maintenance = {
        {"mx-fhvld-phase1", "Phase 1 Inspection", 300.0, 0, 0, 1200.0, 940, "2026-07-02", "Sample item"},
        {"mx-fhvld-oil", "Engine Oil Analysis", 100.0, 0, 0, 1160.0, 905, "2026-10-11", "Sample item"},
        {"mx-fhvld-annual", "Annual Inspection", 0.0, 0, 365, 1100.0, 860, "2026-01-20", "Sample item"},
    };
    sample.createdAt = now;
    sample.updatedAt = now;

    db.aircraft = {
        {"ac-fhvla", "F-HVLA", "C700", "Cessna Citation Longitude", "Super-Midsize Jet",
         10, 1088, 476, 3500, 4810, "LFPB",
         "Flagship European charter jet. Ka-band Wi-Fi & full galley.", {}, now, now},
        {"ac-fhvlb", "F-HVLB", "PC24", "Pilatus PC-24", "Light Jet",
         8, 1134, 440, 2000, 2930, "LSGG",
         "Large aft pallet-sized cargo door -- ideal for alpine short strips & urgent payload.", {}, now, now},
        {"ac-fhvlc", "F-HVLC", "GLF6", "Gulfstream G650ER", "Ultra-Long-Range",
         16, 2948, 516, 7500, 6299, "LFPB",
         "Intercontinental flagship. Four-zone cabin with crew rest compartment.", {}, now, now},
        sample
    };

    Mission m1;
    m1.id = "msn-va-001";
    m1.missionCode = "VA-2612-001";
    m1.title = "Geneva Executive Summit Transfer";
    m1.status = MissionStatus::Briefed;
    m1.flightType = "Charter";
    m1.departureAirportId = "apt-lfpb";
    m1.arrivalAirportId = "apt-lsgg";
    m1.aircraftId = "ac-fhvla";
    m1.departureDateTimeUtc = "2026-12-15T08:30";
    m1.passengers = {
        {"pax-1", "Claire Moreau", "VIP", "FR-21AB88412", true, 22, "Lead principal. Espresso & sparkling water on boarding."},
        {"pax-2", "Julien Laurent", "Guest", "FR-19CD44109", true, 18, "No dietary restrictions."},
        {"pax-3", "Elena Rossi", "Guest", "IT-YA9041288", true, 25, "Gluten-free catering requested."}
    };
    m1.passengerNotes = "Passengers arrive by black V-Class directly on apron at 08:10Z.";
    m1.payload = {false, "", 0, 65, ""};
    m1.captainName = "Capt. M. Delacroix";
    m1.firstOfficerName = "F/O S. Bennett";
    m1.departureFbo = "Signature Aviation LBG (Terminal 3)";
    m1.arrivalFbo = "Jet Aviation Geneva";
    m1.cateringNotes = "French breakfast assortment, gluten-free option for Ms. Rossi.";
    m1.groundTransportNotes = "Mercedes Maybach confirmed airside at LSGG Jet Aviation.";
    m1.operationalNotes = "Slot confirmed for LSGG arrival. Monitor Geneva winter visibility minima.";
    m1.briefedAtUtc = "2026-12-14 17:45Z";
    m1.dispatcherName = db.settings.dispatcherName;
    m1.dispatcherLicense = db.settings.dispatcherLicense;
    m1.picSignature = m1.captainName;
    m1.dispatchReleaseCode = "REL-VA-001-1745";
    m1.signedFingerprint = dispatchFingerprint(m1);
    m1.createdAt = now;
    m1.updatedAt = now;

    Mission m2;
    m2.id = "msn-va-002";
    m2.missionCode = "VA-2612-002";
    m2.title = "Urgent Avionics & Watchmaker Cargo Express";
    m2.status = MissionStatus::Scheduled;
    m2.flightType = "Cargo / Payload";
    m2.departureAirportId = "apt-lsgg";
    m2.arrivalAirportId = "apt-eglf";
    m2.aircraftId = "ac-fhvlb";
    m2.departureDateTimeUtc = "2026-12-16T13:00";
    m2.passengers = {
        {"pax-4", "Marcus Weber", "Security", "CH-X8839201", true, 20, "Courier escorting high-value cargo cases."}
    };
    m2.passengerNotes = "Single security courier seated aft near cargo partition.";
    m2.payload = {true, "4x Sealed Pelican Precision Instrument Crates (High Value)", 340, 20,
                  "Keep upright, climate-controlled cabin, armed ramp handoff at EGLF."};
    m2.captainName = "Capt. L. Girard";
    m2.firstOfficerName = "F/O A. Novak";
    m2.departureFbo = "Jet Aviation Geneva";
    m2.arrivalFbo = "Farnborough Terminal";
    m2.cateringNotes = "Light crew snacks and hot beverages only.";
    m2.groundTransportNotes = "Bonded security van meeting aircraft on Stand 4 at EGLF.";
    m2.operationalNotes = "Use PC-24 aft cargo door for pallet loading. Verify UK customs pre-clearance.";
    m2.createdAt = now;
    m2.updatedAt = now;

    Mission m3;
    m3.id = "msn-va-003";
    m3.missionCode = "VA-2612-003";
    m3.title = "Transatlantic Principal Charter";
    m3.status = MissionStatus::Draft;
    m3.flightType = "Owner Flight";
    m3.departureAirportId = "apt-lfpb";
    m3.arrivalAirportId = "apt-kteb";
    m3.aircraftId = "ac-fhvlc";
    m3.departureDateTimeUtc = "2026-12-18T10:00";
    m3.passengers = {
        {"pax-5", "Henri Valmont", "VIP", "FR-24ZZ00112", true, 70, "Owner principal -- master suite configuration."},
        {"pax-6", "Sophie Valmont", "VIP", "FR-24ZZ00113", true, 70, "Vegetarian dinner service."}
    };
    m3.passengerNotes = "US ESTA & APIS verified for all passengers.";
    m3.payload = {true, "2x Fine Art Crates (Climate-Controlled)", 185, 140,
                  "Fragile -- soft tie-downs in pressurized aft baggage compartment."};
    m3.captainName = "Capt. R. Fontaine";
    m3.firstOfficerName = "F/O D. Kowalski";
    m3.departureFbo = "Signature Aviation LBG";
    m3.arrivalFbo = "Jet Aviation Teterboro";
    m3.cateringNotes = "Two-service transatlantic fine dining menu + vintage champagne.";
    m3.groundTransportNotes = "Sikorsky S-76 heli transfer TEB to Manhattan Downtown Heliport.";
    m3.operationalNotes = "NAT track planning required 4h prior to ETD. Confirm CBP arrival slot at KTEB.";
    m3.createdAt = now;
    m3.updatedAt = now;

    db.missions = {m1, m2, m3};
    return db;
}

} // namespace apron
