#include "JsonDataStore.h"
#include "domain/AviationCalc.h"
#include "domain/WeightBalance.h"

#include <QJsonArray>
#include <QJsonObject>

// The data file: which JSON key holds which field. Every record has one list of fields below, used both to
// write and to read it, so the two cannot drift apart.

namespace apron {

namespace {

// Both classes offer the same calls. A key missing from the file leaves the field at its default.
class Writer {
public:
    QJsonObject json;

    template <class T>
    void operator()(const char* key, const T& value, const T& /*whenMissing*/ = T()) { set(key, value); }
    // Written only when there is something to write
    void filled(const char* key, const QString& text) { if (!text.isEmpty()) set(key, text); }
    template <class T>
    void positive(const char* key, T value) { if (value > 0) set(key, value); }
    void nonZero(const char* key, int value) { if (value != 0) set(key, value); }
    template <class T>
    void filled(const char* key, const std::optional<T>& value) { if (value) set(key, *value); }
    template <class T>
    void orNull(const char* key, const std::optional<T>& value) { set(key, value ? QJsonValue(*value) : QJsonValue()); }

    void operator()(const char* key, MissionStatus status) { set(key, toString(status)); }
    void recorded(bool /*value*/) {}

    template <class T, class Fields>
    void object(const char* key, const T& value, Fields fields, bool write = true) {
        if (!write) return;
        Writer inner;
        fields(inner, value);
        set(key, inner.json);
    }
    template <class T, class Fields>
    void list(const char* key, const QList<T>& items, Fields fields, bool evenIfEmpty = true) {
        if (items.isEmpty() && !evenIfEmpty) return;
        QJsonArray array;
        for (const T& item : items) {
            Writer inner;
            fields(inner, item);
            array.append(inner.json);
        }
        set(key, array);
    }

private:
    template <class T>
    void set(const char* key, const T& value) { json[QLatin1String(key)] = value; }
};

class Reader {
public:
    explicit Reader(const QJsonObject& json) : m_json(json) {}

    void operator()(const char* key, QString& text) { text = value(key).toString(text); }
    void operator()(const char* key, int& number) { number = value(key).toInt(number); }
    void operator()(const char* key, double& number) { number = value(key).toDouble(number); }
    void operator()(const char* key, bool& flag) { flag = value(key).toBool(flag); }
    template <class T>
    void operator()(const char* key, T& field, const T& whenMissing) {
        field = whenMissing;
        (*this)(key, field);
    }
    void filled(const char* key, QString& text) { (*this)(key, text); }
    template <class T>
    void positive(const char* key, T& number) { (*this)(key, number); }
    void nonZero(const char* key, int& number) { (*this)(key, number); }
    template <class T>
    void filled(const char* key, std::optional<T>& field) {
        if (value(key).isUndefined() || value(key).isNull()) return;
        field = T();
        (*this)(key, *field);
    }
    template <class T>
    void orNull(const char* key, std::optional<T>& field) { filled(key, field); }

    void operator()(const char* key, MissionStatus& status) {
        status = missionStatusFromString(value(key).toString()).value_or(MissionStatus::Draft);
    }
    void recorded(bool& flag) { flag = true; } // its object is in the file

    template <class T, class Fields>
    void object(const char* key, T& field, Fields fields, bool /*write*/ = true) {
        if (!value(key).isObject()) return;
        Reader inner(value(key).toObject());
        fields(inner, field);
    }
    template <class T, class Fields>
    void list(const char* key, QList<T>& items, Fields fields, bool /*evenIfEmpty*/ = true) {
        const QJsonArray array = value(key).toArray();
        items.reserve(array.size());
        for (const auto& entry : array) {
            Reader inner(entry.toObject());
            T item;
            fields(inner, item);
            items.append(item);
        }
    }

private:
    QJsonValue value(const char* key) const { return m_json.value(QLatin1String(key)); }

    QJsonObject m_json;
};

constexpr auto runwayFields = [](auto& io, auto& r) {
    io("leIdent", r.leIdent);
    io("heIdent", r.heIdent);
    io("lengthFt", r.lengthFt);
    io("widthFt", r.widthFt);
    io.filled("surface", r.surface);
    io("lighted", r.lighted);
    io("closed", r.closed);
    io("leHeadingTrue", r.leHeadingTrue);
    io("heHeadingTrue", r.heHeadingTrue);
    io.positive("leDisplacedThresholdFt", r.leDisplacedThresholdFt);
    io.positive("heDisplacedThresholdFt", r.heDisplacedThresholdFt);
    io.filled("leElevationFt", r.leElevationFt);
    io.filled("heElevationFt", r.heElevationFt);
};

constexpr auto parkingSpotFields = [](auto& io, auto& p) {
    io("name", p.name);
    io("latitude", p.latitude);
    io("longitude", p.longitude);
    io("headingTrueDeg", p.headingTrueDeg);
    io.filled("type", p.type);
    io.filled("aircraftTypes", p.aircraftTypes);
    io.filled("sizeCode", p.sizeCode);
};

constexpr auto airportFields = [](auto& io, auto& a) {
    io("id", a.id);
    io("icao", a.icao);
    io.filled("iata", a.iata);
    io("name", a.name);
    io("city", a.city);
    io("country", a.country);
    io.filled("countryCode", a.countryCode);
    io.filled("continent", a.continent);
    io.filled("regionName", a.regionName);
    io.filled("airportType", a.airportType);
    io("latitude", a.latitude);
    io("longitude", a.longitude);
    io.filled("elevationFt", a.elevationFt);
    io.filled("longestRunwayFt", a.longestRunwayFt);
    io.filled("fboName", a.fboName);
    io.filled("notes", a.notes);
    io.list("runways", a.runways, runwayFields, false);
    io.list("parkingSpots", a.parkingSpots, parkingSpotFields, false);
    io.positive("fuelPricePerGal", a.fuelPricePerGal);
    io.list("frequencies", a.frequencies, [](auto& in, auto& f) {
        in("kind", f.kind);
        in("khz", f.khz);
    }, false);
    io.list("landingAids", a.landingAids, [](auto& in, auto& l) {
        in("runway", l.runway);
        in("ident", l.ident);
        in("category", l.category);
        in("khz", l.khz);
        in("courseMag", l.courseMag);
    }, false);
    io.filled("timeZone", a.timeZone);
    io.filled("openingHours", a.openingHours);
    io.list("notices", a.notices, [](auto& in, auto& n) {
        in.filled("number", n.number);
        in("text", n.text);
        in.filled("fromUtc", n.fromUtc);
        in.filled("untilUtc", n.untilUtc);
        in.filled("closes", n.closes);
    }, false);
    io("createdAt", a.createdAt);
    io("updatedAt", a.updatedAt);
};

constexpr auto weightBalanceFields = [](auto& io, auto& wb) {
    io("bowLbs", wb.bowLbs);
    io("bowArmIn", wb.bowArmIn);
    io("maxRampLbs", wb.maxRampLbs);
    io("mtowLbs", wb.mtowLbs);
    io("mlwLbs", wb.mlwLbs);
    io("mzfwLbs", wb.mzfwLbs);
    io("fuelArmIn", wb.fuelArmIn);
    io.list("stations", wb.stations, [](auto& in, auto& s) {
        in("name", s.name);
        in("kind", s.kind);
        in("armIn", s.armIn);
        in("maxLbs", s.maxLbs);
        in("seats", s.seats);
    });
    io.list("envelope", wb.envelope, [](auto& in, auto& p) {
        in("weightLbs", p.weightLbs);
        in("fwdArmIn", p.fwdArmIn);
        in("aftArmIn", p.aftArmIn);
    });
};

constexpr auto maintenanceFields = [](auto& io, auto& item) {
    io("id", item.id);
    io("name", item.name);
    io("intervalHours", item.intervalHours);
    io("intervalCycles", item.intervalCycles);
    io("intervalDays", item.intervalDays);
    io("lastDoneHours", item.lastDoneHours);
    io("lastDoneCycles", item.lastDoneCycles);
    io("lastDoneDate", item.lastDoneDate);
    io.filled("notes", item.notes);
};

constexpr auto aircraftFields = [](auto& io, auto& ac) {
    io("id", ac.id);
    io("tailNumber", ac.tailNumber);
    io.filled("icaoType", ac.icaoType);
    io("model", ac.model);
    io("category", ac.category);
    io("maxPassengers", ac.maxPassengers);
    io("maxPayloadKg", ac.maxPayloadKg);
    io("cruiseSpeedKts", ac.cruiseSpeedKts);
    io("maxRangeNm", ac.maxRangeNm);
    io("minRunwayFt", ac.minRunwayFt);
    io.filled("homeBaseIcao", ac.homeBaseIcao);
    io.filled("notes", ac.notes);
    io.object("weightBalance", ac.wb, weightBalanceFields);
    io.object("limits", ac.limits, [](auto& in, auto& limits) {
        in("maxCrosswindKts", limits.maxCrosswindKts);
        in("maxTailwindKts", limits.maxTailwindKts);
    });
    io("baseAirframeHours", ac.baseAirframeHours);
    io("baseCycles", ac.baseCycles);
    io.list("maintenance", ac.maintenance, maintenanceFields);
    io.nonZero("burnCorrectionPct", ac.burnCorrectionPct);
    io.positive("charterPricePerHour", ac.charterPricePerHour);
    io.positive("costPerHour", ac.costPerHour);
    io.filled("checklists", ac.checklists);
    io.filled("emergencyChecklists", ac.emergencyChecklists);
    io.filled("atcCallsign", ac.atc.callsign);
    io.filled("atcEquipment", ac.atc.equipment);
    io.filled("atcPbn", ac.atc.pbn);
    io.filled("xplaneFile", ac.xplaneFile);
    io.list("defects", ac.defects, [](auto& in, auto& d) {
        in("id", d.id);
        in("reportedOn", d.reportedOn);
        in.filled("missionCode", d.missionCode);
        in("text", d.text);
        in.filled("deferredTo", d.deferredTo);
        in.positive("maxFlightLevel", d.maxFlightLevel);
        in.filled("restriction", d.restriction);
        in.filled("fixedOn", d.fixedOn);
        in.filled("work", d.work);
    }, false);
    io("createdAt", ac.createdAt);
    io("updatedAt", ac.updatedAt);
};

constexpr auto passengerFields = [](auto& io, auto& p) {
    io("id", p.id);
    io("fullName", p.fullName);
    io("role", p.role, QString("Guest"));
    io.filled("documentRef", p.documentRef);
    io("hasCarryOn", p.hasCarryOn);
    io("baggageKg", p.baggageKg, p.hasCarryOn ? double(kCarryOnKg) : 0.0);
    io("weightKg", p.weightKg);
    io.filled("notes", p.notes);
};

constexpr auto routeFields = [](auto& io, auto& r) {
    io("hasRoute", r.hasRoute);
    io.filled("sourceFilePath", r.sourceFilePath);
    io.filled("origin", r.origin);
    io("flightRules", r.flightRules);
    io("cruisingAltFt", r.cruisingAltFt);
    io.filled("departureIdent", r.departureIdent);
    io.filled("departureRunway", r.departureRunway);
    io.filled("destinationIdent", r.destinationIdent);
    io.filled("destinationRunway", r.destinationRunway);
    io.filled("alternateIdent", r.alternateIdent);
    io.filled("sid", r.sid);
    io.filled("star", r.star);
    io.filled("approach", r.approach);
    io("routeString", r.routeString);
    io("routeDistanceNm", r.routeDistanceNm);
    io.list("waypoints", r.waypoints, [](auto& in, auto& wp) {
        in("ident", wp.ident);
        in.filled("name", wp.name);
        in.filled("type", wp.type);
        in.filled("airway", wp.airway);
        in("latitude", wp.latitude);
        in("longitude", wp.longitude);
        in("altitudeFt", wp.altitudeFt);
    });
};

constexpr auto stationWeatherFields = [](auto& io, auto& s) {
    io("icao", s.icao);
    io("metarRaw", s.metarRaw);
    io("tafRaw", s.tafRaw);
    io("observedUtc", s.observedUtc);
    io("flightCategory", s.flightCategory);
    io.filled("tempC", s.tempC);
    io.filled("dewpointC", s.dewpointC);
    io.filled("qnhHpa", s.qnhHpa);
    io.orNull("windDirDegTrue", s.windDirDegTrue);
    io("windVariable", s.windVariable);
    io("windSpeedKts", s.windSpeedKts);
    io.orNull("windGustKts", s.windGustKts);
    io("visibility", s.visibility);
    io.orNull("ceilingFt", s.ceilingFt);
};

constexpr auto routeForecastFields = [](auto& io, auto& f) {
    io("validUtc", f.validUtc);
    io("routeKey", f.routeKey);
    io.list("winds", f.winds, [](auto& in, auto& w) {
        in("altitudeFt", w.altitudeFt);
        in("headwindKts", w.headwindKts);
        in.filled("tempC", w.tempC);
    });
    io.list("hazards", f.hazards, [](auto& in, auto& h) {
        in("kind", h.kind);
        in("fromNm", h.fromNm);
        in("toNm", h.toNm);
        in("baseFt", h.baseFt);
        in("topFt", h.topFt);
        in("value", h.value);
        in("severe", h.severe);
    });
};

constexpr auto postFlightFields = [](auto& io, auto& pf) {
    io.recorded(pf.recorded);
    io("offBlockUtc", pf.offBlockUtc);
    io("takeoffUtc", pf.takeoffUtc);
    io("landingUtc", pf.landingUtc);
    io("onBlockUtc", pf.onBlockUtc);
    io("fuelOutLbs", pf.fuelOutLbs);
    io("fuelInLbs", pf.fuelInLbs);
    io("landings", pf.landings);
    io("actualPic", pf.actualPic);
    io("actualSic", pf.actualSic);
    io.filled("remarks", pf.remarks);
    io.filled("landedAirportId", pf.landedAirportId);
    io.nonZero("burnCorrectionPct", pf.burnCorrectionPct);
};

constexpr auto missionFields = [](auto& io, auto& m) {
    io("id", m.id);
    io("missionCode", m.missionCode);
    io.filled("title", m.title);
    io.filled("tripId", m.tripId);
    io.positive("agreedPrice", m.agreedPrice);
    io.list("history", m.history, [](auto& in, auto& c) {
        in("atUtc", c.atUtc);
        in.filled("by", c.by);
        in("what", c.what);
    }, false);
    io("status", m.status);
    io("flightType", m.flightType);
    io("departureAirportId", m.departureAirportId);
    io("arrivalAirportId", m.arrivalAirportId);
    io.filled("alternateAirportId", m.alternateAirportId);
    io.filled("aircraftId", m.aircraftId);
    io("departureDateTimeUtc", m.departureDateTimeUtc);
    io.filled("estimatedFlightMinutes", m.estimatedFlightMinutes);
    io.filled("departureRunway", m.departureRunway);
    io.filled("arrivalRunway", m.arrivalRunway);
    io.filled("departureParking", m.departureParking);
    io.filled("arrivalParking", m.arrivalParking);
    io.filled("departureSurface", m.departureSurface);
    io.filled("arrivalSurface", m.arrivalSurface);
    io.filled("takeoffFlaps", m.takeoffFlaps);
    io.filled("landingFlaps", m.landingFlaps);
    io("antiIce", m.antiIce);
    io.positive("extraFuelLbs", m.extraFuelLbs);
    io.list("passengers", m.passengers, passengerFields);
    io.filled("passengerNotes", m.passengerNotes);
    io.object("payload", m.payload, [](auto& in, auto& p) {
        in("hasPayload", p.hasPayload);
        in("description", p.description);
        in("weightKg", p.weightKg);
        in("baggageWeightKg", p.baggageWeightKg);
        in.filled("specialHandling", p.specialHandling);
    });
    io.filled("captainName", m.captainName);
    io.filled("firstOfficerName", m.firstOfficerName);
    io.filled("departureFbo", m.departureFbo);
    io.filled("arrivalFbo", m.arrivalFbo);
    io.filled("cateringNotes", m.cateringNotes);
    io.filled("groundTransportNotes", m.groundTransportNotes);
    io.filled("operationalNotes", m.operationalNotes);
    io.object("proposedRoute", m.proposedRoute, routeFields, m.proposedRoute.hasRoute);
    io.object("weather", m.weather, [](auto& in, auto& wx) {
        in("fetchedAtUtc", wx.fetchedAtUtc);
        in.filled("source", wx.source);
        in.list("stations", wx.stations, stationWeatherFields);
        in.object("route", wx.route, routeForecastFields, wx.route.isValid());
    }, !m.weather.stations.isEmpty());
    io.object("postFlight", m.postFlight, postFlightFields, m.postFlight.recorded);
    io.filled("briefedAtUtc", m.briefedAtUtc);
    io.filled("dispatcherName", m.dispatcherName);
    io.filled("dispatcherLicense", m.dispatcherLicense);
    io.filled("picSignature", m.picSignature);
    io.filled("dispatchReleaseCode", m.dispatchReleaseCode);
    io.filled("signedFingerprint", m.signedFingerprint);
    io.filled("signedAircraftFile", m.signedAircraftFile);
    io("createdAt", m.createdAt);
    io("updatedAt", m.updatedAt);
};

constexpr auto crewFields = [](auto& io, auto& c) {
    io("name", c.name);
    io("position", c.position);
    io.filled("licence", c.licence);
    io.filled("licenceExpiry", c.licenceExpiry);
    io.filled("medicalExpiry", c.medicalExpiry);
    io.filled("baseIcao", c.baseIcao);
    io.filled("simbriefId", c.simbriefId);
    io.filled("notes", c.notes);
};

constexpr auto settingsFields = [](auto& io, auto& s) {
    io("airlineCode", s.airlineCode);
    io.filled("airlineCallsign", s.airlineCallsign);
    io("dispatcherName", s.dispatcherName);
    io("dispatcherLicense", s.dispatcherLicense);
    io("stationId", s.stationId);
    io("landingFactor", s.landingFactor);
    io("xplaneHost", s.xplaneHost);
    io("xplaneUdpPort", s.xplaneUdpPort);
    io.filled("xplaneFolder", s.xplaneFolder);
    io.filled("littleNavmapPath", s.littleNavmapPath);
    io("chartWebsite", s.chartWebsite);
    io("loadsInPounds", s.loadsInPounds);
    io("weightsInKilograms", s.weightsInKilograms);
    io("minTurnaroundMin", s.minTurnaroundMin);
    io("webServerPort", s.webServerPort);
    io.filled("webServerCode", s.webServerCode);
    io("webServerAutoStart", s.webServerAutoStart);
    io("webServerBriefing", s.webServerBriefing);
    io.object("economy", s.economy, [](auto& in, auto& economy) {
        in("enabled", economy.enabled);
        in("currency", economy.currency);
        in("fuelPricePerGal", economy.fuelPricePerGal);
        in("crewCostPerHour", economy.crewCostPerHour);
        in("airportFee", economy.airportFee);
    });
    io.object("weatherMinimums", s.minimums, [](auto& in, auto& minimums) {
        in("ceilingFt", minimums.ceilingFt);
        in("visibilitySm", minimums.visibilitySm);
        in("maxWindKts", minimums.maxWindKts);
    });
    io.object("crewLimits", s.crewLimits, [](auto& in, auto& limits) {
        in("maxDutyHours", limits.maxDutyHours);
        in("minRestHours", limits.minRestHours);
        in("maxFlightHours28Days", limits.maxFlightHours28Days);
    });
};

constexpr auto rootFields = [](auto& io, auto& data) {
    io("companyName", data.settings.airlineName);
    io.filled("companyLogo", data.settings.airlineLogo);
    io.filled("companyColour", data.settings.airlineColour);
    io.filled("defaultCaptain", data.defaultCaptain);
    io.object("settings", data.settings, settingsFields);
    io.list("crew", data.crew, crewFields, false);
    io.list("airports", data.airports, airportFields);
    io.list("aircraft", data.aircraft, aircraftFields);
    io.list("missions", data.missions, missionFields);
};

// Values that cannot work are replaced by the defaults.
DispatchSettings checkedSettings(DispatchSettings s) {
    const DispatchSettings defaults;
    if (s.airlineName.trimmed().isEmpty()) s.airlineName = defaults.airlineName;
    if (s.airlineCode.trimmed().isEmpty()) s.airlineCode = defaults.airlineCode;
    s.xplaneHost = s.xplaneHost.trimmed();
    if (s.xplaneHost.isEmpty()) s.xplaneHost = defaults.xplaneHost;
    if (s.xplaneUdpPort <= 0 || s.xplaneUdpPort > 65535) s.xplaneUdpPort = defaults.xplaneUdpPort;
    s.xplaneFolder = s.xplaneFolder.trimmed();
    s.littleNavmapPath = s.littleNavmapPath.trimmed();
    if (s.webServerPort < 1024 || s.webServerPort > 65535) s.webServerPort = defaults.webServerPort;
    s.webServerCode = s.webServerCode.trimmed();
    if (s.minTurnaroundMin < 0) s.minTurnaroundMin = 0;
    return s;
}

} // namespace

QJsonObject JsonDataStore::serialize(const AppData& data) {
    Writer io;
    io("schemaVersion", data.schemaVersion);
    rootFields(io, data);
    return io.json;
}

bool JsonDataStore::deserialize(const QJsonObject& root, AppData& outData, QString* error) {
    if (!root.value("airports").isArray() || !root.value("missions").isArray()) {
        if (error) *error = "missing 'airports' or 'missions' list";
        return false;
    }

    outData = AppData{};
    Reader io(root);
    io("schemaVersion", outData.schemaVersion, 1);
    rootFields(io, outData);
    outData.settings = checkedSettings(outData.settings);

    if (outData.schemaVersion < AppData::kCurrentSchemaVersion) migrate(outData);
    return true;
}

void JsonDataStore::migrate(AppData& data) {
    if (data.schemaVersion < 2) {
        // v2: release fingerprints.
        // Existing sign-offs stay valid: they cover the mission as it is now.
        for (auto& m : data.missions) {
            if (isSignedStatus(m.status) && m.signedFingerprint.isEmpty()) {
                m.signedFingerprint = dispatchFingerprint(m);
            }
        }
        data.schemaVersion = 2;
    }
}

} // namespace apron
