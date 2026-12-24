#include "TechnicalLog.h"
#include "Language.h"

#include <algorithm>

namespace apron {

DefectState defectState(const Defect& defect, const QDate& on) {
    if (!defect.fixedOn.isEmpty()) return DefectState::Fixed;
    const QDate until = QDate::fromString(defect.deferredTo, Qt::ISODate);
    if (!until.isValid()) return DefectState::Open;
    return on.isValid() && on > until ? DefectState::PastItsDate : DefectState::Deferred;
}

QString toString(DefectState state) {
    switch (state) {
        case DefectState::Open: return tl("NOT CLEARED");
        case DefectState::Deferred: return tl("DEFERRED");
        case DefectState::PastItsDate: return tl("PAST ITS DATE");
        case DefectState::Fixed: return tl("FIXED");
    }
    return {};
}

bool isOnTheGround(DefectState state) { return state == DefectState::Open || state == DefectState::PastItsDate; }

QString defectText(const Defect& defect, const QDate& on) {
    const DefectState state = defectState(defect, on);
    QStringList parts{defect.text};
    parts << (state == DefectState::Deferred      ? tl("DEFERRED TO ") + defect.deferredTo
              : state == DefectState::PastItsDate ? tl("WAS DEFERRED TO ") + defect.deferredTo
              : state == DefectState::Fixed       ? tl("FIXED ") + defect.fixedOn
                                                  : toString(state));
    if (state != DefectState::Fixed) {
        if (defect.maxFlightLevel > 0) parts << tl("NOT ABOVE FL%1").arg(defect.maxFlightLevel, 3, 10, QChar('0'));
        if (!defect.restriction.isEmpty()) parts << defect.restriction;
    }
    return parts.join(" | ");
}

QList<Defect> unfixedDefects(const Aircraft& aircraft) {
    QList<Defect> out;
    std::copy_if(aircraft.defects.cbegin(), aircraft.defects.cend(), std::back_inserter(out), [](const Defect& d) { return d.fixedOn.isEmpty(); });
    return out;
}

} // namespace apron
