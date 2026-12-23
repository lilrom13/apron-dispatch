#include "SimFlight.h"
#include "Daylight.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <cmath>

namespace apron {

QByteArray simFlightJson(const SimFlight& f) {
    QJsonObject o;
    o["aircraft"] = QJsonObject{{"path", f.aircraftFile}};
    if (!f.stand.isEmpty()) o["ramp_start"] = QJsonObject{{"airport_id", f.airport}, {"ramp", f.stand}};
    else o["runway_start"] = QJsonObject{{"airport_id", f.airport}, {"runway", f.runway}};
    if (f.localTime) {
        const QTime t = f.localTime->time();
        // The first of January is day 0
        o["local_time"] = QJsonObject{{"day_of_year", f.localTime->date().dayOfYear() - 1}, {"time_in_24_hours", t.hour() + t.minute() / 60.0}};
    } else {
        o["use_system_time"] = true;
    }
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QDateTime airportClock(const Airport& airport, const QDateTime& when) {
    if (const auto zone = localZone(airport)) return when.toTimeZone(zone->zone);
    return when.toOffsetFromUtc(static_cast<int>(std::lround(airport.longitude / 15.0)) * 3600);
}

} // namespace apron
