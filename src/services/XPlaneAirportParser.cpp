#include "XPlaneAirportParser.h"
#include "NavDataFiles.h"
#include "XPlaneWeatherReader.h"
#include "domain/Language.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

bool isSpaceByte(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Extracts whitespace-separated byte token at index (0-based), or returns empty QByteArray.
QByteArray tokenAt(const QByteArray& line, int targetIdx, qsizetype* restStart = nullptr) {
    qsizetype i = 0;
    const qsizetype n = line.size();
    int cur = 0;
    while (i < n) {
        while (i < n && isSpaceByte(line[i])) ++i;
        if (i >= n) break;
        const qsizetype start = i;
        while (i < n && !isSpaceByte(line[i])) ++i;
        if (cur == targetIdx) {
            if (restStart) {
                qsizetype r = i;
                while (r < n && (line[r] == ' ' || line[r] == '\t')) ++r;
                *restStart = r;
            }
            return line.mid(start, i - start);
        }
        ++cur;
    }
    return {};
}

void dedupeAndSortSpots(QList<ParkingSpot>& spots) {
    // Disambiguate duplicate stand names within one airport, then sort alphabetically.
    QHash<QString, int> seen;
    for (ParkingSpot& s : spots) {
        if (s.name.isEmpty()) s.name = "Ramp";
        const QString key = s.name.toUpper();
        const int count = seen.value(key, 0);
        seen.insert(key, count + 1);
        if (count > 0) s.name = QString("%1 (%2)").arg(s.name).arg(count + 1);
    }
    std::stable_sort(spots.begin(), spots.end(), [](const ParkingSpot& a, const ParkingSpot& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
}

} // namespace

namespace {
// "1054 118705 TOWER" in kHz, or in older files "54 11870 TOWER" in steps of 10 kHz
std::optional<RadioFrequency> readFrequency(const QByteArray& line) {
    static const char* const kinds[] = {"ATIS", "UNICOM", "DEL", "GND", "TWR", "APP", "DEP"};
    const bool old = line.startsWith('5');
    const int kind = line.mid(old ? 1 : 3, 1).toInt();
    bool ok = false;
    const int khz = tokenAt(line, 1).toInt(&ok) * (old ? 10 : 1);
    if (!ok || kind > 6 || khz < 108000 || khz > 137000) return std::nullopt; // the airband
    return RadioFrequency{kinds[kind], khz};
}
bool isFrequencyRow(const QByteArray& line) {
    const bool old = line.size() > 3 && line[0] == '5' && line[1] >= '0' && line[1] <= '6' && isSpaceByte(line[2]);
    return old || (line.size() > 5 && line.startsWith("105") && line[3] >= '0' && line[3] <= '6' && isSpaceByte(line[4]));
}
} // namespace

QHash<QString, XPlaneAirport> parseAptDat(QIODevice& device, const QSet<QString>& filterIcaos) {
    QHash<QString, XPlaneAirport> result;
    QSet<QString> wanted;
    for (const QString& code : filterIcaos) {
        const QString u = code.trimmed().toUpper();
        if (!u.isEmpty()) wanted.insert(u);
    }
    const bool filterAll = wanted.isEmpty();

    QString activeIcao;
    bool collecting = false;
    QByteArray line;
    line.reserve(512);

    while (!device.atEnd()) {
        line = device.readLine(4096);
        if (line.isEmpty()) continue;

        const char c0 = line[0];
        if (c0 != '1' && c0 != '5') continue; // Fast skip: headers (1, 16, 17), ramps (1300, 1301) and frequencies (105x, 5x)

        // Airport header: "1 <elev> <tower> <def> <ICAO> <name...>" (or 16 / 17)
        if ((line.size() > 2 && c0 == '1' && line[1] == ' ') ||
            (line.size() > 3 && c0 == '1' && (line[1] == '6' || line[1] == '7') && line[2] == ' ')) {
            if (collecting && !activeIcao.isEmpty() && result.contains(activeIcao)) {
                dedupeAndSortSpots(result[activeIcao].stands);
                if (!filterAll && result.size() >= wanted.size()) {
                    // All requested ICAOs found!
                    break;
                }
            }
            if (QThread::currentThread()->isInterruptionRequested()) return {}; // the program is closing
            const QString icao = QString::fromLatin1(tokenAt(line, 4)).trimmed().toUpper();
            collecting = !icao.isEmpty() && (filterAll || wanted.contains(icao)) && !result.contains(icao);
            activeIcao = collecting ? icao : QString();
            continue;
        }

        if (!collecting) continue;
        if (isFrequencyRow(line)) {
            if (const auto f = readFrequency(line)) result[activeIcao].frequencies.append(*f);
            continue;
        }

        // Row 1300: 1300 <lat> <lon> <hdg> <type> <aircraft_types> <name...>
        if (line.startsWith("1300 ")) {
            bool okLat = false, okLon = false, okHdg = false;
            const double lat = tokenAt(line, 1).toDouble(&okLat);
            const double lon = tokenAt(line, 2).toDouble(&okLon);
            const double hdg = tokenAt(line, 3).toDouble(&okHdg);
            if (!okLat || !okLon || !std::isfinite(lat) || !std::isfinite(lon) ||
                std::abs(lat) > 90.0 || std::abs(lon) > 180.0) {
                continue;
            }
            qsizetype nameStart = -1;
            const QByteArray locType = tokenAt(line, 4);
            const QByteArray acTypes = tokenAt(line, 5, &nameStart);
            QString name;
            if (nameStart >= 0 && nameStart < line.size()) {
                name = QString::fromUtf8(line.mid(nameStart)).trimmed();
            }
            if (name.isEmpty()) continue;

            ParkingSpot spot;
            spot.name = name;
            spot.latitude = lat;
            spot.longitude = lon;
            spot.headingTrueDeg = okHdg && std::isfinite(hdg) ? std::fmod(std::fmod(hdg, 360.0) + 360.0, 360.0) : 0.0;
            spot.type = QString::fromLatin1(locType).trimmed().toLower();
            spot.aircraftTypes = QString::fromLatin1(acTypes).trimmed().toLower();
            result[activeIcao].stands.append(std::move(spot));
            continue;
        }

        // Row 1301: 1301 <size_code> <operation_type> [airlines...] (applies to immediately preceding 1300)
        if (line.startsWith("1301 ") && !activeIcao.isEmpty()) {
            auto it = result.find(activeIcao);
            if (it != result.end() && !it->stands.isEmpty()) {
                const QString code = QString::fromLatin1(tokenAt(line, 1)).trimmed().toUpper();
                if (code.size() == 1 && code[0] >= 'A' && code[0] <= 'F') {
                    it->stands.last().sizeCode = code;
                }
            }
        }
    }

    if (collecting && !activeIcao.isEmpty() && result.contains(activeIcao)) {
        dedupeAndSortSpots(result[activeIcao].stands);
    }
    return result;
}

QHash<QString, QList<LandingAid>> parseLandingAids(const QByteArray& earthNav, const QSet<QString>& icaos) {
    QHash<QString, QList<LandingAid>> out;
    for (qsizetype at = 0; at < earthNav.size();) {
        qsizetype end = earthNav.indexOf('\n', at);
        if (end < 0) end = earthNav.size();
        const QByteArray line = QByteArray::fromRawData(earthNav.constData() + at, end - at).trimmed();
        at = end + 1;
        // code, latitude, longitude, elevation, frequency, range, course, ident, airport, region, runway, name
        const bool ils = line.startsWith("4 "); // 5: a localizer without a glide path
        if (!ils && !line.startsWith("5 ")) continue;
        const QString icao = QString::fromLatin1(tokenAt(line, 8));
        if (!icaos.contains(icao)) continue;
        LandingAid a;
        qsizetype nameAt = -1;
        a.runway = QString::fromLatin1(tokenAt(line, 10, &nameAt));
        a.ident = QString::fromLatin1(tokenAt(line, 7));
        a.khz = tokenAt(line, 4).toInt() * 10;
        // The magnetic course times 360, plus the true one
        const double course = tokenAt(line, 6).toDouble();
        if (a.runway.isEmpty() || a.khz < 108000 || a.khz > 118000 || !(course >= 0.0 && course < 361.0 * 360.0)) continue;
        a.courseMag = course < 360.0 ? static_cast<int>(std::lround(course)) : static_cast<int>(course / 360.0);
        const QByteArray name = nameAt >= 0 ? line.mid(nameAt) : QByteArray();
        a.category = !ils ? "LOC" : name.contains("cat-III") ? "ILS CAT III" : name.contains("cat-II") ? "ILS CAT II" : name.contains("cat-I") ? "ILS CAT I" : "ILS";
        out[icao].append(a);
    }
    return out;
}

QHash<QString, XPlaneAirport> loadXPlaneAirports(const QString& configuredXPlaneFolder, const QSet<QString>& icaos, QString* errorOut) {
    QHash<QString, XPlaneAirport> found;
    const QString xp = XPlaneWeatherReader::detectXPlaneFolder(configuredXPlaneFolder);
    if (xp.isEmpty() || !QDir(xp).exists()) {
        if (errorOut) *errorOut = tl("X-Plane folder not found. Configure it in File > Settings.");
        return found;
    }

    QSet<QString> remaining;
    for (const QString& code : icaos) {
        const QString u = code.trimmed().toUpper();
        if (!u.isEmpty()) remaining.insert(u);
    }
    if (remaining.isEmpty()) return found;

    QStringList aptDatFiles;
    // 1. Custom Scenery apt.dat files first (override Global Airports)
    const QDir customDir(xp + "/Custom Scenery");
    if (customDir.exists()) {
        const QFileInfoList subdirs = customDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo& sub : subdirs) {
            const QString candidate = sub.absoluteFilePath() + "/Earth nav data/apt.dat";
            if (QFileInfo::exists(candidate)) aptDatFiles.append(candidate);
        }
    }
    // 2. X-Plane 12 Global Airports
    const QString globalXp12 = xp + "/Global Scenery/Global Airports/Earth nav data/apt.dat";
    if (QFileInfo::exists(globalXp12)) aptDatFiles.append(globalXp12);
    // 3. Fallback default apt.dat (X-Plane 11 / legacy)
    const QString defaultApt = xp + "/Resources/default scenery/default apt dat/Earth nav data/apt.dat";
    if (QFileInfo::exists(defaultApt)) aptDatFiles.append(defaultApt);

    if (aptDatFiles.isEmpty()) {
        if (errorOut) *errorOut = tl("No X-Plane apt.dat found under ") + QDir::toNativeSeparators(xp);
        return found;
    }

    for (const QString& path : aptDatFiles) {
        if (remaining.isEmpty()) break;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const auto parsed = parseAptDat(f, remaining);
        // Scenery with stands but without frequencies, or the other way round, is completed by the next file
        for (auto it = parsed.cbegin(); it != parsed.cend(); ++it) {
            XPlaneAirport& a = found[it.key()];
            if (a.stands.isEmpty()) a.stands = it->stands;
            if (a.frequencies.isEmpty()) a.frequencies = it->frequencies;
            if (!a.stands.isEmpty() && !a.frequencies.isEmpty()) remaining.remove(it.key());
        }
    }
    if (!found.isEmpty()) {
        constexpr qint64 kLargest = 200 * 1024 * 1024;
        const auto aids = parseLandingAids(readNavDataFile(xp, "earth_nav.dat", kLargest), QSet<QString>(found.keyBegin(), found.keyEnd()));
        for (auto it = aids.cbegin(); it != aids.cend(); ++it) found[it.key()].landingAids = it.value();
    }

    return found;
}

} // namespace apron
