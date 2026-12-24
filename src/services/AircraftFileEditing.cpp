#include "AircraftFileEditing.h"
#include "domain/Language.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>

namespace apron {

const QList<AircraftFileValue>& aircraftFileValues() {
    using enum AircraftFileCell;
    static const QList<AircraftFileValue> all{
        {"", "name", tl("Name"), Text, false, true},
        {"", "icaoTypes", tl("ICAO types"), Text, true, true},
        {"", "modelContains", tl("Words in the model name"), Text, true},
        {"", "revision", tl("Revision"), Text},
        {"", "author", tl("Author"), Text},
        {"", "source", tl("Where the figures come from"), Text},
        {"", "license", tl("How others may use the file"), Text},
        {"weights", "bowLbs", tl("Basic operating weight, crew included (lb)"), Number, false, true},
        {"weights", "mtowLbs", tl("Max takeoff weight (lb)"), Number, false, true},
        {"weights", "maxRampLbs", tl("Max ramp weight (lb)")},
        {"weights", "mlwLbs", tl("Max landing weight (lb)")},
        {"weights", "mzfwLbs", tl("Max zero fuel weight (lb)")},
        {"weights", "maxPayloadLbs", tl("Max payload (lb)")},
        {"weights", "typicalTakeoffLbs", tl("Usual takeoff weight (lb)")},
        {"fuel", "usableLbs", tl("Usable fuel (lb)"), Number, false, true},
        {"fuel", "alternateKtas", tl("Speed to the alternate (KTAS)"), Number, false, true},
        {"fuel", "alternateFuelLbsPerHour", tl("Fuel flow to the alternate (lb/h)"), Number, false, true},
        {"fuel", "taxiLbs", tl("Taxi fuel (lb)")},
        {"fuel", "contingencyPercent", tl("Contingency (%)")},
        {"fuel", "typicalLoadLbs", tl("Usual fuel load (lb)")},
        {"aircraft", "category", tl("Category"), Text},
        {"aircraft", "maxPassengers", tl("Max passengers")},
        {"aircraft", "maxRangeNm", tl("Range (NM)")},
        {"aircraft", "minRunwayFt", tl("Shortest runway (ft)")},
        {"aircraft", "cruiseKtas", tl("Cruise speed (KTAS)")},
        {"aircraft", "fuelType", tl("Fuel"), Text},
        {"limits", "maxTailwindKts", tl("Max tailwind (kt)")},
        {"limits", "maxCrosswindKts", tl("Max crosswind (kt)")},
        {"limits", "maxAltitudeFt", tl("Max altitude (ft)")},
        {"limits", "maxAirportAltitudeFt", tl("Highest airport (ft)")},
        {"takeoff", "enrouteClimbKias", tl("Climb speed after takeoff (KIAS)")},
        {"climb", "schedule", tl("Climb speeds, as a text"), Text},
        {"cruise", "antiIceFuelFactor", tl("Cruise fuel flow with anti-ice (1.05 = 5 % more)")},
    };
    return all;
}

QString titleOfTable(const QString& section) {
    static const QHash<QString, QString> titles{
        {"takeoff", tl("Takeoff")},
        {"returnSpeeds", tl("Return speeds")},
        {"climb", tl("Climb")},
        {"cruise", tl("Cruise")},
        {"descent", tl("Descent")},
        {"holding", tl("Holding")},
        {"altitudeForDistance", tl("Cruise level by distance")},
        {"landing", tl("Landing")},
        {"takeoffLimits", tl("Takeoff weight limits")},
        {"landingLimits", tl("Landing weight limits")},
        {"climbGradients", tl("Climb with one engine")},
        {"runwayConditions", tl("Wet and covered runways")},
        {"runwaySlopes", tl("Runway slopes")},
    };
    return titles.value(section, section);
}

QString hintOfTable(const QString& section) {
    static const QHash<QString, QString> hints{
        {"takeoff", tl("Speeds and field length. Every altitude and temperature needs a row for every weight; leave the figures empty where the chart has none. The first flaps are the standard ones.")},
        {"returnSpeeds", tl("Speeds for coming back right after takeoff.")},
        {"climb", tl("From sea level to the altitude. The weight is the one at takeoff.")},
        {"cruise", tl("The first mode is the standard one. A row for every level and weight of the chart.")},
        {"descent", tl("From the altitude to sea level. The first mode is the standard one.")},
        {"holding", tl("The final reserve is worked out from the row nearest to 5,000 ft.")},
        {"altitudeForDistance", tl("The cruise level for a trip without a flight plan. Leave belowNm of the last row empty: any distance.")},
        {"landing", tl("Speeds and distance from 50 ft on a dry runway. Leave the figures empty where the chart has none.")},
        {"takeoffLimits", tl("The highest weight that climbs well enough with one engine. Empty = no takeoff there.")},
        {"landingLimits", tl("The highest weight for a go-around with one engine and for the brakes. Slope and wind: zero or negative.")},
        {"climbGradients", tl("Segment: second (after takeoff), enroute or approach. Without wind.")},
        {"runwayConditions", tl("Phase: takeoff or landing. The condition is a name of your choice; for landing, Wet is the wet runway.")},
        {"runwaySlopes", tl("Phase: takeoff or landing. Slope in percent, negative = downhill.")},
    };
    return hints.value(section);
}

QString cellText(const QJsonValue& v) {
    if (v.isBool()) return v.toBool() ? "yes" : "no";
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 12);
    return v.toString();
}

QJsonValue cellValue(const QString& text, AircraftFileCell kind) {
    const QString clean = text.simplified();
    if (clean.isEmpty()) return QJsonValue(QJsonValue::Null);
    if (kind == AircraftFileCell::Text) return clean;
    const QString lower = clean.toLower();
    if (kind == AircraftFileCell::Flag) {
        if (QStringList{"yes", "true", "on", "1", "x"}.contains(lower)) return true;
        if (QStringList{"no", "false", "off", "0"}.contains(lower)) return false;
        return clean;
    }
    if (QStringList{"-", "--", "---", "n/a", "null"}.contains(lower)) return QJsonValue(QJsonValue::Null);
    QString number = clean;
    number.replace(QChar(0x2212), '-'); // the minus of a printed table
    number.remove(' ');
    static const QRegularExpression thousands("^-?\\d{1,3}(,\\d{3})+(\\.\\d+)?$");
    if (thousands.match(number).hasMatch()) number.remove(',');
    else if (number.count(',') == 1 && !number.contains('.')) number.replace(',', '.');
    bool ok = false;
    const double value = number.toDouble(&ok);
    return ok ? QJsonValue(value) : QJsonValue(clean);
}

PastedCells readPastedCells(const QString& text, const AircraftFileTable& table) {
    PastedCells out;
    const QChar between = text.contains('\t') ? '\t' : text.contains(';') ? ';' : ',';
    for (QString line : text.split('\n')) {
        line.remove('\r');
        QStringList cells = line.split(between);
        for (QString& c : cells) {
            c = c.trimmed();
            if (c.size() >= 2 && c.startsWith('"') && c.endsWith('"')) c = c.mid(1, c.size() - 2).trimmed();
        }
        if (std::any_of(cells.cbegin(), cells.cend(), [](const QString& c) { return !c.isEmpty(); })) out.rows << cells;
    }
    if (out.rows.isEmpty()) {
        out.problem = tl("The clipboard has no rows.");
        return out;
    }

    // A first row that names a column names all of them
    QStringList names, unknown;
    bool named = false;
    for (const QString& cell : out.rows.first()) {
        const auto same = [&cell](const AircraftFileColumn& c) { return c.name.compare(cell, Qt::CaseInsensitive) == 0; };
        const auto found = std::find_if(table.columns.cbegin(), table.columns.cend(), same);
        named = named || found != table.columns.cend();
        names << (found != table.columns.cend() ? found->name : QString());
        if (found == table.columns.cend() && !cell.isEmpty()) unknown << cell;
    }
    if (named) {
        if (!unknown.isEmpty()) out.problem = tl("Unknown column: ") + unknown.join(", ") + ".";
        out.columns = names;
        out.rows.removeFirst();
        if (out.problem.isEmpty() && out.rows.isEmpty()) out.problem = tl("There are no rows below the names of the columns.");
    }
    return out;
}

namespace {
QByteArray compact(const QJsonValue& v) {
    const QByteArray list = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return list.mid(1, list.size() - 2);
}

QByteArray quoted(const QString& name) { return compact(QJsonValue(name)); }

// The names of the section in the order of the editor, then those that it does not know
QStringList namesInOrder(const QJsonObject& object, const QString& section) {
    QStringList names;
    for (const AircraftFileValue& v : aircraftFileValues()) {
        if (v.section == section && object.contains(v.name)) names << v.name;
    }
    for (const QString& key : object.keys()) {
        if (!names.contains(key)) names << key;
    }
    return names;
}
} // namespace

QByteArray aircraftFileText(const QJsonObject& file) {
    QStringList order{"format", "formatVersion"};
    for (const AircraftFileValue& v : aircraftFileValues()) {
        const QString& name = v.section.isEmpty() ? v.name : v.section;
        if (!order.contains(name)) order << name;
    }
    for (const AircraftFileTable& t : aircraftFileTables()) {
        order.removeAll(t.section); // some have single values too: they stand with the tables
        order << t.section;
    }
    for (const QString& key : file.keys()) {
        if (!order.contains(key)) order << key;
    }

    QList<QByteArray> parts;
    for (const QString& name : order) {
        if (!file.contains(name)) continue;
        QByteArray part = "  " + quoted(name) + ": ";
        const QJsonObject object = file.value(name).toObject();
        if (object.isEmpty()) {
            part += compact(file.value(name));
        } else if (!object.value("rows").isArray()) {
            QList<QByteArray> values;
            for (const QString& key : namesInOrder(object, name)) values << quoted(key) + ": " + compact(object.value(key));
            part += "{ " + values.join(", ") + " }";
        } else {
            QList<QByteArray> lines;
            for (const QString& key : namesInOrder(object, name)) {
                if (key != "columns" && key != "rows") lines << "    " + quoted(key) + ": " + compact(object.value(key));
            }
            lines << "    \"columns\": " + compact(object.value("columns"));
            QList<QByteArray> rows;
            for (const QJsonValue& row : object.value("rows").toArray()) rows << "      " + compact(row);
            lines << "    \"rows\": [\n" + rows.join(",\n") + "\n    ]";
            part += "{\n" + lines.join(",\n") + "\n  }";
        }
        parts << part;
    }
    return "{\n" + parts.join(",\n") + "\n}\n";
}

} // namespace apron
