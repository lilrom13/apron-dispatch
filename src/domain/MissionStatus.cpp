#include "MissionStatus.h"

namespace apron {

QString toString(MissionStatus status) {
    switch (status) {
        case MissionStatus::Draft: return "Draft";
        case MissionStatus::Scheduled: return "Scheduled";
        case MissionStatus::Briefed: return "Briefed";
        case MissionStatus::Released: return "Released";
        case MissionStatus::InFlight: return "In Flight";
        case MissionStatus::Completed: return "Completed";
        case MissionStatus::Cancelled: return "Cancelled";
    }
    return "Draft";
}

std::optional<MissionStatus> missionStatusFromString(const QString& text) {
    const QString t = text.trimmed();
    for (MissionStatus s : allMissionStatuses()) {
        if (t.compare(toString(s), Qt::CaseInsensitive) == 0) return s;
    }
    if (t.compare("InFlight", Qt::CaseInsensitive) == 0) return MissionStatus::InFlight;
    return std::nullopt;
}

QList<MissionStatus> allMissionStatuses() {
    return {MissionStatus::Draft, MissionStatus::Scheduled, MissionStatus::Briefed,
            MissionStatus::Released, MissionStatus::InFlight, MissionStatus::Completed,
            MissionStatus::Cancelled};
}

QStringList missionStatusList() {
    QStringList out;
    for (MissionStatus s : allMissionStatuses()) out << toString(s);
    return out;
}

QList<MissionStatus> allowedTransitions(MissionStatus from) {
    using S = MissionStatus;
    switch (from) {
        case S::Draft: return {S::Scheduled, S::Briefed, S::Cancelled};
        case S::Scheduled: return {S::Briefed, S::Draft, S::Cancelled};
        case S::Briefed: return {S::Released, S::Scheduled, S::Cancelled};
        case S::Released: return {S::InFlight, S::Briefed, S::Cancelled};
        case S::InFlight: return {S::Completed, S::Released};
        case S::Completed: return {};
        case S::Cancelled: return {S::Draft};
    }
    return {};
}

bool canTransition(MissionStatus from, MissionStatus to) {
    return allowedTransitions(from).contains(to);
}

QString transitionActionLabel(MissionStatus from, MissionStatus to) {
    using S = MissionStatus;
    switch (to) {
        case S::Draft: return from == S::Cancelled ? "Reinstate as Draft" : "Return to Draft";
        case S::Scheduled: return from == S::Draft ? "Schedule" : "Withdraw Briefing (back to Scheduled)";
        case S::Briefed: return from == S::Released ? "Recall Release (back to Briefed)" : "Mark Briefed";
        case S::Released: return from == S::InFlight ? "Return to Stand (back to Released)" : "Release Flight";
        case S::InFlight: return "Mark Departed (In Flight)";
        case S::Completed: return "Complete Flight (Post-Flight)...";
        case S::Cancelled: return "Cancel Mission";
    }
    return toString(to);
}

bool isSignedStatus(MissionStatus status) {
    return status == MissionStatus::Briefed || status == MissionStatus::Released ||
           status == MissionStatus::InFlight || status == MissionStatus::Completed;
}

bool isActiveStatus(MissionStatus status) {
    return status != MissionStatus::Completed && status != MissionStatus::Cancelled;
}

} // namespace apron
