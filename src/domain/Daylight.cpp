#include "Daylight.h"
#include "Geo.h"
#include "Language.h"

#include <QHash>
#include <QLocale>
#include <algorithm>
#include <cmath>

namespace apron {

namespace {

constexpr double kSunriseDeg = -0.833; // the upper edge of the sun, with the usual refraction
constexpr double kCivilTwilightDeg = -6.0;
constexpr double kSecPerDeg = 240.0;

struct Sun {
    double declination = 0.0; // radians
    double equationSec = 0.0; // the sundial against the clock
};

// The low precision formulas of the Astronomical Almanac
Sun sunAt(const QDateTime& when) {
    const double days = when.toSecsSinceEpoch() / 86400.0 - 10957.5; // since noon of 1 January 2000
    const double meanLongitude = geo::normalizeDeg(280.460 + 0.9856474 * days);
    const double anomaly = geo::toRad(geo::normalizeDeg(357.528 + 0.9856003 * days));
    const double longitude = geo::toRad(meanLongitude + 1.915 * std::sin(anomaly) + 0.020 * std::sin(2.0 * anomaly));
    const double tilt = geo::toRad(23.439 - 0.0000004 * days);
    const double ascension = geo::toDeg(std::atan2(std::cos(tilt) * std::sin(longitude), std::cos(longitude)));
    return {std::asin(std::sin(tilt) * std::sin(longitude)), geo::angleDiffDeg(meanLongitude, ascension) * kSecPerDeg};
}

// The time when the sun is highest, nearest to `when`
QDateTime noonNear(double lonDeg, const QDateTime& when) {
    const double shift = lonDeg * kSecPerDeg + sunAt(when).equationSec;
    const double day = std::round((when.toSecsSinceEpoch() + shift) / 86400.0 - 0.5);
    return QDateTime::fromSecsSinceEpoch(std::llround((day + 0.5) * 86400.0 - shift), QTimeZone::utc());
}

} // namespace

double sunHeightDeg(double latDeg, double lonDeg, const QDateTime& when) {
    const Sun sun = sunAt(when);
    const double clock = std::fmod(static_cast<double>(when.toSecsSinceEpoch()), 86400.0);
    const double hour = geo::toRad((clock + sun.equationSec - 43200.0) / kSecPerDeg + lonDeg);
    const double lat = geo::toRad(latDeg);
    return geo::toDeg(std::asin(std::clamp(std::sin(lat) * std::sin(sun.declination) + std::cos(lat) * std::cos(sun.declination) * std::cos(hour), -1.0, 1.0)));
}

bool isNight(double latDeg, double lonDeg, const QDateTime& when) {
    return when.isValid() && sunHeightDeg(latDeg, lonDeg, when) < kCivilTwilightDeg;
}

SunTimes sunTimes(double latDeg, double lonDeg, const QDateTime& when) {
    SunTimes out;
    if (!when.isValid()) return out;
    const QDateTime noon = noonNear(lonDeg, when);
    const double lat = geo::toRad(std::clamp(latDeg, -89.9, 89.9));
    const auto crossing = [&](int side) -> QDateTime {
        QDateTime at = noon;
        for (int i = 0; i < 4; ++i) { // the sun moves on a little until then
            const double declination = sunAt(at).declination;
            const double cosine = (std::sin(geo::toRad(kSunriseDeg)) - std::sin(lat) * std::sin(declination)) / (std::cos(lat) * std::cos(declination));
            if (std::abs(cosine) > 1.0) return {};
            at = noonNear(lonDeg, noon).addSecs(side * std::llround(geo::toDeg(std::acos(cosine)) * kSecPerDeg));
        }
        return at;
    };
    out.riseUtc = crossing(-1);
    out.setUtc = crossing(1);
    if (!out.riseUtc.isValid() || !out.setUtc.isValid()) {
        out.riseUtc = out.setUtc = {};
        out.upAllDay = sunHeightDeg(latDeg, lonDeg, noon) > kSunriseDeg;
    }
    return out;
}

int nightMinutes(const Airport& from, const Airport& to, const QDateTime& start, const QDateTime& end) {
    constexpr qint64 kLongestMin = 24 * 60;
    if (!start.isValid() || !end.isValid() || end <= start) return 0;
    const qint64 minutes = std::min<qint64>(kLongestMin, start.secsTo(end) / 60);
    const auto nightAt = [&](qint64 minute) {
        double lat = 0.0, lon = 0.0;
        geo::greatCirclePoint(from.latitude, from.longitude, to.latitude, to.longitude, (minute + 0.5) / minutes, lat, lon);
        return isNight(lat, lon, start.addSecs(minute * 60 + 30));
    };
    // By the minute only where it changes: the whole logbook is counted at once
    constexpr qint64 kStep = 10;
    int night = 0;
    bool before = nightAt(0);
    for (qint64 i = 0; i < minutes; i += kStep) {
        const qint64 next = std::min(i + kStep, minutes);
        const bool after = nightAt(next < minutes ? next : minutes - 1);
        if (before == after) {
            night += before ? static_cast<int>(next - i) : 0;
        } else {
            for (qint64 k = i; k < next; ++k) night += nightAt(k) ? 1 : 0;
        }
        before = after;
    }
    return night;
}

std::optional<LocalZone> localZone(const Airport& airport) {
    if (!airport.timeZone.isEmpty()) {
        const QTimeZone own(airport.timeZone.toUtf8());
        if (own.isValid()) return LocalZone{own, false};
    }
    const QString country = airport.countryCode.trimmed().toUpper();
    if (country.size() != 2) return std::nullopt;
    // Asking the system for all zones of a country is slow
    static thread_local QHash<QString, QList<QTimeZone>> known;
    auto it = known.constFind(country);
    if (it == known.constEnd()) {
        QList<QTimeZone> zones;
        if (const QLocale::Territory territory = QLocale::codeToTerritory(country); territory != QLocale::AnyTerritory) {
            for (const QByteArray& id : QTimeZone::availableTimeZoneIds(territory)) {
                if (const QTimeZone zone(id); zone.isValid()) zones << zone;
            }
        }
        it = known.insert(country, zones);
    }
    if (it->isEmpty()) return std::nullopt;
    const QDateTime winter(QDate(2026, 1, 15), QTime(12, 0), QTimeZone::utc());
    const double wanted = airport.longitude * kSecPerDeg;
    const auto offset = [&](const QTimeZone& zone) { return zone.standardTimeOffset(winter); };
    const auto best = std::min_element(it->cbegin(), it->cend(), [&](const QTimeZone& a, const QTimeZone& b) {
        return std::abs(offset(a) - wanted) < std::abs(offset(b) - wanted);
    });
    const bool several = std::any_of(it->cbegin(), it->cend(), [&](const QTimeZone& z) { return offset(z) != offset(*best); });
    return LocalZone{*best, several};
}

LocalTimes localTimes(const Airport& airport, const QDateTime& when) {
    LocalTimes out;
    if (!when.isValid()) return out;
    const auto zone = localZone(airport);
    const auto text = [&](const QDateTime& utc) { return (zone ? utc.toTimeZone(zone->zone) : utc.toUTC()).toString("HH:mm"); };
    if (zone) {
        const int offset = zone->zone.offsetFromUtc(when);
        const int minutes = std::abs(offset) / 60;
        out.time = QString("%1%2 (UTC%3%4%5)").arg(zone->guessed ? tl("ABOUT ") : "", text(when), offset < 0 ? "-" : "+").arg(minutes / 60)
                       .arg(minutes % 60 ? QString(":%1").arg(minutes % 60, 2, 10, QChar('0')) : QString());
    }
    const SunTimes sun = sunTimes(airport.latitude, airport.longitude, when);
    if (sun.riseUtc.isValid()) out.sun = tl("SUN %1-%2%3").arg(text(sun.riseUtc), text(sun.setUtc), zone ? tl(" LOCAL") : "Z");
    else out.sun = sun.upAllDay ? tl("SUN UP ALL DAY") : tl("NO SUNRISE TODAY");
    out.night = isNight(airport.latitude, airport.longitude, when);
    return out;
}

QString localTimesText(const LocalTimes& times) {
    QStringList parts;
    if (times.night) parts << tl("NIGHT");
    if (!times.time.isEmpty()) parts << times.time;
    if (!times.sun.isEmpty()) parts << times.sun;
    return parts.join(", ");
}

} // namespace apron
