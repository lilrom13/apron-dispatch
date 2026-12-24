#include "LnmPlanParser.h"
#include "domain/Geo.h"
#include "domain/Language.h"

#include <QFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {
QString buildIcaoRouteString(const ProposedRoute& r) {
    QStringList tokens;

    if (!r.departureIdent.isEmpty()) {
        tokens << (r.departureRunway.isEmpty()
                       ? r.departureIdent
                       : QString("%1/%2").arg(r.departureIdent, r.departureRunway));
    }
    if (!r.sid.isEmpty()) {
        tokens << r.sid;
    }

    // Collect enroute waypoints (skip first if matches departure and last if matches destination)
    int startIdx = 0;
    int endIdx = r.waypoints.size() - 1;
    if (startIdx <= endIdx &&
        r.waypoints[startIdx].ident.compare(r.departureIdent, Qt::CaseInsensitive) == 0) {
        ++startIdx;
    }
    if (endIdx >= startIdx &&
        r.waypoints[endIdx].ident.compare(r.destinationIdent, Qt::CaseInsensitive) == 0) {
        --endIdx;
    }

    QString activeAirway;
    for (int i = startIdx; i <= endIdx; ++i) {
        const auto& wp = r.waypoints[i];
        const QString awy = wp.airway.trimmed().toUpper();
        const QString nextAwy = (i + 1 <= endIdx) ? r.waypoints[i + 1].airway.trimmed().toUpper() : QString{};

        if (!awy.isEmpty()) {
            if (awy != activeAirway) {
                tokens << awy;
                activeAirway = awy;
            }
            // Only emit waypoint if airway changes next or it's the last enroute fix (standard ICAO airway compression)
            if (nextAwy != awy) {
                tokens << wp.ident;
                activeAirway.clear();
            }
        } else {
            if (!tokens.isEmpty() && tokens.last() != "DCT" && tokens.last() != r.sid &&
                !tokens.last().startsWith(r.departureIdent)) {
                tokens << "DCT";
            }
            tokens << wp.ident;
            activeAirway.clear();
        }
    }

    if (!r.star.isEmpty()) {
        tokens << r.star;
    }
    if (!r.destinationIdent.isEmpty()) {
        tokens << (r.destinationRunway.isEmpty()
                       ? r.destinationIdent
                       : QString("%1/%2").arg(r.destinationIdent, r.destinationRunway));
    }

    return tokens.join(' ');
}
} // namespace

std::optional<LnmPlanParseResult> parseLnmPlanXml(
    const QByteArray& xmlBytes,
    const QString& sourceFilePath,
    QString* errorOut
) {
    QXmlStreamReader xml(xmlBytes);

    LnmPlanParseResult res;
    res.route.hasRoute = true;
    res.route.sourceFilePath = sourceFilePath;

    bool foundFlightplan = false;
    QStringList stack;

    RouteWaypoint currentWp;
    bool inWaypoint = false;

    RouteWaypoint currentAlt;
    bool inAlternate = false;

    QString appType;
    QString appRwy;
    QString appSuffix;
    QString appName;
    QString appTrans;

    auto topIs = [&](const QString& name) {
        return !stack.isEmpty() && stack.last().compare(name, Qt::CaseInsensitive) == 0;
    };
    auto inSection = [&](const QString& name) {
        for (const auto& s : stack) {
            if (s.compare(name, Qt::CaseInsensitive) == 0) return true;
        }
        return false;
    };

    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = xml.name().toString();
            const QString tagLower = tag.toLower();

            if (tagLower == "flightplan") {
                foundFlightplan = true;
                stack.append(tag);
                continue;
            }

            if (tagLower == "waypoint" && inSection("waypoints")) {
                inWaypoint = true;
                currentWp = RouteWaypoint{};
                stack.append(tag);
                continue;
            }

            if (tagLower == "alternate" && inSection("alternates")) {
                inAlternate = true;
                currentAlt = RouteWaypoint{};
                currentAlt.type = "AIRPORT";
                stack.append(tag);
                continue;
            }

            // Handle <Pos Lon="..." Lat="..." Alt="..."/>
            if (tagLower == "pos") {
                const auto attrs = xml.attributes();
                const double lat = attrs.value("Lat").toDouble();
                const double lon = attrs.value("Lon").toDouble();
                const int altFt = static_cast<int>(std::lround(attrs.value("Alt").toDouble()));
                if (inWaypoint) {
                    currentWp.latitude = lat;
                    currentWp.longitude = lon;
                    currentWp.altitudeFt = altFt;
                } else if (inAlternate) {
                    currentAlt.latitude = lat;
                    currentAlt.longitude = lon;
                    currentAlt.altitudeFt = altFt;
                }
                stack.append(tag);
                continue;
            }

            // Leaf elements
            if (inWaypoint) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "ident") currentWp.ident = txt.toUpper();
                else if (tagLower == "name") currentWp.name = txt;
                else if (tagLower == "type") currentWp.type = txt.toUpper();
                else if (tagLower == "airway") currentWp.airway = txt.toUpper();
                continue;
            }

            if (inAlternate) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "ident" || tagLower == "icao") currentAlt.ident = txt.toUpper();
                else if (tagLower == "name") currentAlt.name = txt;
                continue;
            }

            if (topIs("header")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "flightplantype") res.route.flightRules = txt.toUpper();
                else if (tagLower == "cruisingalt" || tagLower == "cruisingaltf") {
                    const int alt = static_cast<int>(std::lround(txt.toDouble()));
                    if (alt > 0) res.route.cruisingAltFt = alt;
                }
                continue;
            }

            if (topIs("departure")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "runway" || tagLower == "start") {
                    if (tagLower == "runway") res.route.departureRunway = txt.toUpper();
                }
                continue;
            }

            if (topIs("destination")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "runway") res.route.destinationRunway = txt.toUpper();
                continue;
            }

            if (topIs("procedures")) {
                // Support both nested <SID>/<STAR>/<Approach> and flat LNM v1.2 tags (<Sid>, <SidRunway>, etc.)
                if (tagLower == "sid" || tagLower == "star" || tagLower == "approach") {
                    // Check if it has child elements or direct text by pushing onto stack;
                    // wait: readElementText would fail on nested children, so peek via stack!
                    stack.append(tag);
                    continue;
                }
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "sidrunway" && !txt.isEmpty()) res.route.departureRunway = txt.toUpper();
                else if (tagLower == "starrunway" && !txt.isEmpty()) res.route.destinationRunway = txt.toUpper();
                else if (tagLower == "approachrunway" && !txt.isEmpty()) {
                    appRwy = txt.toUpper();
                    res.route.destinationRunway = appRwy;
                } else if (tagLower == "approachtype") appType = txt.toUpper();
                else if (tagLower == "approachsuffix") appSuffix = txt.toUpper();
                else if (tagLower == "approachtrans") appTrans = txt.toUpper();
                continue;
            }

            if (topIs("sid") && inSection("procedures")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "name") res.route.sid = txt.toUpper();
                else if (tagLower == "runway" && !txt.isEmpty()) res.route.departureRunway = txt.toUpper();
                continue;
            }

            if (topIs("star") && inSection("procedures")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "name") res.route.star = txt.toUpper();
                else if (tagLower == "runway" && !txt.isEmpty()) res.route.destinationRunway = txt.toUpper();
                continue;
            }

            if (topIs("approach") && inSection("procedures")) {
                const QString txt = xml.readElementText().trimmed();
                if (tagLower == "name") appName = txt.toUpper();
                else if (tagLower == "type") appType = txt.toUpper();
                else if (tagLower == "runway") {
                    appRwy = txt.toUpper();
                    if (!appRwy.isEmpty()) res.route.destinationRunway = appRwy;
                } else if (tagLower == "suffix") appSuffix = txt.toUpper();
                else if (tagLower == "transition") appTrans = txt.toUpper();
                continue;
            }

            stack.append(tag);
        } else if (token == QXmlStreamReader::Characters && !xml.isWhitespace()) {
            const QString txt = xml.text().toString().trimmed();
            if (inSection("procedures")) {
                if (topIs("sid") && res.route.sid.isEmpty()) res.route.sid = txt.toUpper();
                else if (topIs("star") && res.route.star.isEmpty()) res.route.star = txt.toUpper();
                else if (topIs("approach") && appName.isEmpty()) appName = txt.toUpper();
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString tagLower = xml.name().toString().toLower();
            if (tagLower == "waypoint" && inWaypoint) {
                if (!currentWp.ident.isEmpty()) {
                    res.route.waypoints.append(currentWp);
                }
                inWaypoint = false;
            } else if (tagLower == "alternate" && inAlternate) {
                if (!currentAlt.ident.isEmpty() && !res.alternateAirport.has_value()) {
                    res.alternateAirport = currentAlt;
                    res.route.alternateIdent = currentAlt.ident;
                }
                inAlternate = false;
            }
            if (!stack.isEmpty()) stack.removeLast();
        }
    }

    if (xml.hasError()) {
        if (errorOut) *errorOut = tl("XML parse error: ") + xml.errorString();
        return std::nullopt;
    }
    if (!foundFlightplan || res.route.waypoints.size() < 2) {
        if (errorOut) *errorOut = tl("Not a valid Little Navmap .lnmpln flight plan (fewer than 2 waypoints).");
        return std::nullopt;
    }

    // Extract departure and destination from endpoints
    res.departureAirport = res.route.waypoints.first();
    res.destinationAirport = res.route.waypoints.last();
    res.route.departureIdent = res.departureAirport->ident;
    res.route.destinationIdent = res.destinationAirport->ident;

    // Compose approach string
    if (!appType.isEmpty() || !appName.isEmpty()) {
        QStringList parts;
        if (!appType.isEmpty()) parts << appType;
        if (!appSuffix.isEmpty()) parts << appSuffix;
        if (!appRwy.isEmpty()) parts << ("RWY " + appRwy);
        if (parts.isEmpty() && !appName.isEmpty()) parts << appName;
        if (!appTrans.isEmpty()) parts << ("via " + appTrans);
        res.route.approach = parts.join(' ');
    }

    // Sum total route distance across all waypoint legs
    double totalNm = 0.0;
    for (int i = 1; i < res.route.waypoints.size(); ++i) {
        const auto& a = res.route.waypoints[i - 1];
        const auto& b = res.route.waypoints[i];
        totalNm += geo::greatCircleNm(a.latitude, a.longitude, b.latitude, b.longitude);
    }
    res.route.routeDistanceNm = static_cast<int>(std::lround(totalNm));
    res.route.routeString = buildIcaoRouteString(res.route);

    return res;
}

std::optional<LnmPlanParseResult> loadLnmPlanFile(const QString& filePath, QString* errorOut) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = tl("Could not open flight plan file: ") + f.errorString();
        return std::nullopt;
    }
    return parseLnmPlanXml(f.readAll(), filePath, errorOut);
}

} // namespace apron
