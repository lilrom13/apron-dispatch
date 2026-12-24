#include "Checklist.h"
#include "RouteWeather.h"
#include "Language.h"

#include <QRegularExpression>
#include <functional>
#include <utility>
#include <vector>

namespace apron {

namespace {

QString positive(int value, const QString& unit = {}) { return value > 0 ? QString::number(value) + unit : QString(); }

struct Source {
    const Mission& mission;
    const MissionInputs& in;
    const MissionMetrics& met;
    const TakeoffResult* to() const { return met.takeoff && met.takeoff->valid && !met.takeoff->exceedsLimit ? &*met.takeoff : nullptr; }
    const LandingResult* ld() const { return met.landing && met.landing->valid && met.landing->hasFigures() ? &*met.landing : nullptr; }
    QString qnh(const Airport* airport) const {
        const StationWeather* w = airport ? mission.weather.find(airport->icao) : nullptr;
        return w && w->qnhHpa ? QString::number(qRound(*w->qnhHpa)) + " hPa" : QString();
    }
    static QString runway(const RunwayPlan& plan) { return plan.end ? plan.end->ident : QString(); }
};

QString weight(int lbs) { return lbs > 0 ? weightText(lbs) : QString(); }

const std::vector<std::pair<const char*, std::function<QString(const Source&)>>>& figures() {
    static const std::vector<std::pair<const char*, std::function<QString(const Source&)>>> all = {
        {"DEP", [](const Source& s) { return s.in.dep ? s.in.dep->icao : QString(); }},
        {"ARR", [](const Source& s) { return s.in.arr ? s.in.arr->icao : QString(); }},
        {"ALT", [](const Source& s) { return s.in.alt ? s.in.alt->icao : QString(); }},
        {"DEP RWY", [](const Source& s) { return Source::runway(s.met.depRunway); }},
        {"ARR RWY", [](const Source& s) { return Source::runway(s.met.arrRunway); }},
        {"DEP QNH", [](const Source& s) { return s.qnh(s.in.dep); }},
        {"ARR QNH", [](const Source& s) { return s.qnh(s.in.arr); }},
        {"CRUISE", [](const Source& s) { return s.met.cruiseAltitudeFt > 0 ? formatLevel(s.met.cruiseAltitudeFt) : QString(); }},
        {"FUEL", [](const Source& s) { return weight(s.met.fuel.totalRequiredLbs); }},
        {"TRIP FUEL", [](const Source& s) { return weight(s.met.fuel.tripFuelLbs); }},
        {"RESERVE", [](const Source& s) { return weight(s.met.fuel.reserveFuelLbs); }},
        {"TOW", [](const Source& s) { return s.met.wb.available ? weight(s.met.wb.takeoff.weightLbs) : QString(); }},
        {"LDW", [](const Source& s) { return s.met.wb.available ? weight(s.met.wb.landing.weightLbs) : QString(); }},
        {"ZFW", [](const Source& s) { return s.met.wb.available ? weight(s.met.wb.zeroFuel.weightLbs) : QString(); }},
        {"ANTI-ICE", [](const Source& s) { return QString(s.mission.antiIce ? tl("ON") : tl("OFF")); }},
        {"TO FLAPS", [](const Source& s) { return s.to() ? s.to()->flaps : s.mission.takeoffFlaps; }},
        {"V1", [](const Source& s) { return s.to() ? positive(s.to()->v1Kias) : QString(); }},
        {"VR", [](const Source& s) { return s.to() ? positive(s.to()->vrKias) : QString(); }},
        {"V2", [](const Source& s) { return s.to() ? positive(s.to()->v2Kias) : QString(); }},
        {"VENR", [](const Source& s) { return s.to() ? positive(s.to()->enrouteClimbKias) : QString(); }},
        {"LDG FLAPS", [](const Source& s) { return s.ld() ? s.ld()->flaps : s.mission.landingFlaps; }},
        {"VAPP", [](const Source& s) { return s.ld() ? positive(s.ld()->vappKias) : QString(); }},
        {"VREF", [](const Source& s) { return s.ld() ? positive(s.ld()->vrefKias) : QString(); }},
    };
    return all;
}

} // namespace

QList<Checklist> parseChecklists(const QString& text) {
    static const QRegularExpression separator(R"(\s*(?:\.{2,}|…+|\||\t)[\s.…]*)");
    static const QRegularExpression headingMark("^#+\\s*");
    QList<Checklist> lists;
    for (const QString& raw : text.split('\n')) {
        QString line = raw.trimmed();
        if (line.isEmpty()) continue;
        if (line.startsWith('#')) {
            lists.append(Checklist{line.remove(headingMark), {}});
            continue;
        }
        if (lists.isEmpty()) lists.append(Checklist{"Checklist", {}});
        const QRegularExpressionMatch split = separator.match(line);
        ChecklistItem item{split.hasMatch() ? line.left(split.capturedStart()) : line, split.hasMatch() ? line.mid(split.capturedEnd()) : QString()};
        if (item.text.isEmpty()) std::swap(item.text, item.answer); // "... SET" has nothing to ask
        if (!item.text.isEmpty()) lists.last().items.append(item);
    }
    lists.removeIf([](const Checklist& c) { return c.items.isEmpty(); });
    return lists;
}

QString standardChecklists() {
    if (language() == Language::French) return QStringLiteral(R"(# Avant mise en route
Briefing, météo et chargement ... VÉRIFIÉS
Frein de parking ... SERRÉ
Carburant à bord ... {FUEL}
Altimètre {DEP} ... {DEP QNH}
Plan de vol ... CHARGÉ, {CRUISE}
Portes ... FERMÉES
Beacon ... MARCHE

# Après mise en route
Paramètres moteurs ... VÉRIFIÉS
Commandes de vol ... LIBRES
Volets ... {TO FLAPS}
Trim ... RÉGLÉ DÉCOLLAGE
Antigivrage ... {ANTI-ICE}

# Avant décollage
Piste ... {DEP RWY}
V1 / VR / V2 ... {V1} / {VR} / {V2}
Briefing décollage ... FAIT
Transpondeur ... MARCHE
Phares et strobes ... MARCHE

# Après décollage
Train ... RENTRÉ
Volets ... RENTRÉS
Puissance de montée ... RÉGLÉE
Altimètres à la transition ... STANDARD

# Descente
Météo et piste ... {ARR RWY}
Données atterrissage, volets {LDG FLAPS} ... VREF {VREF}
Carburant minimum à l'atterrissage ... {RESERVE}
Altimètre {ARR} ... {ARR QNH}

# Avant atterrissage
Train ... SORTI
Volets ... {LDG FLAPS}
Vitesse d'approche ... {VAPP}
Phares ... MARCHE

# Après atterrissage
Volets ... RENTRÉS
Strobes et phares ... ARRÊT
Transpondeur ... STANDBY

# Arrêt
Frein de parking ... SERRÉ
Moteurs ... ARRÊT
Beacon ... ARRÊT
Batterie ... ARRÊT
)");
    return QStringLiteral(R"(# Before start
Briefing, weather and load ... CHECKED
Parking brake ... SET
Fuel on board ... {FUEL}
Altimeter {DEP} ... {DEP QNH}
Flight plan ... LOADED, {CRUISE}
Doors ... CLOSED
Beacon ... ON

# After start
Engine instruments ... CHECKED
Flight controls ... FREE
Flaps ... {TO FLAPS}
Trim ... SET FOR TAKEOFF
Anti-ice ... {ANTI-ICE}

# Before takeoff
Runway ... {DEP RWY}
V1 / VR / V2 ... {V1} / {VR} / {V2}
Takeoff briefing ... COMPLETE
Transponder ... ON
Landing and strobe lights ... ON

# After takeoff
Landing gear ... UP
Flaps ... UP
Climb power ... SET
Altimeters at transition ... STANDARD

# Descent
Weather and runway ... {ARR RWY}
Landing data, flaps {LDG FLAPS} ... VREF {VREF}
Least fuel at landing ... {RESERVE}
Altimeter {ARR} ... {ARR QNH}

# Before landing
Landing gear ... DOWN
Flaps ... {LDG FLAPS}
Approach speed ... {VAPP}
Landing lights ... ON

# After landing
Flaps ... UP
Strobe and landing lights ... OFF
Transponder ... STANDBY

# Shutdown
Parking brake ... SET
Engines ... OFF
Beacon ... OFF
Battery ... OFF
)");
}

QStringList checklistFigures() {
    QStringList names;
    for (const auto& [name, value] : figures()) names << QString("{%1}").arg(name);
    return names;
}

QString withMissionFigures(QString text, const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics) {
    if (!text.contains('{')) return text;
    const Source source{mission, inputs, metrics};
    for (const auto& [name, value] : figures()) {
        const QString mark = QString("{%1}").arg(name);
        if (!text.contains(mark, Qt::CaseInsensitive)) continue;
        const QString figure = value(source);
        text.replace(mark, figure.isEmpty() ? QString("--") : figure, Qt::CaseInsensitive);
    }
    return text;
}

} // namespace apron
