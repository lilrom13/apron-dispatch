#include "XPlaneWeatherReader.h"
#include "WeatherService.h"
#include "domain/Geo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

bool isIcaoToken(const QString& tok) {
    if (tok.size() != 4) return false;
    // Standard 4-char ICAO aerodrome identifier: starts with a letter, uppercase alphanumeric
    if (!tok[0].isLetter()) return false;
    for (QChar c : tok) {
        if (!c.isUpper() && !c.isDigit()) return false;
    }
    if (tok == "AUTO" || tok == "NIL" || tok == "CAVK" || tok == "NOSI" || tok == "TEMP" || tok == "BECM") {
        return false;
    }
    return true;
}

std::optional<int> parseSignedMetarInt(const QString& s) {
    if (s.isEmpty()) return std::nullopt;
    bool neg = false;
    QString digits = s;
    if (digits.startsWith('M')) {
        neg = true;
        digits = digits.mid(1);
    } else if (digits.startsWith('-')) {
        neg = true;
        digits = digits.mid(1);
    }
    bool ok = false;
    const int v = digits.toInt(&ok);
    if (!ok) return std::nullopt;
    return neg ? -v : v;
}

constexpr int kRealWeather = 1, kPluginWeather = 3; // XPlaneAircraftState::weatherSource
constexpr qint64 kMaxMetarAgeSec = 2 * 3600;
constexpr double kAroundAircraftNm = 50.0;

QString timeLabel(const QDateTime& utc) {
    return QLocale::c().toString(utc.toUTC(), "d MMM yyyy HH:mm") + "Z";
}

// "metar-2026-12-15-11.45.txt"; X-Plane 11's METAR.rwx has no time in its name
QDateTime metarFileTimeUtc(const QFileInfo& file) {
    static const QRegularExpression re("(\\d{4})-(\\d{1,2})-(\\d{1,2})-(\\d{1,2})\\.(\\d{1,2})");
    const auto m = re.match(file.fileName());
    if (!m.hasMatch()) return file.lastModified().toUTC();
    return QDateTime(QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()),
                     QTime(m.captured(4).toInt(), m.captured(5).toInt()), QTimeZone::utc());
}

// The last time it was that day and hour; clocks may differ a little
QDateTime observationTimeUtc(int day, int hour, int minute, const QDateTime& aroundUtc) {
    constexpr qint64 kClockToleranceSec = 3600;
    const QDateTime latest = aroundUtc.toUTC().addSecs(kClockToleranceSec);
    const QDate firstOfMonth(latest.date().year(), latest.date().month(), 1);
    for (const int months : {0, -1, -2}) { // the month before may be too short for day 31
        const QDate month = firstOfMonth.addMonths(months);
        const QDate date(month.year(), month.month(), day);
        if (!date.isValid()) continue;
        const QDateTime observed(date, QTime(hour, minute), QTimeZone::utc());
        if (observed <= latest) return observed;
    }
    return {};
}

// What X-Plane reports around the aircraft, as the weather of an airport
StationWeather weatherAroundAircraft(const XPlaneAircraftState& st, const QString& icao, double elevationFt, bool setting) {
    StationWeather w;
    w.icao = icao;
    // The wind near the ground, not the one at the aircraft, which may be in cruise
    double windDir = st.windDirTrueDeg;
    double windKts = st.windSpeedKts;
    if (st.lowWindsKnown) {
        int layer = 0;
        for (int i = 1; i < XPlaneAircraftState::kLowWindLayers; ++i) {
            const double altitude = st.lowWindAltitudeMslFt[i];
            if (altitude > st.lowWindAltitudeMslFt[layer] && altitude <= elevationFt) layer = i;
        }
        windDir = st.lowWindDirTrueDeg[layer];
        windKts = st.lowWindSpeedKts[layer];
    }
    w.windDirDegTrue = static_cast<int>(std::lround(windDir)) % 360;
    w.windSpeedKts = static_cast<int>(std::lround(windKts));
    if (st.seaLevelTempC) w.tempC = std::round(*st.seaLevelTempC - 1.98 * elevationFt / 1000.0);
    w.qnhHpa = st.qnhHpa;
    w.visibility = st.visibilitySm >= 10.0 ? QString("10+") : QString::number(st.visibilitySm, 'f', 1);
    for (int i = 0; i < 3; ++i) {
        if (st.cloudCoverageRatio[i] < 0.52 || st.cloudBaseMslFt[i] <= 0.0) continue;
        const double aboveGroundFt = std::max(0.0, st.cloudBaseMslFt[i] - elevationFt);
        const int ceiling = static_cast<int>(std::lround(aboveGroundFt / 100.0)) * 100;
        if (!w.ceilingFt || ceiling < *w.ceilingFt) w.ceilingFt = ceiling;
    }
    w.flightCategory = deriveFlightCategory(w.ceilingFt, st.visibilitySm);
    w.metarRaw = QString("%1 [%2] %3/%4KT VIS %5SM%6%7 Q%8")
                     .arg(icao, setting ? "X-PLANE WEATHER SETTING" : "X-PLANE AROUND AIRCRAFT")
                     .arg(*w.windDirDegTrue, 3, 10, QChar('0'))
                     .arg(w.windSpeedKts, 2, 10, QChar('0'))
                     .arg(w.visibility)
                     .arg(w.ceilingFt ? QString(" CEILING %1FT").arg(*w.ceilingFt) : QString())
                     .arg(w.tempC ? QString(" %1C").arg(static_cast<int>(*w.tempC)) : QString())
                     .arg(static_cast<int>(std::lround(st.qnhHpa)));
    return w;
}

} // namespace

StationWeather parseRawMetarLine(const QString& rawLine, const QDateTime& aroundUtc) {
    StationWeather out;
    const QString line = rawLine.trimmed();
    if (line.size() < 8) return out;
    // Skip NOAA timestamp header lines like "2026/12/15 18:00"
    if (line[0].isDigit()) return out;

    QStringList tokens = line.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty()) return out;

    int idx = 0;
    if (tokens[idx] == "METAR" || tokens[idx] == "SPECI") {
        ++idx;
    }
    if (idx >= tokens.size() || !isIcaoToken(tokens[idx])) {
        return out;
    }

    out.icao = tokens[idx];
    out.metarRaw = tokens.mid(idx).join(' ');
    ++idx;

    // Optional DDHHMMZ observation timestamp
    static const QRegularExpression kTimeRe("^(\\d{2})(\\d{2})(\\d{2})Z$");
    if (idx < tokens.size()) {
        const auto m = kTimeRe.match(tokens[idx]);
        if (m.hasMatch()) {
            const QDateTime observed = observationTimeUtc(m.captured(1).toInt(), std::min(23, m.captured(2).toInt()),
                                                          std::min(59, m.captured(3).toInt()), aroundUtc);
            if (observed.isValid()) out.observedUtc = observed.toString(Qt::ISODate);
            ++idx;
        }
    }

    static const QRegularExpression kWindRe("^(VRB|\\d{3})(\\d{2,3})(?:G(\\d{2,3}))?(KT|MPS|KMH)$");
    static const QRegularExpression kSmFracRe("^(M?)(\\d+)/(\\d+)SM$"); // M: less than
    static const QRegularExpression kSmSimpleRe("^P?(\\d+(?:\\.\\d+)?)SM$");
    static const QRegularExpression kMetersRe("^(\\d{4})(?:[NSEW]{1,2}|NDV)?$");
    static const QRegularExpression kCloudRe("^(FEW|SCT|BKN|OVC|VV)(\\d{3}|///)(?:CB|TCU)?$");
    static const QRegularExpression kTempDewRe("^(M?\\d{1,2})/(M?\\d{1,2})?$");
    static const QRegularExpression kQnhRe("^Q(\\d{3,4})$");
    static const QRegularExpression kAltimRe("^A(\\d{4})$");

    std::optional<double> visSm;
    bool inRemarks = false;

    for (int i = idx; i < tokens.size(); ++i) {
        const QString& t = tokens[i];
        if (t == "RMK" || t == "TEMPO" || t == "BECMG") {
            inRemarks = true;
            break;
        }
        if (t == "AUTO" || t == "COR" || t == "RTD") continue;

        // Wind
        if (const auto wm = kWindRe.match(t); wm.hasMatch()) {
            const QString dirStr = wm.captured(1);
            const QString unit = wm.captured(4);
            const double unitToKt = (unit == "MPS") ? 1.943844 : (unit == "KMH" ? 0.539957 : 1.0);
            if (dirStr == "VRB") {
                out.windVariable = true;
            } else {
                out.windDirDegTrue = dirStr.toInt() % 360;
            }
            out.windSpeedKts = static_cast<int>(std::lround(wm.captured(2).toInt() * unitToKt));
            if (!wm.captured(3).isEmpty()) {
                out.windGustKts = static_cast<int>(std::lround(wm.captured(3).toInt() * unitToKt));
            }
            continue;
        }

        // CAVOK
        if (t == "CAVOK") {
            visSm = 10.0;
            out.visibility = "10+";
            continue;
        }

        // Combined integer + fraction visibility, e.g. "1" followed by "1/2SM"
        if (!visSm.has_value() && i + 1 < tokens.size()) {
            bool okWhole = false;
            const int whole = t.toInt(&okWhole);
            if (okWhole && whole >= 0 && whole <= 20) {
                if (const auto fm = kSmFracRe.match(tokens[i + 1]); fm.hasMatch()) {
                    const double num = fm.captured(2).toDouble();
                    const double den = std::max(1.0, fm.captured(3).toDouble());
                    visSm = whole + num / den;
                    out.visibility = QString("%1 %2/%3").arg(whole).arg(fm.captured(2), fm.captured(3));
                    ++i;
                    continue;
                }
            }
        }

        // Fractional statute miles ("3/4SM")
        if (!visSm.has_value()) {
            if (const auto fm = kSmFracRe.match(t); fm.hasMatch()) {
                const double num = fm.captured(2).toDouble();
                const double den = std::max(1.0, fm.captured(3).toDouble());
                visSm = num / den;
                out.visibility = QString("%1%2/%3").arg(fm.captured(1).isEmpty() ? "" : "<", fm.captured(2), fm.captured(3));
                continue;
            }
            if (const auto sm = kSmSimpleRe.match(t); sm.hasMatch()) {
                visSm = sm.captured(1).toDouble();
                out.visibility = t.startsWith('P') ? (sm.captured(1) + "+") : sm.captured(1);
                continue;
            }
            if (const auto mm = kMetersRe.match(t); mm.hasMatch()) {
                const int meters = mm.captured(1).toInt();
                if (meters == 9999) {
                    visSm = 10.0;
                    out.visibility = "10+";
                } else {
                    visSm = meters / 1609.344;
                    out.visibility = QString::number(*visSm, 'f', *visSm < 3.0 ? 1 : 0);
                }
                continue;
            }
        }

        // Cloud layers
        if (const auto cm = kCloudRe.match(t); cm.hasMatch()) {
            const QString cov = cm.captured(1);
            const QString hStr = cm.captured(2);
            if ((cov == "BKN" || cov == "OVC" || cov == "VV") && hStr != "///") {
                const int baseFt = hStr.toInt() * 100;
                if (!out.ceilingFt.has_value() || baseFt < *out.ceilingFt) {
                    out.ceilingFt = baseFt;
                }
            }
            continue;
        }

        // Temperature / Dewpoint
        if (!out.tempC.has_value()) {
            if (const auto tm = kTempDewRe.match(t); tm.hasMatch()) {
                if (const auto tc = parseSignedMetarInt(tm.captured(1))) out.tempC = static_cast<double>(*tc);
                if (const auto dc = parseSignedMetarInt(tm.captured(2))) out.dewpointC = static_cast<double>(*dc);
                continue;
            }
        }

        // QNH / Altimeter
        if (const auto qm = kQnhRe.match(t); qm.hasMatch()) {
            out.qnhHpa = static_cast<double>(qm.captured(1).toInt());
            continue;
        }
        if (const auto am = kAltimRe.match(t); am.hasMatch()) {
            out.qnhHpa = (am.captured(1).toDouble() / 100.0) * 33.8638866667;
            continue;
        }
    }

    Q_UNUSED(inRemarks);
    out.flightCategory = deriveFlightCategory(out.ceilingFt, visSm);
    return out;
}

QHash<QString, StationWeather> parseXPlaneMetarFile(
    const QByteArray& content,
    const QSet<QString>& filterIcaos,
    const QDateTime& aroundUtc
) {
    QHash<QString, StationWeather> results;
    if (content.isEmpty()) return results;

    const bool hasFilter = !filterIcaos.isEmpty();
    int start = 0;
    const int n = content.size();

    while (start < n) {
        int end = content.indexOf('\n', start);
        if (end < 0) end = n;
        int len = end - start;
        if (len > 0 && content[start + len - 1] == '\r') --len;

        if (len >= 8) {
            const char c0 = content[start];
            // Fast pre-filter before constructing QString on 8,000+ line global METAR files
            if (c0 >= 'A' && c0 <= 'Z') {
                int tokStart = start;
                if (len > 6 && (std::memcmp(content.constData() + start, "METAR ", 6) == 0 ||
                                std::memcmp(content.constData() + start, "SPECI ", 6) == 0)) {
                    tokStart += 6;
                }
                if (tokStart + 4 <= start + len) {
                    const QString candidate = QString::fromLatin1(content.constData() + tokStart, 4);
                    if (!hasFilter || filterIcaos.contains(candidate)) {
                        const QString line = QString::fromUtf8(content.constData() + start, len);
                        StationWeather sw = parseRawMetarLine(line, aroundUtc);
                        if (!sw.icao.isEmpty() && (!hasFilter || filterIcaos.contains(sw.icao))) {
                            results.insert(sw.icao, std::move(sw));
                        }
                    }
                }
            }
        }
        start = end + 1;
    }

    return results;
}

QString XPlaneWeatherReader::detectXPlaneFolder(const QString& configuredFolder) {
    if (!configuredFolder.trimmed().isEmpty()) {
        const QFileInfo fi(configuredFolder.trimmed());
        if (fi.exists() && fi.isDir()) return fi.absoluteFilePath();
    }

    // 1. Official Laminar Research installer registry files (Windows, macOS, Linux)
    QStringList registryFiles;
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        registryFiles << (localAppData + "/x-plane_install_12.txt")
                      << (localAppData + "/x-plane_install_11.txt");
    }
    const QString genericData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (!genericData.isEmpty()) {
        registryFiles << (genericData + "/x-plane_install_12.txt")
                      << (genericData + "/x-plane_install_11.txt");
    }
    const QString home = QDir::homePath();
    registryFiles << (home + "/Library/Preferences/x-plane_install_12.txt")
                  << (home + "/.x-plane/x-plane_install_12.txt");

    for (const QString& regPath : registryFiles) {
        QFile f(regPath);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        const QStringList lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
        // Pick the last valid installation recorded in the file
        for (int i = lines.size() - 1; i >= 0; --i) {
            const QString candidate = lines[i].trimmed();
            if (candidate.isEmpty()) continue;
            const QDir d(candidate);
            if (d.exists() && (d.exists("Output") || d.exists("X-Plane.exe") || d.exists("X-Plane-x86_64"))) {
                return d.absolutePath();
            }
        }
    }

    // 2. Common standalone & Steam install paths
    const QStringList commonPaths = {
        "C:/X-Plane 12",
        "D:/X-Plane 12",
        "E:/X-Plane 12",
        home + "/Desktop/X-Plane 12",
        home + "/X-Plane 12",
        "C:/Program Files (x86)/Steam/steamapps/common/X-Plane 12",
        "D:/SteamLibrary/steamapps/common/X-Plane 12",
        "E:/SteamLibrary/steamapps/common/X-Plane 12",
        home + "/.steam/steam/steamapps/common/X-Plane 12",
        home + "/.local/share/Steam/steamapps/common/X-Plane 12"
    };
    for (const QString& p : commonPaths) {
        const QDir d(p);
        if (d.exists() && d.exists("Output")) return d.absolutePath();
    }

    return {};
}

QString XPlaneWeatherReader::findXPlaneMetarFile(const QString& xplaneFolder, const QDateTime& whenUtc,
                                                 QDateTime* fileTimeUtc) {
    if (xplaneFolder.trimmed().isEmpty()) return {};
    const QDir root(xplaneFolder);
    // X-Plane 12: Output/real weather/metar-YYYY-MM-DD-HH.MM.txt; X-Plane 11: METAR.rwx in its folder
    QFileInfoList files = QDir(root.filePath("Output/real weather"))
                              .entryInfoList({"*metar*.txt", "*.rwx"}, QDir::Files | QDir::Readable);
    files.append(QFileInfo(root.filePath("METAR.rwx")));

    QString best;
    QDateTime bestTime;
    const auto better = [&](const QDateTime& t) {
        if (!bestTime.isValid()) return true;
        const bool before = t <= whenUtc;
        if (before != (bestTime <= whenUtc)) return before;
        return before ? t > bestTime : t < bestTime;
    };
    for (const QFileInfo& file : files) {
        if (!file.exists() || file.size() <= 32) continue;
        const QDateTime t = metarFileTimeUtc(file);
        if (!t.isValid() || std::abs(t.secsTo(whenUtc)) > kMaxMetarAgeSec || !better(t)) continue;
        best = file.absoluteFilePath();
        bestTime = t;
    }
    if (fileTimeUtc) *fileTimeUtc = bestTime;
    return best;
}

void XPlaneWeatherReader::readFile(const QString& metarFile) {
    const QDateTime modified = QFileInfo(metarFile).lastModified();
    if (m_cachedFilePath == metarFile && m_cachedMtime == modified) return;
    QFile f(metarFile);
    if (!f.open(QIODevice::ReadOnly)) return;
    m_cachedBytes = f.readAll();
    m_cachedFilePath = metarFile;
    m_cachedMtime = modified;
}

QHash<QString, StationWeather> XPlaneWeatherReader::reportsFor(const QString& configuredXPlaneFolder, const QSet<QString>& icaos,
                                                               const QDateTime& weatherTimeUtc) {
    QDateTime reportsUtc;
    const QString file = icaos.isEmpty() ? QString() : findXPlaneMetarFile(detectXPlaneFolder(configuredXPlaneFolder), weatherTimeUtc, &reportsUtc);
    if (file.isEmpty()) return {};
    readFile(file);
    return parseXPlaneMetarFile(m_cachedBytes, icaos, reportsUtc);
}

XPlaneRouteWeatherReport XPlaneWeatherReader::resolveRouteAndVicinityWeather(
    const QString& configuredXPlaneFolder,
    const Mission* mission,
    const QList<Airport>& directoryAirports,
    const XPlaneAircraftState* aircraft,
    bool connected,
    const QDateTime& weatherTimeUtc
) {
    XPlaneRouteWeatherReport report;
    const XPlaneAircraftState* liveAircraft = aircraft && aircraft->valid ? aircraft : nullptr;
    connected = connected && liveAircraft;
    report.simulatorOwnWeather = connected && liveAircraft->weatherSource >= 0 && liveAircraft->weatherSource != kRealWeather;

    const Airport* dep = nullptr;
    const Airport* arr = nullptr;
    const Airport* alt = nullptr;
    if (mission) {
        for (const auto& a : directoryAirports) {
            if (a.id == mission->departureAirportId) dep = &a;
            if (a.id == mission->arrivalAirportId) arr = &a;
            if (!mission->alternateAirportId.isEmpty() && a.id == mission->alternateAirportId) alt = &a;
        }
    }

    const QList<RouteNode> routeNodes = buildRouteNodes(mission, dep, arr);

    struct Candidate {
        QString icao;
        QString name;
        QString role;
        double lat = 0.0;
        double lon = 0.0;
        double elevationFt = 0.0;
        double alongNm = 0.0;
        double xtkNm = 0.0;
        double distAcftNm = 0.0;
        int priority = 10;
    };

    QHash<QString, Candidate> candidates;
    auto addCandidate = [&](const QString& icao, const QString& name, const QString& role,
                            double lat, double lon, int priority, std::optional<int> elevationFt = {}) {
        const QString code = icao.trimmed().toUpper();
        if (code.isEmpty()) return;
        const CorridorMatch cm = matchPointToRouteAndAircraft(lat, lon, routeNodes, liveAircraft, 85.0, 140.0);
        Candidate c;
        c.icao = code;
        c.name = name;
        c.role = role;
        c.lat = lat;
        c.lon = lon;
        c.elevationFt = elevationFt.value_or(0);
        c.alongNm = cm.distanceAlongRouteNm;
        c.xtkNm = cm.crossTrackAbsNm;
        c.distAcftNm = cm.distanceFromAircraftNm;
        c.priority = priority;
        if (!candidates.contains(code) || priority < candidates[code].priority) {
            candidates.insert(code, c);
        }
    };

    if (dep) addCandidate(dep->icao, dep->name, "DEP", dep->latitude, dep->longitude, 1, dep->elevationFt);
    if (arr) addCandidate(arr->icao, arr->name, "ARR", arr->latitude, arr->longitude, 2, arr->elevationFt);
    if (alt) addCandidate(alt->icao, alt->name, "ALT", alt->latitude, alt->longitude, 3, alt->elevationFt);

    if (mission && mission->proposedRoute.hasRoute) {
        for (const auto& wp : mission->proposedRoute.waypoints) {
            if (wp.type.compare("AIRPORT", Qt::CaseInsensitive) == 0 && wp.ident.size() == 4) {
                addCandidate(wp.ident, wp.name, "ROUTE", wp.latitude, wp.longitude, 4);
            }
        }
    }

    // Include directory airports along the route corridor or around the live aircraft
    for (const auto& a : directoryAirports) {
        if (candidates.contains(a.icao.toUpper())) continue;
        const CorridorMatch cm = matchPointToRouteAndAircraft(
            a.latitude, a.longitude, routeNodes, liveAircraft, 85.0, 140.0);
        if (!cm.matched) continue;
        const QString role = (cm.nearAircraft && (!cm.nearRoute || cm.distanceFromAircraftNm < 50.0))
            ? QStringLiteral("NEAR ACFT")
            : QStringLiteral("CORRIDOR");
        addCandidate(a.icao, a.name, role, a.latitude, a.longitude, 5, a.elevationFt);
    }

    // X-Plane's METAR file for this moment (cached by mtime)
    const QString xpRoot = detectXPlaneFolder(configuredXPlaneFolder);
    const QString metarFile = report.simulatorOwnWeather ? QString()
                                                         : findXPlaneMetarFile(xpRoot, weatherTimeUtc, &report.reportsUtc);
    QHash<QString, StationWeather> xpMetars;

    if (!metarFile.isEmpty()) {
        report.metarFilePath = metarFile;
        report.sourceDescription = "X-Plane real weather, " + timeLabel(report.reportsUtc);

        readFile(metarFile);

        QSet<QString> wanted;
        for (auto it = candidates.cbegin(); it != candidates.cend(); ++it) {
            wanted.insert(it.key());
        }
        xpMetars = parseXPlaneMetarFile(m_cachedBytes, wanted, report.reportsUtc);
    } else if (report.simulatorOwnWeather) {
        report.sourceDescription = liveAircraft->weatherSource == kPluginWeather
            ? "X-Plane weather set by a plugin, around the aircraft only"
            : "X-Plane weather settings, real weather is off";
    } else if (xpRoot.isEmpty()) {
        report.sourceDescription = "X-Plane folder not found, set it in Live Flight > X-Plane Settings";
    } else if (connected) {
        report.sourceDescription = "X-Plane has no airport reports for " + timeLabel(weatherTimeUtc) + " yet";
    } else if (mission && !mission->weather.stations.isEmpty()) {
        report.sourceDescription = "Weather of the mission briefing";
    } else {
        report.sourceDescription = "No current weather from X-Plane";
    }

    QList<Candidate> sorted = candidates.values();
    std::sort(sorted.begin(), sorted.end(), [](const Candidate& a, const Candidate& b) {
        const auto rankRole = [](const QString& r) {
            if (r == "DEP") return 0;
            if (r == "ROUTE" || r == "CORRIDOR" || r == "NEAR ACFT") return 1;
            if (r == "ARR") return 2;
            return 3; // ALT
        };
        const int ra = rankRole(a.role);
        const int rb = rankRole(b.role);
        if (ra != rb) return ra < rb;
        if (std::abs(a.alongNm - b.alongNm) > 0.5) return a.alongNm < b.alongNm;
        return a.icao < b.icao;
    });

    for (const auto& c : sorted) {
        RouteWeatherStation rws;
        rws.icao = c.icao;
        rws.name = c.name;
        rws.role = c.role;
        rws.latitude = c.lat;
        rws.longitude = c.lon;
        rws.distanceAlongRouteNm = c.alongNm;
        rws.crossTrackNm = c.xtkNm;
        rws.distanceFromAircraftNm = c.distAcftNm;

        if (xpMetars.contains(c.icao)) {
            rws.weather = xpMetars.value(c.icao);
            rws.fromXPlaneRealWeather = true;
        } else if (mission && !connected) {
            if (const StationWeather* cached = mission->weather.find(c.icao)) {
                rws.weather = *cached;
            }
        }

        // A weather setting is the same all over the world; everything else is known around the aircraft only
        const bool everywhere = report.simulatorOwnWeather && liveAircraft->weatherSource != kPluginWeather;
        if (rws.weather.metarRaw.isEmpty() && connected && (everywhere || c.distAcftNm <= kAroundAircraftNm)) {
            rws.weather = weatherAroundAircraft(*liveAircraft, c.icao, c.elevationFt, everywhere);
            rws.fromXPlaneRealWeather = true;
        } else if (rws.weather.icao.isEmpty()) {
            rws.weather.icao = c.icao;
        }

        report.stations.append(std::move(rws));
    }

    return report;
}

} // namespace apron
