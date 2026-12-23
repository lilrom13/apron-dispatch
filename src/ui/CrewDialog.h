#pragma once

#include "domain/Scheduling.h"

#include <QDialog>

namespace apron {

// All pilots at a glance: where they are, when they are rested, hours, landings and papers
class CrewDialog : public QDialog {
    Q_OBJECT
public:
    CrewDialog(const QList<CrewStatusRow>& pilots, const CrewLimits& limits, const QDateTime& nowUtc, QWidget* parent = nullptr);
};

} // namespace apron
