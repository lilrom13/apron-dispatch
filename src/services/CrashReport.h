#pragma once

#include <QString>

namespace apron {

/**
 * A text file for every crash, in the folder of the log: what went wrong and the calls that led there, as addresses in
 * the program. scripts/read-crash.ps1 turns them into functions and lines. Nothing is sent anywhere.
 *
 * Windows only; on other systems the functions do nothing.
 */
void installCrashHandler(const QString& folder, const QString& about);

// Writes the report for an error the program noticed itself, and ends the program.
[[noreturn]] void endWithCrashReport(const QString& why);

// Call at the start, before the new log begins. Adds the last lines of the log to the report of a crash that was not
// shown yet, without the name of the user's folder, and returns its file. Empty when the last run did not crash.
QString takeCrashReport(const QString& folder, const QString& logFile);

// Crashes the program on purpose, to test all of this: "memory", "stack", "exception" or "fatal".
void crashForTest(const QString& kind);

} // namespace apron
