#include "AtcFlightPlan.h"
#include "FuelPlanner.h"
#include "RunwayPlanning.h"
#include "Language.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

constexpr int kLightLbs = 15432;   // 7 t
constexpr int kHeavyLbs = 299829;  // 136 t

QString lettersAndDigits(const QString& text) {
    static const QRegularExpression other("[^A-Z0-9]");
    return text.toUpper().remove(other);
}

// The hyphen, the slash and the brackets have a meaning in the form
QString freeText(const QString& text) {
    static const QRegularExpression accent("\\p{M}"), other("[^A-Z0-9 .,+?:']");
    return text.normalized(QString::NormalizationForm_D).remove(accent).toUpper().replace(other, " ").simplified();
}

QString clock(int minutes) { return QString("%1%2").arg(minutes / 60, 2, 10, QChar('0')).arg(minutes % 60, 2, 10, QChar('0')); }

bool isIcaoAirport(const QString& ident) {
    static const QRegularExpression four("^[A-Z]{4}$");
    return four.match(ident).hasMatch();
}

QString levelText(int feet) {
    return QString(feet >= 10000 ? "F%1" : "A%1").arg(static_cast<int>(std::lround(feet / 100.0)), 3, 10, QChar('0'));
}

} // namespace

AtcSettings usualAtcSettings(const Aircraft* ac) {
    AtcSettings s;
    s.callsign = ac ? lettersAndDigits(ac->tailNumber).left(7) : QString();
    s.equipment = "SDFGRWY/S"; // radio and ILS, ADF, GNSS, RNAV, RVSM, 8.33 kHz; transponder with altitude
    s.pbn = "B2D2O2S1";        // with GNSS: RNAV 5, RNAV 1, RNP 1 and the RNP approach
    if (!ac) return s;
    const QString own = lettersAndDigits(ac->atc.callsign).left(7);
    if (!own.isEmpty()) s.callsign = own;
    if (!ac->atc.equipment.trimmed().isEmpty()) s.equipment = ac->atc.equipment;
    if (!ac->atc.pbn.trimmed().isEmpty()) s.pbn = ac->atc.pbn;
    return s;
}

AtcFlightPlan atcFlightPlan(const Mission& mission, const MissionInputs& in, const MissionMetrics& met, const AtcSettings& given, const QString& remarks) {
    AtcFlightPlan plan;
    AtcSettings set = usualAtcSettings(in.ac);
    if (!given.callsign.trimmed().isEmpty()) set.callsign = given.callsign;
    if (!given.equipment.trimmed().isEmpty()) set.equipment = given.equipment;
    if (!given.pbn.trimmed().isEmpty()) set.pbn = given.pbn;

    plan.callsign = lettersAndDigits(set.callsign).left(7);
    if (plan.callsign.isEmpty()) plan.problems << tl("Choose an aircraft or enter a callsign.");

    const ProposedRoute& route = mission.proposedRoute;
    const bool routed = routeFitsAirports(route, in.dep, in.arr);
    const bool visual = routed && route.flightRules.compare("VFR", Qt::CaseInsensitive) == 0;
    const bool general = mission.flightType == "Owner Flight" || mission.flightType == "Ferry / Positioning";

    // Item 18 in the order of the form
    QStringList before, after;
    const QString pbn = lettersAndDigits(set.pbn).left(16);
    const QStringList equipment = set.equipment.toUpper().split('/');
    QString onBoard = lettersAndDigits(equipment.value(0)), transponder = lettersAndDigits(equipment.value(1));
    if (onBoard.isEmpty()) onBoard = "N";
    if (transponder.isEmpty()) transponder = "N";
    if (onBoard.contains('R') && !pbn.isEmpty()) before << "PBN/" + pbn;

    // An airport without an ICAO code is named in item 18
    const auto airport = [&](const Airport* a, const char* key, const QString& what, QStringList& other) {
        const QString ident = a ? lettersAndDigits(a->icao) : QString();
        if (ident.isEmpty()) {
            plan.problems << tl("The %1 is missing.").arg(what);
            return QString("ZZZZ");
        }
        if (isIcaoAirport(ident)) return ident;
        other << QString("%1/%2").arg(key, freeText(a->icao + " " + a->name));
        return QString("ZZZZ");
    };
    const QString dep = airport(in.dep, "DEP", tl("departure airport"), before);
    const QString dest = airport(in.arr, "DEST", tl("destination", "airport"), before);
    const QString altn = in.alt ? " " + airport(in.alt, "ALTN", tl("alternate"), after) : QString();

    QString type = in.ac ? lettersAndDigits(in.ac->icaoType) : QString();
    if (type.size() < 2 || type.size() > 4) {
        if (type.isEmpty()) plan.problems << tl("The aircraft has no ICAO type.");
        after.prepend("TYP/" + (in.ac && !in.ac->model.isEmpty() ? freeText(in.ac->model) : QString("UNKNOWN")));
        type = "ZZZZ";
    }
    const int mtow = met.wb.available && met.wb.takeoff.limitLbs > 0 ? met.wb.takeoff.limitLbs : met.fuel.mtowLbs;
    const QString category = in.ac ? in.ac->category : QString();
    const bool light = mtow > 0 ? mtow <= kLightLbs : category == "Very Light Jet" || category == "Turboprop";
    const QString wake = type == "A388" ? "J" : light ? "L" : mtow >= kHeavyLbs ? "H" : "M";

    const QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    if (!etd.isValid()) plan.problems << tl("The departure time is missing.");
    const QString off = etd.isValid() ? etd.toUTC().toString("HHmm") : QString("0000");

    const int tas = met.flightProfile && met.flightProfile->valid && met.flightProfile->cruiseKtas > 0 ? met.flightProfile->cruiseKtas
                    : in.ac && in.ac->cruiseSpeedKts > 0                                                ? in.ac->cruiseSpeedKts : 0;
    if (tas <= 0) plan.problems << tl("The cruise speed is not known.");
    const int feet = met.cruiseAltitudeFt;
    const QString level = feet > 0 ? levelText(feet) : visual ? QString("VFR") : QString("F000");
    if (feet <= 0 && !visual) plan.problems << tl("The cruise level is not known.");
    if (feet > 28500 && feet <= 41000 && !onBoard.contains('W')) plan.problems << tl("Above FL290 the equipment needs W (RVSM).");

    QStringList way = routed ? routeWithoutAirports(route.routeString, in.dep->icao.toUpper(), in.arr->icao.toUpper()) : QStringList();
    if (way.isEmpty()) {
        way = QStringList{"DCT"};
        if (!visual) plan.problems << tl("The mission has no route: the plan goes direct.");
    }

    if (etd.isValid()) before << "DOF/" + etd.toUTC().toString("yyMMdd");
    const QString registration = in.ac ? lettersAndDigits(in.ac->tailNumber) : QString();
    if (!registration.isEmpty()) before << "REG/" + registration;
    const QString airline = freeText(in.airlineName);
    if (!general && !airline.isEmpty()) after.insert(after.isEmpty() || !after.first().startsWith("TYP/") ? 0 : 1, "OPR/" + airline);
    if (!freeText(remarks).isEmpty()) after << "RMK/" + freeText(remarks);

    plan.persons = met.paxCount + (mission.captainName.trimmed().isEmpty() ? 0 : 1) + (mission.firstOfficerName.trimmed().isEmpty() ? 0 : 1);
    plan.persons = std::max(1, plan.persons);
    if (met.fuel.available && in.ac) {
        const double flow = typicalCruiseFuelFlowLph(*in.ac, in.tables);
        if (flow > 0) plan.enduranceMin = static_cast<int>((met.fuel.totalRequiredLbs - met.fuel.taxiFuelLbs) / flow * 60.0);
    }

    plan.text = QString("(FPL-%1-%2%3\n-%4/%5-%6/%7\n-%8%9\n").arg(plan.callsign, visual ? "V" : "I", general ? "G" : "N", type, wake, onBoard, transponder, dep, off)
                + QString("-N%1%2 %3\n").arg(tas, 4, 10, QChar('0')).arg(level, way.join(' '))
                + QString("-%1%2%3\n").arg(dest, clock(std::max(0, met.estimatedMinutes)), altn)
                + "-" + (before + after).join(' ') + ")";
    return plan;
}

QUrl vatsimPrefileUrl(const AtcFlightPlan& plan) {
    QString text = plan.text;
    text.replace('\n', ' ');
    QByteArray address = "https://my.vatsim.net/pilots/flightplan?raw=" + QUrl::toPercentEncoding(text);
    if (plan.enduranceMin > 0) address += "&fuel_time=" + clock(plan.enduranceMin).toLatin1();
    return QUrl::fromEncoded(address);
}

} // namespace apron
