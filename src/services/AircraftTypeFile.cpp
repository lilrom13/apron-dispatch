#include "AircraftTypeFile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <cmath>
#include <functional>
#include <type_traits>
#include <algorithm>

namespace apron {

namespace {

constexpr qint64 kMaxFileBytes = 8 * 1024 * 1024;

struct FileError {
    QString text;
};

// Where a value stands in the file. Put into words only for a message: a file has several hundred thousand values.
struct Place {
    const QString& section;
    int row = 0;
    const char* column = "";
    operator QString() const { return QString("%1, row %2: %3").arg(section).arg(row).arg(QLatin1String(column)); }
};

template <typename Where>
double checkedNumber(const QJsonValue& v, const Where& where, double min, double max, bool whole) {
    if (!v.isDouble()) throw FileError{QString(where) + " must be a number."};
    const double d = v.toDouble();
    if (d < min || d > max) {
        throw FileError{QString("%1 is %2, expected %3 to %4.")
                            .arg(QString(where), QString::number(d), QString::number(min, 'f', 0), QString::number(max, 'f', 0))};
    }
    if (whole && d != std::floor(d)) throw FileError{QString("%1 is %2, expected a whole number.").arg(QString(where)).arg(d)};
    return d;
}

// ---- Tables: "columns" names the fields in any order, "rows" holds the values ---------------------

enum Rule { Required, Optional, MayBeNull, OptionalOrNull };

template <typename Field>
Field readValue(const QJsonValue& v, const Place& where, double min, double max) {
    if constexpr (std::is_same_v<Field, QString>) {
        const QString text = v.toString().trimmed();
        if (text.isEmpty()) throw FileError{QString(where) + " must be a text in quotes."};
        return text;
    } else if constexpr (std::is_same_v<Field, bool>) {
        if (!v.isBool()) throw FileError{QString(where) + " must be true or false."};
        return v.toBool();
    } else {
        return static_cast<Field>(checkedNumber(v, where, min, max, std::is_same_v<Field, int>));
    }
}

template <typename Field>
constexpr AircraftFileCell cellKind() {
    if constexpr (std::is_same_v<Field, QString>) return AircraftFileCell::Text;
    else if constexpr (std::is_same_v<Field, bool>) return AircraftFileCell::Flag;
    else return AircraftFileCell::Number;
}

template <typename Row>
struct Column {
    const char* name;
    Rule rule;
    bool key; // two rows must differ in at least one key column
    AircraftFileCell kind;
    std::function<void(Row&, const QJsonValue&, const Place& where)> set;

    template <typename Field>
    Column(const char* name, Field Row::*field, double min = 0, double max = 0, Rule rule = Required, bool key = false)
        : name(name), rule(rule), key(key), kind(cellKind<Field>()), set([=](Row& row, const QJsonValue& v, const Place& where) {
              if (!v.isNull() || (rule != MayBeNull && rule != OptionalOrNull)) row.*field = readValue<Field>(v, where, min, max);
          }) {}
};

// The file, or only the wish to know its tables
struct Source {
    const QJsonObject& file;
    QList<AircraftFileTable>* tables = nullptr;
};

template <typename Row>
QList<Row> readTable(const Source& source, const QString& section, const QList<Column<Row>>& known) {
    if (source.tables) {
        AircraftFileTable t{section, {}};
        for (const Column<Row>& c : known) {
            t.columns << AircraftFileColumn{c.name, c.kind, c.rule == Required || c.rule == MayBeNull, c.rule == MayBeNull || c.rule == OptionalOrNull};
        }
        source.tables->append(t);
    }
    const QJsonObject& file = source.file;
    if (!file.contains(section)) return {};
    const QJsonObject table = file.value(section).toObject();
    const QJsonArray names = table.value("columns").toArray();
    const QJsonArray rows = table.value("rows").toArray();
    if (names.isEmpty() || rows.isEmpty()) throw FileError{section + " needs \"columns\" and \"rows\"."};

    QList<const Column<Row>*> order;
    for (const QJsonValue& name : names) {
        const Column<Row>* found = nullptr;
        for (const Column<Row>& col : known) {
            if (name.toString() == QLatin1String(col.name)) found = &col;
        }
        if (!found) throw FileError{QString("%1: unknown column \"%2\".").arg(section, name.toString())};
        if (order.contains(found)) throw FileError{QString("%1: column \"%2\" is there twice.").arg(section, name.toString())};
        order << found;
    }
    for (const Column<Row>& col : known) {
        if (col.rule != Optional && col.rule != OptionalOrNull && !order.contains(&col)) {
            throw FileError{QString("%1: the column \"%2\" is missing.").arg(section, QLatin1String(col.name))};
        }
    }

    QList<Row> out;
    QSet<QString> seen;
    for (int i = 0; i < rows.size(); ++i) {
        const auto where = [&] { return QString("%1, row %2").arg(section).arg(i + 1); };
        const QJsonArray values = rows[i].toArray();
        if (values.size() != order.size()) {
            throw FileError{QString("%1 has %2 values for %3 columns.").arg(where()).arg(values.size()).arg(order.size())};
        }
        Row row;
        QStringList conditions;
        for (int c = 0; c < order.size(); ++c) {
            order[c]->set(row, values[c], Place{section, i + 1, order[c]->name});
            if (order[c]->key) conditions << values[c].toVariant().toString();
        }
        const QString key = conditions.join('|');
        if (seen.contains(key)) throw FileError{where() + " repeats the conditions of an earlier row."};
        seen.insert(key);
        out << row;
    }
    return out;
}

constexpr double kMaxWeight = 1'500'000;
constexpr double kMaxAltitude = 60'000;

void readTables(const Source& file, PerformanceTables& t) {
    using T = TakeoffRow;
    t.takeoff = readTable<T>(file, "takeoff", {
        {"flaps", &T::flaps, 0, 0, Required, true},
        {"antiIce", &T::antiIce, 0, 0, Required, true},
        {"pressureAltFt", &T::pressureAltFt, -2000, 20000, Required, true},
        {"oatC", &T::oatC, -80, 60, Required, true},
        {"weightLbs", &T::weightLbs, 100, kMaxWeight, Required, true},
        {"v1", &T::v1Kias, 20, 250, MayBeNull},
        {"vr", &T::vrKias, 20, 250, MayBeNull},
        {"v2", &T::v2Kias, 20, 300, MayBeNull},
        {"fieldFt", &T::fieldLengthFt, 100, 30000, MayBeNull},
        {"runway", &T::runway, 0, 0, Optional, true},
        {"v1Tw10", &T::v1Tw10Kias, 20, 250, OptionalOrNull},
        {"fieldTw10Ft", &T::fieldTw10Ft, 100, 40000, OptionalOrNull},
        {"v1Hw10", &T::v1Hw10Kias, 20, 250, OptionalOrNull},
        {"fieldHw10Ft", &T::fieldHw10Ft, 100, 30000, OptionalOrNull},
        {"v1Hw20", &T::v1Hw20Kias, 20, 250, OptionalOrNull},
        {"fieldHw20Ft", &T::fieldHw20Ft, 100, 30000, OptionalOrNull},
        {"v1Hw30", &T::v1Hw30Kias, 20, 250, OptionalOrNull},
        {"fieldHw30Ft", &T::fieldHw30Ft, 100, 30000, OptionalOrNull},
    });
    using R = ReturnSpeedRow;
    t.returnSpeeds = readTable<R>(file, "returnSpeeds", {
        {"antiIce", &R::antiIce, 0, 0, Required, true},
        {"weightLbs", &R::weightLbs, 100, kMaxWeight, Required, true},
        {"vapp", &R::vappKias, 20, 250},
        {"vref", &R::vrefKias, 20, 250},
    });
    using C = ClimbRow;
    t.climb = readTable<C>(file, "climb", {
        {"antiIce", &C::antiIce, 0, 0, Required, true},
        {"altitudeFt", &C::altitudeFt, 0, kMaxAltitude, Required, true},
        {"weightLbs", &C::weightLbs, 100, kMaxWeight, Required, true},
        {"minutes", &C::minutes, 0, 300},
        {"nm", &C::nm, 0, 2000},
        {"fuelLbs", &C::fuelLbs, 0, 200000},
        {"fpm", &C::fpm, 0, 20000},
        {"kias", &C::kias, 20, 500, Optional},
    });
    using Z = CruiseRow;
    t.cruise = readTable<Z>(file, "cruise", {
        {"mode", &Z::mode, 0, 0, Required, true},
        {"altitudeFt", &Z::altitudeFt, 0, kMaxAltitude, Required, true},
        {"weightLbs", &Z::weightLbs, 100, kMaxWeight, Required, true},
        {"ktas", &Z::ktas, 30, 1500},
        {"fuelLbsPerHour", &Z::fuelFlowLph, 1, 100000},
        {"kias", &Z::kias, 20, 600, Optional},
        {"mach", &Z::mach, 0, 3, Optional},
        {"n1", &Z::n1, 0, 120, Optional},
        {"nmPer100LbHw50", &Z::nmPer100LbHw50, 0, 1000, Optional},
        {"nmPer100Lb", &Z::nmPer100Lb, 0, 1000, Optional},
        {"nmPer100LbTw50", &Z::nmPer100LbTw50, 0, 1000, Optional},
    });
    for (Z& r : t.cruise) {
        const auto calculateIfMissing = [&r](double& field, int windKts) {
            if (field <= 0.0) field = 100.0 * (r.ktas + windKts) / r.fuelFlowLph;
        };
        calculateIfMissing(r.nmPer100LbHw50, -50);
        calculateIfMissing(r.nmPer100Lb, 0);
        calculateIfMissing(r.nmPer100LbTw50, 50);
    }
    using D = DescentRow;
    t.descent = readTable<D>(file, "descent", {
        {"mode", &D::mode, 0, 0, Required, true},
        {"antiIce", &D::antiIce, 0, 0, Required, true},
        {"altitudeFt", &D::altitudeFt, 0, kMaxAltitude, Required, true},
        {"weightLbs", &D::weightLbs, 100, kMaxWeight, Required, true},
        {"minutes", &D::minutes, 0, 300},
        {"nm", &D::nm, 0, 2000},
        {"fuelLbs", &D::fuelLbs, 0, 200000},
        {"kias", &D::kias, 20, 600},
    });
    using H = HoldingRow;
    t.holding = readTable<H>(file, "holding", {
        {"antiIce", &H::antiIce, 0, 0, Required, true},
        {"altitudeFt", &H::altitudeFt, 0, kMaxAltitude, Required, true},
        {"weightLbs", &H::weightLbs, 100, kMaxWeight, Required, true},
        {"kias", &H::kias, 20, 600},
        {"fuelLbsPerHour", &H::fuelFlowLph, 1, 100000},
    });
    using A = AltitudeForDistanceRow;
    t.altitudeForDistance = readTable<A>(file, "altitudeForDistance", {
        {"belowNm", &A::belowNm, 1, 20000, MayBeNull, true},
        {"altitudeFt", &A::altitudeFt, 0, kMaxAltitude},
    });
}

void readRunwayTables(const Source& file, PerformanceTables& t) {
    using L = LandingRow;
    t.landing = readTable<L>(file, "landing", {
        {"flaps", &L::flaps, 0, 0, Required, true},
        {"pressureAltFt", &L::pressureAltFt, -2000, 20000, Required, true},
        {"oatC", &L::oatC, -80, 60, Required, true},
        {"weightLbs", &L::weightLbs, 100, kMaxWeight, Required, true},
        {"vapp", &L::vappKias, 20, 250, MayBeNull},
        {"vref", &L::vrefKias, 20, 250, MayBeNull},
        {"distanceFt", &L::distanceFt, 100, 30000, MayBeNull},
        {"distanceTw10Ft", &L::distanceTw10Ft, 100, 40000, OptionalOrNull},
        {"distanceHw10Ft", &L::distanceHw10Ft, 100, 30000, OptionalOrNull},
        {"distanceHw20Ft", &L::distanceHw20Ft, 100, 30000, OptionalOrNull},
        {"distanceHw30Ft", &L::distanceHw30Ft, 100, 30000, OptionalOrNull},
    });
    using TL = TakeoffLimitRow;
    t.takeoffLimits = readTable<TL>(file, "takeoffLimits", {
        {"flaps", &TL::flaps, 0, 0, Required, true},
        {"antiIce", &TL::antiIce, 0, 0, Required, true},
        {"pressureAltFt", &TL::pressureAltFt, -2000, 20000, Required, true},
        {"oatC", &TL::oatC, -80, 60, Required, true},
        {"maxLbs", &TL::maxLbs, 100, kMaxWeight, MayBeNull},
    });
    using LL = LandingLimitRow;
    t.landingLimits = readTable<LL>(file, "landingLimits", {
        {"flaps", &LL::flaps, 0, 0, Required, true},
        {"pressureAltFt", &LL::pressureAltFt, -2000, 20000, Required, true},
        {"oatC", &LL::oatC, -80, 60, Required, true},
        {"slopePercent", &LL::slopePercent, -10, 0, Optional, true},
        {"windKts", &LL::windKts, -50, 0, Optional, true},
        {"maxLbs", &LL::maxLbs, 100, kMaxWeight, MayBeNull},
    });
    using G = ClimbGradientRow;
    t.climbGradients = readTable<G>(file, "climbGradients", {
        {"segment", &G::segment, 0, 0, Required, true},
        {"flaps", &G::flaps, 0, 0, Required, true},
        {"antiIce", &G::antiIce, 0, 0, Required, true},
        {"pressureAltFt", &G::pressureAltFt, -2000, kMaxAltitude, Required, true},
        {"oatC", &G::oatC, -90, 60, Required, true},
        {"weightLbs", &G::weightLbs, 100, kMaxWeight, Required, true},
        {"percent", &G::percent, -50, 100},
    });
    using RC = RunwayConditionRow;
    t.runwayConditions = readTable<RC>(file, "runwayConditions", {
        {"phase", &RC::phase, 0, 0, Required, true},
        {"flaps", &RC::flaps, 0, 0, Required, true},
        {"condition", &RC::condition, 0, 0, Required, true},
        {"dryFt", &RC::dryFt, 100, 40000, Required, true},
        {"requiredFt", &RC::requiredFt, 100, 60000},
        {"tailwindFactor", &RC::tailwindFactor, 1, 5, OptionalOrNull},
    });
    using RS = RunwaySlopeRow;
    t.runwaySlopes = readTable<RS>(file, "runwaySlopes", {
        {"phase", &RS::phase, 0, 0, Required, true},
        {"flaps", &RS::flaps, 0, 0, Required, true},
        {"antiIce", &RS::antiIce, 0, 0, Optional, true},
        {"runway", &RS::runway, 0, 0, Optional, true},
        {"slopePercent", &RS::slopePercent, -10, 10, Required, true},
        {"levelFt", &RS::levelFt, 100, 40000, Required, true},
        {"correctedFt", &RS::correctedFt, 100, 60000},
    });
}

// ---- Checks across rows ---------------------------------------------------------------------------

void checkTakeoffTable(const PerformanceTables& t) {
    QHash<QString, QSet<int>> chartWeights; // by flaps and anti-ice
    QHash<QString, QSet<int>> blockWeights; // by flaps, anti-ice, altitude and temperature
    const auto chartOf = [](const TakeoffRow& r) {
        return QString("flaps %1, anti-ice %2%3").arg(r.flaps, r.antiIce ? "on" : "off", r.runway == kDryRunway ? "" : ", " + r.runway);
    };
    const auto blockOf = [&](const TakeoffRow& r) {
        return QString("%1, %2 ft, %3 C").arg(chartOf(r)).arg(r.pressureAltFt).arg(r.oatC);
    };
    for (int i = 0; i < t.takeoff.size(); ++i) {
        const TakeoffRow& r = t.takeoff[i];
        const int figures = (r.v1Kias > 0) + (r.vrKias > 0) + (r.v2Kias > 0) + (r.fieldLengthFt > 0);
        if (figures != 0 && figures != 4) {
            throw FileError{QString("takeoff, row %1: give all of v1, vr, v2 and fieldFt, or null for all four.").arg(i + 1)};
        }
        chartWeights[chartOf(r)].insert(r.weightLbs);
        blockWeights[blockOf(r)].insert(r.weightLbs);
    }
    for (const TakeoffRow& r : t.takeoff) {
        if (blockWeights[blockOf(r)].size() != chartWeights[chartOf(r)].size()) {
            throw FileError{QString("takeoff: some weights are missing for %1. Use null where the chart gives no figure.")
                                .arg(blockOf(r))};
        }
    }
}

void expectOneOf(const QString& section, int row, const QString& value, const QStringList& allowed) {
    if (allowed.contains(value)) return;
    throw FileError{QString("%1, row %2: \"%3\" is not one of: %4.").arg(section).arg(row + 1).arg(value, allowed.join(", "))};
}

void checkRunwayTables(const PerformanceTables& t) {
    const QStringList phases{"takeoff", "landing"};
    const QStringList surfaces{kDryRunway, kWetRunway};
    const QStringList segments{"second", "enroute", "approach"};
    for (int i = 0; i < t.takeoff.size(); ++i) expectOneOf("takeoff", i, t.takeoff[i].runway, surfaces);
    for (int i = 0; i < t.runwayConditions.size(); ++i) expectOneOf("runwayConditions", i, t.runwayConditions[i].phase, phases);
    for (int i = 0; i < t.runwaySlopes.size(); ++i) {
        expectOneOf("runwaySlopes", i, t.runwaySlopes[i].phase, phases);
        expectOneOf("runwaySlopes", i, t.runwaySlopes[i].runway, surfaces);
    }
    for (int i = 0; i < t.climbGradients.size(); ++i) expectOneOf("climbGradients", i, t.climbGradients[i].segment, segments);
    for (int i = 0; i < t.landing.size(); ++i) {
        const LandingRow& r = t.landing[i];
        const int figures = (r.vappKias > 0) + (r.vrefKias > 0) + (r.distanceFt > 0);
        if (figures != 0 && figures != 3) {
            throw FileError{QString("landing, row %1: give all of vapp, vref and distanceFt, or null for all three.").arg(i + 1)};
        }
    }
    const QStringList takeoffFlaps = t.flapSettings();
    for (int i = 0; i < t.takeoffLimits.size(); ++i) expectOneOf("takeoffLimits", i, t.takeoffLimits[i].flaps, takeoffFlaps);
    const QStringList landingFlaps = t.landingFlapSettings();
    for (int i = 0; i < t.landingLimits.size(); ++i) expectOneOf("landingLimits", i, t.landingLimits[i].flaps, landingFlaps);
}

void checkAltitudeRule(const PerformanceTables& t) {
    int previous = 0;
    for (int i = 0; i < t.altitudeForDistance.size(); ++i) {
        const int below = t.altitudeForDistance[i].belowNm;
        const bool last = i + 1 == t.altitudeForDistance.size();
        if (last ? below != 0 : below <= previous) {
            throw FileError{"altitudeForDistance: belowNm must rise from row to row and end with null (any distance)."};
        }
        previous = below;
    }
}

// ---- Single values ----------------------------------------------------------------------------------

struct Values {
    QString section;
    QJsonObject object;

    Values(const QJsonObject& file, const QString& name) : section(name), object(file.value(name).toObject()) {
        if (object.isEmpty()) throw FileError{QString("The section \"%1\" is missing.").arg(name)};
    }
    bool has(const char* name) const { return object.contains(QLatin1String(name)); }
    double number(const char* name, double min, double max, bool whole = false) const {
        if (!has(name)) throw FileError{QString("%1: \"%2\" is missing.").arg(section, QLatin1String(name))};
        return checkedNumber(object.value(QLatin1String(name)), QString("%1: %2").arg(section, QLatin1String(name)),
                             min, max, whole);
    }
    int whole(const char* name, double min, double max) const { return static_cast<int>(number(name, min, max, true)); }
    int wholeOr(int ifMissing, const char* name, double min, double max) const {
        return has(name) ? whole(name, min, max) : ifMissing;
    }
    double numberOr(double ifMissing, const char* name, double min, double max) const {
        return has(name) ? number(name, min, max) : ifMissing;
    }
};

QStringList textList(const QJsonObject& file, const char* name) {
    QStringList out;
    for (const QJsonValue& v : file.value(QLatin1String(name)).toArray()) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) out << s;
    }
    return out;
}

PerformanceTables readFile(const QJsonObject& file) {
    if (file.value("format").toString() != "apron-aircraft-type") {
        throw FileError{"This is not an aircraft file (\"format\" must be \"apron-aircraft-type\")."};
    }
    if (file.value("formatVersion").toInt() != 1) {
        throw FileError{"This aircraft file was made for another version of the program (\"formatVersion\" must be 1)."};
    }

    PerformanceTables t;
    t.name = file.value("name").toString().trimmed();
    if (t.name.isEmpty()) throw FileError{"\"name\" is missing."};
    t.icaoTypes = textList(file, "icaoTypes");
    if (t.icaoTypes.isEmpty()) throw FileError{"\"icaoTypes\" needs at least one type, for example [\"C25A\"]."};
    t.modelContains = textList(file, "modelContains");
    t.revision = file.value("revision").toString().trimmed();
    t.author = file.value("author").toString().trimmed();
    t.source = file.value("source").toString().trimmed();
    t.license = file.value("license").toString().trimmed();
    t.emergencyChecklists = textList(file, "emergencyChecklists").join('\n');

    const Values weights(file, "weights");
    t.weights.bowLbs = weights.whole("bowLbs", 100, kMaxWeight);
    t.weights.mtowLbs = weights.whole("mtowLbs", t.weights.bowLbs + 1, kMaxWeight);
    t.weights.maxRampLbs = weights.wholeOr(0, "maxRampLbs", t.weights.mtowLbs, kMaxWeight);
    t.weights.mlwLbs = weights.wholeOr(0, "mlwLbs", t.weights.bowLbs, t.weights.mtowLbs);
    t.weights.mzfwLbs = weights.wholeOr(0, "mzfwLbs", t.weights.bowLbs, t.weights.mtowLbs);
    t.typicalTakeoffLbs = weights.wholeOr((t.weights.bowLbs + t.weights.mtowLbs) / 2, "typicalTakeoffLbs",
                                          t.weights.bowLbs, t.weights.mtowLbs);
    t.maxPayloadLbs = weights.wholeOr(0, "maxPayloadLbs", 1, t.weights.mtowLbs - t.weights.bowLbs);

    if (file.contains("aircraft")) {
        const Values aircraft(file, "aircraft");
        if (aircraft.has("category")) {
            t.category = aircraft.object.value("category").toString().trimmed();
            if (!aircraftCategoryList().contains(t.category)) {
                throw FileError{QString("aircraft: \"category\" must be one of: %1.").arg(aircraftCategoryList().join(", "))};
            }
        }
        t.maxPassengers = aircraft.wholeOr(0, "maxPassengers", 1, 500);
        t.maxRangeNm = aircraft.wholeOr(0, "maxRangeNm", 50, 10000);
        t.minRunwayFt = aircraft.wholeOr(0, "minRunwayFt", 500, 15000);
        t.cruiseKtas = aircraft.wholeOr(0, "cruiseKtas", 60, 700);
        if (aircraft.has("fuelType")) {
            t.fuelType = aircraft.object.value("fuelType").toString().trimmed().toLower();
            if (t.fuelType != "jet" && t.fuelType != "avgas") {
                throw FileError{"aircraft: \"fuelType\" must be \"jet\" or \"avgas\"."};
            }
        }
    }

    const Values fuel(file, "fuel");
    t.usableFuelLbs = fuel.whole("usableLbs", 1, kMaxWeight);
    t.taxiFuelLbs = fuel.wholeOr(0, "taxiLbs", 0, 20000);
    t.contingencyPercent = fuel.numberOr(5, "contingencyPercent", 0, 50);
    t.typicalLoadLbs = fuel.wholeOr(t.usableFuelLbs / 2, "typicalLoadLbs", 0, t.usableFuelLbs);
    t.alternateKtas = fuel.number("alternateKtas", 30, 1500);
    t.alternateFuelFlowLph = fuel.number("alternateFuelLbsPerHour", 1, 100000);

    if (file.contains("limits")) {
        const Values limits(file, "limits");
        t.maxTailwindKts = limits.wholeOr(0, "maxTailwindKts", 1, 50);
        t.maxCrosswindKts = limits.wholeOr(0, "maxCrosswindKts", 1, 80);
        t.maxAltitudeFt = limits.wholeOr(0, "maxAltitudeFt", 1000, kMaxAltitude);
        t.maxAirportAltitudeFt = limits.wholeOr(0, "maxAirportAltitudeFt", 1000, 20000);
    }

    readTables({file}, t);
    readRunwayTables({file}, t);
    if (t.hasTakeoff()) t.enrouteClimbKias = Values(file, "takeoff").wholeOr(0, "enrouteClimbKias", 20, 500);
    if (!t.climb.isEmpty()) t.climbSchedule = file.value("climb").toObject().value("schedule").toString().trimmed();
    if (!t.cruise.isEmpty()) t.antiIceFuelFactor = Values(file, "cruise").numberOr(1, "antiIceFuelFactor", 1, 2);

    if (!t.hasProfile() && !(t.climb.isEmpty() && t.cruise.isEmpty() && t.descent.isEmpty())) {
        throw FileError{"Climb, cruise and descent belong together: one of the three tables is missing."};
    }
    if (!t.hasTakeoff() && !t.hasProfile()) {
        throw FileError{"The file needs a takeoff table, or climb, cruise and descent tables."};
    }
    checkRunwayTables(t);
    checkTakeoffTable(t);
    checkAltitudeRule(t);
    return t;
}

} // namespace

const QList<AircraftFileTable>& aircraftFileTables() {
    static const QList<AircraftFileTable> all = [] {
        QList<AircraftFileTable> tables;
        PerformanceTables none;
        const QJsonObject empty;
        readTables({empty, &tables}, none);
        readRunwayTables({empty, &tables}, none);
        return tables;
    }();
    return all;
}

std::optional<PerformanceTables> readAircraftType(const QByteArray& json, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) -> std::optional<PerformanceTables> {
        if (errorOut) *errorOut = why;
        return std::nullopt;
    };
    if (json.size() > kMaxFileBytes) return fail("The file is too large for an aircraft file.");
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        const int line = static_cast<int>(json.left(parseError.offset).count('\n')) + 1;
        return fail(QString("The file is not valid JSON, line %1: %2.").arg(line).arg(parseError.errorString()));
    }
    try {
        PerformanceTables tables = readFile(doc.object());
        tables.checksum = QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha256).toHex().left(8)).toUpper();
        return tables;
    } catch (const FileError& e) {
        return fail(e.text);
    }
}

AircraftTypes loadAircraftTypes(const QStringList& folders) {
    AircraftTypes out;
    QStringList labels; // of out.types, for the messages
    for (const QString& folder : folders) {
        const QDir dir(folder);
        const qsizetype fromEarlierFolders = out.types.size();
        for (const QString& name : dir.entryList({"*.json"}, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
            const QString label = folder == folders.first() ? name : QString("%1 in %2").arg(name, QDir::toNativeSeparators(folder));
            QFile f(dir.filePath(name));
            if (!f.open(QIODevice::ReadOnly)) {
                out.problems << QString("%1: %2").arg(label, f.errorString());
                continue;
            }
            QString error;
            auto type = readAircraftType(f.read(kMaxFileBytes + 1), &error);
            if (!type) {
                out.problems << QString("%1: %2").arg(label, error);
                continue;
            }
            type->fileName = name;
            if (std::any_of(out.types.cbegin(), out.types.cbegin() + fromEarlierFolders,
                            [&](const PerformanceTables& other) { return other.checksum == type->checksum; })) {
                continue;
            }
            for (qsizetype i = 0; i < out.types.size(); ++i) {
                for (const QString& icao : type->icaoTypes) {
                    if (out.types[i].icaoTypes.contains(icao, Qt::CaseInsensitive)) {
                        out.problems << QString("%1: not used for %2, which %3 already covers.").arg(label, icao, labels[i]);
                    }
                }
            }
            out.types << *type;
            labels << label;
        }
    }
    return out;
}

} // namespace apron
