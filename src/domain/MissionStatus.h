#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace apron {

/**
 * Flight lifecycle. Stored as its display string ("In Flight") in JSON so
 * data files stay human-readable and compatible with schema v1.
 *
 *   Draft -> Scheduled -> Briefed -> Released -> In Flight -> Completed
 *     \________\___________\__________\-----------> Cancelled
 */
enum class MissionStatus {
    Draft,
    Scheduled,
    Briefed,
    Released,
    InFlight,
    Completed,
    Cancelled
};

QString statusText(MissionStatus s); // in the language of the program
QString toString(MissionStatus status);
std::optional<MissionStatus> missionStatusFromString(const QString& text);
QList<MissionStatus> allMissionStatuses();
QStringList missionStatusList();

// Transitions a dispatcher may perform from a given status.
QList<MissionStatus> allowedTransitions(MissionStatus from);
bool canTransition(MissionStatus from, MissionStatus to);
QString transitionActionLabel(MissionStatus from, MissionStatus to);

// Briefed, Released, In Flight and Completed carry a dispatch sign-off.
bool isSignedStatus(MissionStatus status);
// Anything that is not Completed or Cancelled.
bool isActiveStatus(MissionStatus status);

} // namespace apron
