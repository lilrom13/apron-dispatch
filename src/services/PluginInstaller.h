#pragma once

#include <QString>

namespace apron {

// Returns the version string from <xplane>/Resources/plugins/ApronDispatch/version.txt
// when the plugin for this system (win_x64, lin_x64 or mac_x64) is present, "installed" if version.txt is missing, or empty if not installed.
QString installedXPlanePluginVersion(const QString& configuredXPlaneFolder = {});

// Locates the bundled ApronDispatch plugin folder shipped alongside the executable for this system.
// With the Linux AppImage it is next to the .AppImage file.
QString findBundledXPlanePluginDir();

// Returns the version of the bundled plugin, or empty if no bundled plugin binary is present.
QString bundledXPlanePluginVersion();

// Copies the bundled plugin into <xplane>/Resources/plugins/ApronDispatch.
// Fails cleanly with a user-facing message if X-Plane currently has the plugin loaded.
bool installXPlanePlugin(const QString& configuredXPlaneFolder, QString* errorOut = nullptr);
// The same from another folder than the bundled one
bool installXPlanePluginFrom(const QString& pluginDir, const QString& configuredXPlaneFolder, QString* errorOut = nullptr);

} // namespace apron
