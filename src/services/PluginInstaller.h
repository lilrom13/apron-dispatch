#pragma once

#include <QString>

namespace apron {

// Returns the version string from <xplane>/Resources/plugins/ApronDispatch/version.txt
// when win_x64/ApronDispatch.xpl is present, "installed" if version.txt is missing, or empty if not installed.
QString installedXPlanePluginVersion(const QString& configuredXPlaneFolder = {});

// Locates the bundled ApronDispatch plugin folder shipped alongside the executable (containing win_x64/ApronDispatch.xpl).
QString findBundledXPlanePluginDir();

// Returns the version of the bundled plugin, or empty if no bundled plugin binary is present.
QString bundledXPlanePluginVersion();

// Copies the bundled plugin into <xplane>/Resources/plugins/ApronDispatch/win_x64/ApronDispatch.xpl.
// Fails cleanly with a user-facing message if X-Plane currently has the plugin loaded.
bool installXPlanePlugin(const QString& configuredXPlaneFolder, QString* errorOut = nullptr);

} // namespace apron
