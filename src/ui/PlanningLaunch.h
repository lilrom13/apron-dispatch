#pragma once

#include <QString>
#include <QUrl>

class QWidget;

namespace apron {

class DispatchController;

// Opens SimBrief's dispatch page in the browser; shows `error` instead when the address is empty.
void openInSimBrief(QWidget* parent, const QUrl& url, const QString& error);

// Starts Little Navmap with a route description (asks once where it is, and keeps it). Shows `error` when the
// route is empty. False when nothing was started.
bool openInLittleNavmap(QWidget* parent, DispatchController* controller, const QString& route, const QString& error);

// The SimBrief ID of the default captain, else asked. Empty when the pilot gives none.
QString askSimBriefPilot(QWidget* parent, DispatchController* controller);

} // namespace apron
