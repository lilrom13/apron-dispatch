#include "NavDataFiles.h"

#include <QFile>
#include <QRegularExpression>

namespace apron {

QByteArray readNavDataFile(const QString& xplaneFolder, const QString& file, qint64 maxBytes) {
    for (const char* folder : {"/Custom Data/", "/Resources/default data/"}) {
        QFile f(xplaneFolder + folder + file);
        if (f.open(QIODevice::ReadOnly)) return f.read(maxBytes);
    }
    return {};
}

QByteArray readCifp(const QString& xplaneFolder, const QString& icao) {
    static const QRegularExpression code("^[A-Z0-9]{3,5}$");
    const QString name = icao.trimmed().toUpper();
    constexpr qint64 kLargest = 20 * 1024 * 1024;
    return code.match(name).hasMatch() ? readNavDataFile(xplaneFolder, "CIFP/" + name + ".dat", kLargest) : QByteArray();
}

NavData loadNavData(const QString& xplaneFolder) {
    constexpr qint64 kLargest = 200 * 1024 * 1024;
    const QByteArray airways = readNavDataFile(xplaneFolder, "earth_awy.dat", kLargest);
    if (airways.isEmpty()) return {};
    return NavData(readNavDataFile(xplaneFolder, "earth_fix.dat", kLargest), readNavDataFile(xplaneFolder, "earth_nav.dat", kLargest), airways);
}

} // namespace apron
