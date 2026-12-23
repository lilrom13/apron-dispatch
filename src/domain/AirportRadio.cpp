#include "AirportRadio.h"
#include "RunwayPlanning.h"

#include <QStringList>

namespace apron {

QString frequencyText(int khz) { return QString::number(khz / 1000.0, 'f', 3); }

QString radioLine(const Airport& airport) {
    constexpr int kShown = 3; // an approach unit can have a dozen
    QStringList out;
    for (const char* kind : {"ATIS", "UNICOM", "DEL", "GND", "TWR", "APP", "DEP"}) {
        QStringList own;
        for (const RadioFrequency& f : airport.frequencies) {
            const QString text = frequencyText(f.khz);
            if (f.kind == kind && !own.contains(text)) own << text;
        }
        if (own.isEmpty()) continue;
        const qsizetype more = own.size() - kShown;
        out << QString("%1 %2%3").arg(kind, own.mid(0, kShown).join(", "), more > 0 ? QString(" (+%1)").arg(more) : QString());
    }
    return out.join(" | ");
}

const LandingAid* landingAidOf(const Airport& airport, const QString& runway) {
    const QString wanted = normalizeRunwayIdent(runway);
    if (wanted.isEmpty()) return nullptr;
    for (const LandingAid& a : airport.landingAids) if (normalizeRunwayIdent(a.runway) == wanted) return &a;
    return nullptr;
}

QList<AirportRadio> radioOf(const MissionInputs& inputs, const MissionMetrics& metrics) {
    QList<AirportRadio> out;
    const auto add = [&out](const char* role, const Airport* airport, const QString& runway) {
        if (!airport) return;
        AirportRadio r{role, airport->icao, radioLine(*airport), runway, {}};
        if (const LandingAid* aid = landingAidOf(*airport, runway)) r.landingAid = landingAidText(*aid);
        if (!r.line.isEmpty() || !r.landingAid.isEmpty()) out.append(r);
    };
    add("DEP", inputs.dep, {});
    add("ARR", inputs.arr, metrics.arrRunway.end ? metrics.arrRunway.end->ident : QString());
    if (inputs.alt) { // its runway is not planned: the first one with a landing aid
        add("ALT", inputs.alt, inputs.alt->landingAids.isEmpty() ? QString() : inputs.alt->landingAids.first().runway);
    }
    return out;
}

QString landingAidText(const LandingAid& aid) {
    return QString("%1 %2, %3, %4\u00B0").arg(aid.category, frequencyText(aid.khz), aid.ident).arg(aid.courseMag, 3, 10, QChar('0'));
}

} // namespace apron
