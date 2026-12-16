#pragma once

#include <QString>

namespace apron {

/**
 * The program's log, for problem reports: every Qt message and what is written with logLine().
 * At the start a log above 1 MB becomes "<name>.old" and a new one begins. Everything stays on this PC.
 */
bool startLogFile(const QString& path);
void logLine(const QString& text);
void stopLogFile();

} // namespace apron
