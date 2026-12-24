#include "PluginInstaller.h"
#include "XPlaneWeatherReader.h"
#include "domain/Language.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace apron {

namespace {

constexpr const char* kPluginRelPath = "Resources/plugins/ApronDispatch";
#if defined(Q_OS_WIN)
constexpr const char* kSystemDir = "win_x64";
#elif defined(Q_OS_MACOS)
constexpr const char* kSystemDir = "mac_x64";
#else
constexpr const char* kSystemDir = "lin_x64";
#endif
const QString kXplRelSubPath = QString(kSystemDir) + "/ApronDispatch.xpl";

QString readVersionFile(const QString& pluginDir) {
    QFile f(pluginDir + "/version.txt");
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

} // namespace

QString installedXPlanePluginVersion(const QString& configuredXPlaneFolder) {
    const QString xp = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xp.isEmpty()) return {};
    const QString pluginDir = xp + "/" + kPluginRelPath;
    if (!QFileInfo::exists(pluginDir + "/" + kXplRelSubPath)) return {};
    const QString ver = readVersionFile(pluginDir);
    return ver.isEmpty() ? tl("installed") : ver;
}

QString findBundledXPlanePluginDir() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    if (exeDir.isEmpty()) return {};
    QStringList candidates = {
        exeDir + "/Resources/plugins/ApronDispatch",
        exeDir + "/plugin/ApronDispatch",
        exeDir + "/../Resources/plugins/ApronDispatch",
        exeDir + "/../plugin/ApronDispatch",
        exeDir + "/../plugin/build/Resources/plugins/ApronDispatch",
    };
    // Inside an AppImage the program runs from a folder of its own; the runtime tells where the file is
    if (const QString appImage = qEnvironmentVariable("APPIMAGE"); !appImage.isEmpty()) {
        candidates.prepend(QFileInfo(appImage).absolutePath() + "/Resources/plugins/ApronDispatch");
    }
    for (const QString& dir : candidates) {
        if (QFileInfo::exists(dir + "/" + kXplRelSubPath)) {
            return QDir(dir).canonicalPath();
        }
    }
    return {};
}

QString bundledXPlanePluginVersion() {
    const QString dir = findBundledXPlanePluginDir();
    if (dir.isEmpty()) return {};
    const QString ver = readVersionFile(dir);
    return ver.isEmpty() ? QCoreApplication::applicationVersion() : ver;
}

bool installXPlanePlugin(const QString& configuredXPlaneFolder, QString* errorOut) {
    return installXPlanePluginFrom(findBundledXPlanePluginDir(), configuredXPlaneFolder, errorOut);
}

bool installXPlanePluginFrom(const QString& srcDir, const QString& configuredXPlaneFolder, QString* errorOut) {
    auto fail = [errorOut](const QString& msg) {
        if (errorOut) *errorOut = msg;
        return false;
    };

    const QString xp = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xp.isEmpty() || !QDir(xp).exists()) {
        return fail(tl("X-Plane folder not found. Select your X-Plane 12 folder first."));
    }

    if (srcDir.isEmpty()) {
        return fail(tl("The X-Plane plugin (%1) is not with this program. Keep the folder Resources next to it, as in the download.").arg(kXplRelSubPath));
    }
    const QString srcXpl = srcDir + "/" + kXplRelSubPath;

    const QString dstDir = xp + "/" + kPluginRelPath;
    const QString dstSystem = dstDir + "/" + kSystemDir;
    const QString dstXpl = dstDir + "/" + kXplRelSubPath;

    if (!QDir().mkpath(dstSystem)) {
        return fail(tl("Could not create plugin folder: ") + QDir::toNativeSeparators(dstSystem));
    }

    // If an older copy exists, verify it is not locked by a running X-Plane process.
    if (QFileInfo::exists(dstXpl)) {
        QFile lockProbe(dstXpl);
        if (!lockProbe.open(QIODevice::ReadWrite | QIODevice::Append)) {
            return fail(tl("Close X-Plane before replacing the plugin."));
        }
        lockProbe.close();
    }

    QFile in(srcXpl);
    if (!in.open(QIODevice::ReadOnly)) {
        return fail(tl("Could not read bundled plugin: ") + in.errorString());
    }
    const QByteArray xplBytes = in.readAll();
    in.close();
    if (xplBytes.isEmpty()) {
        return fail(tl("Bundled plugin file is empty."));
    }

    QSaveFile out(dstXpl);
    if (!out.open(QIODevice::WriteOnly) || out.write(xplBytes) != xplBytes.size() || !out.commit()) {
        return fail(tl("Close X-Plane before replacing the plugin (") + out.errorString() + ").");
    }

    // Write version.txt so Settings can show the installed version and compare against bundled updates.
    QString ver = readVersionFile(srcDir);
    if (ver.isEmpty()) ver = QCoreApplication::applicationVersion();
    if (ver.isEmpty()) ver = QStringLiteral("0.1.0");
    QSaveFile verOut(dstDir + "/version.txt");
    if (verOut.open(QIODevice::WriteOnly | QIODevice::Text)) {
        verOut.write(ver.toUtf8() + "\n");
        verOut.commit();
    }
    return true;
}

} // namespace apron
