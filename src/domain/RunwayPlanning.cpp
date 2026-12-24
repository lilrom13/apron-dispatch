#include "RunwayPlanning.h"
#include "Geo.h"
#include "Language.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace apron {

QString toString(RunwaySource source) {
    switch (source) {
        case RunwaySource::None: return tl("NONE", "runway");
        case RunwaySource::Planned: return tl("PLANNED", "runway");
        case RunwaySource::FlightPlan: return "ROUTE";
        case RunwaySource::BestWind: return tl("BEST WIND", "runway");
        case RunwaySource::Longest: return tl("LONGEST", "runway");
    }
    return tl("NONE", "runway");
}

QString normalizeRunwayIdent(const QString& ident) {
    QString s = ident.trimmed().toUpper();
    if (s.startsWith("RW")) s.remove(0, s.startsWith("RWY") ? 3 : 2);
    s.remove(' ');
    // Pad single-digit numbers: "9" -> "09", "9L" -> "09L"
    static const QRegularExpression single("^(\\d)([LCR]?)$");
    const auto m = single.match(s);
    if (m.hasMatch()) s = "0" + m.captured(1) + m.captured(2);
    return s;
}

QString runwayNumber(const QString& ident) {
    static const QRegularExpression number("^(0[1-9]|[12]\\d|3[0-6])[LCR]?$");
    const QString r = normalizeRunwayIdent(ident);
    return number.match(r).hasMatch() ? r : QString();
}

QStringList routeWithoutAirports(const QString& route, const QString& departureIcao, const QString& arrivalIcao) {
    QStringList parts = route.toUpper().split(' ', Qt::SkipEmptyParts);
    const auto isAirport = [](const QString& part, const QString& icao) { return part == icao || part.startsWith(icao + '/'); };
    if (!parts.isEmpty() && isAirport(parts.first(), departureIcao)) parts.removeFirst();
    if (!parts.isEmpty() && isAirport(parts.last(), arrivalIcao)) parts.removeLast();
    return parts;
}

namespace {

double headingFromIdent(const QString& ident) {
    static const QRegularExpression num("^(\\d{1,2})");
    const auto m = num.match(ident);
    if (!m.hasMatch()) return -1.0;
    const int n = m.captured(1).toInt();
    if (n < 1 || n > 36) return -1.0;
    return n * 10.0;
}

void appendEnd(QList<RunwayEnd>& out, const Runway& r, bool lowEnd) {
    RunwayEnd e;
    e.ident = normalizeRunwayIdent(lowEnd ? r.leIdent : r.heIdent);
    e.oppositeIdent = normalizeRunwayIdent(lowEnd ? r.heIdent : r.leIdent);
    if (e.ident.isEmpty()) return;
    double hdg = lowEnd ? r.leHeadingTrue : r.heHeadingTrue;
    if (hdg < 0.0) {
        // Try the opposite end's heading reversed before falling back to the ident.
        const double opp = lowEnd ? r.heHeadingTrue : r.leHeadingTrue;
        if (opp >= 0.0) {
            hdg = geo::normalizeDeg(opp + 180.0);
        } else {
            hdg = headingFromIdent(e.ident);
            e.headingEstimated = true;
        }
    }
    if (hdg < 0.0) return; // helipads ("H1") and unnumbered strips carry no direction
    e.headingTrue = hdg;
    e.lengthFt = r.lengthFt;
    e.landingDistanceFt = std::max(0, r.lengthFt - (lowEnd ? r.leDisplacedThresholdFt : r.heDisplacedThresholdFt));
    e.widthFt = r.widthFt;
    e.surface = r.surface;
    e.elevationFt = lowEnd ? r.leElevationFt : r.heElevationFt;
    out.append(e);
}

} // namespace

QList<RunwayEnd> runwayEnds(const Airport& airport) {
    QList<RunwayEnd> out;
    for (const auto& r : airport.runways) {
        if (r.closed || r.lengthFt <= 0) continue;
        appendEnd(out, r, true);
        if (!r.heIdent.trimmed().isEmpty()) appendEnd(out, r, false);
    }
    return out;
}

std::optional<RunwayEnd> findRunwayEnd(const Airport& airport, const QString& ident) {
    const QString wanted = normalizeRunwayIdent(ident);
    if (wanted.isEmpty()) return std::nullopt;
    for (const auto& e : runwayEnds(airport)) {
        if (e.ident == wanted) return e;
    }
    return std::nullopt;
}

std::optional<double> runwaySlopePercent(const Airport& airport, const RunwayEnd& end) {
    constexpr double kSteepestPercent = 8.0; // steeper is a wrong elevation, not a runway
    const auto other = findRunwayEnd(airport, end.oppositeIdent);
    if (!end.elevationFt || !other || !other->elevationFt || end.lengthFt <= 0) return std::nullopt;
    const double percent = 100.0 * (*other->elevationFt - *end.elevationFt) / end.lengthFt;
    if (std::abs(percent) > kSteepestPercent) return std::nullopt;
    return percent;
}

bool isPavedRunway(const QString& surface) {
    const QString s = surface.toUpper();
    const auto has = [&s](std::initializer_list<const char*> words) {
        return std::any_of(words.begin(), words.end(), [&s](const char* w) { return s.contains(QLatin1String(w)); });
    };
    if (has({"ASP", "CON", "BIT", "PEM", "TAR", "PAVED"})) return !s.startsWith("UNPAVED");
    return !has({"GRS", "GRASS", "TURF", "GRV", "GRAVEL", "GRE", "DIRT", "SAND", "SOIL", "CLAY", "EARTH", "LATER", "CORAL", "WATER", "SNOW", "ICE"});
}

RunwaySurface surfaceFromMetar(const QString& metarRaw) {
    static const QRegularExpression weather("^[-+]?(?:MI|BC|PR|DR|BL|SH|TS|FZ)*((?:DZ|RA|SN|SG|IC|PL|GR|GS|UP)+)$");
    static const QStringList frozen{"SN", "SG", "PL", "GR", "GS"};
    RunwaySurface s;
    for (const QString& token : metarRaw.toUpper().split(' ', Qt::SkipEmptyParts)) {
        if (token == "RMK" || token == "TEMPO" || token == "BECMG") break; // not what falls now
        const auto match = weather.match(token);
        if (!match.hasMatch()) continue;
        s.wet = true;
        if (token.contains("FZ")) s.snowOrIce = true;
        const QString kinds = match.captured(1);
        for (int i = 0; i + 1 < kinds.size(); i += 2) {
            if (frozen.contains(kinds.mid(i, 2))) s.snowOrIce = true;
        }
    }
    return s;
}

bool icingOnGround(const StationWeather& weather) {
    constexpr double kWarmestC = 10.0;
    static const QRegularExpression fog("^(?:MI|BC|PR|FZ)?FG$");
    const RunwaySurface now = surfaceFromMetar(weather.metarRaw);
    bool moisture = now.wet;
    bool freezing = now.snowOrIce;
    for (const QString& token : weather.metarRaw.toUpper().split(' ', Qt::SkipEmptyParts)) {
        if (token == "RMK" || token == "TEMPO" || token == "BECMG") break;
        if (!fog.match(token).hasMatch()) continue;
        moisture = true;
        freezing = freezing || token.startsWith("FZ");
    }
    return moisture && (weather.tempC ? *weather.tempC <= kWarmestC : freezing);
}

std::optional<int> longestRunwayFt(const Airport& airport) {
    int best = 0;
    for (const auto& r : airport.runways) {
        if (!r.closed) best = std::max(best, r.lengthFt);
    }
    if (best > 0) return best;
    return airport.longestRunwayFt;
}

WindComponents windComponents(double runwayHeadingTrue, int windDirTrue, int windSpeedKts) {
    WindComponents w;
    const double diff = geo::toRad(geo::angleDiffDeg(windDirTrue, runwayHeadingTrue));
    w.headwindKts = static_cast<int>(std::lround(windSpeedKts * std::cos(diff)));
    const double cross = windSpeedKts * std::sin(diff);
    w.crosswindKts = static_cast<int>(std::lround(std::abs(cross)));
    w.fromRight = cross > 0.0;
    return w;
}

RunwaySelection selectRunway(
    const Airport& airport,
    const QString& plannedIdent,
    const QString& flightPlanIdent,
    const StationWeather* weather,
    int preferMinLengthFt,
    bool forLanding
) {
    RunwaySelection sel;
    if (auto e = findRunwayEnd(airport, plannedIdent)) {
        sel.end = e;
        sel.source = RunwaySource::Planned;
        return sel;
    }
    if (auto e = findRunwayEnd(airport, flightPlanIdent)) {
        sel.end = e;
        sel.source = RunwaySource::FlightPlan;
        return sel;
    }

    const QList<RunwayEnd> all = runwayEnds(airport);
    if (all.isEmpty()) return sel;

    auto usable = [forLanding](const RunwayEnd& e) { return forLanding ? e.landingDistanceFt : e.lengthFt; };
    QList<RunwayEnd> ends;
    for (const auto& e : all) {
        if (usable(e) >= preferMinLengthFt) ends.append(e);
    }
    if (ends.isEmpty()) ends = all;
    if (std::any_of(ends.cbegin(), ends.cend(), [](const RunwayEnd& e) { return isPavedRunway(e.surface); })) {
        ends.removeIf([](const RunwayEnd& e) { return !isPavedRunway(e.surface); });
    }

    const bool windKnown = weather && weather->windDirDegTrue.has_value() && weather->windSpeedKts > 0;
    if (windKnown) {
        // Most headwind; ties go to the longer runway.
        int bestIdx = -1;
        int bestHead = 0;
        for (int i = 0; i < ends.size(); ++i) {
            const int head = windComponents(ends[i].headingTrue, *weather->windDirDegTrue, weather->windSpeedKts).headwindKts;
            if (bestIdx < 0 || head > bestHead || (head == bestHead && usable(ends[i]) > usable(ends[bestIdx]))) {
                bestIdx = i;
                bestHead = head;
            }
        }
        sel.end = ends[bestIdx];
        sel.source = RunwaySource::BestWind;
        return sel;
    }

    const auto longest = std::max_element(ends.begin(), ends.end(), [&](const RunwayEnd& a, const RunwayEnd& b) {
        return usable(a) < usable(b);
    });
    sel.end = *longest;
    sel.source = RunwaySource::Longest;
    return sel;
}

} // namespace apron
