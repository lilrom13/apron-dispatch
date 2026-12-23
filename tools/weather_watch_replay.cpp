#include "domain/FlightTracking.h"
#include "domain/WeatherWatch.h"
#include "services/LnmPlanParser.h"
#include "services/XPlaneForecastReader.h"
#include "services/XPlaneWeatherReader.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QTextStream>
#include <QTimeZone>
#include <cmath>
#include <iostream>

using namespace apron;

namespace {

struct CsvRow {
    QDateTime utc;
    QHash<QString, QString> cols;
};

QList<CsvRow> readCsv(const QString& path) {
    QList<CsvRow> rows;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return rows;
    QTextStream in(&f);
    if (in.atEnd()) return rows;
    const QStringList header = in.readLine().split(',');
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QStringList parts = line.split(',');
        CsvRow r;
        for (int i = 0; i < header.size() && i < parts.size(); ++i) {
            r.cols.insert(header[i].trimmed(), parts[i].trimmed());
        }
        r.utc = QDateTime::fromString(r.cols.value("utc"), Qt::ISODate);
        r.utc.setTimeZone(QTimeZone::utc());
        if (r.utc.isValid()) rows.append(std::move(r));
    }
    return rows;
}

double numOr(const QHash<QString, QString>& cols, const QString& key, double def = 0.0) {
    bool ok = false;
    const double v = cols.value(key).toDouble(&ok);
    return ok && std::isfinite(v) ? v : def;
}

XPlaneAircraftState buildState(const CsvRow& ac, const CsvRow* wx) {
    XPlaneAircraftState st;
    st.valid = true;
    st.receivedAtUtc = ac.utc;
    st.latitude = numOr(ac.cols, "lat_deg");
    st.longitude = numOr(ac.cols, "lon_deg");
    st.altitudeMslFt = numOr(ac.cols, "alt_msl_m") * 3.28084;
    st.altitudeAglFt = numOr(ac.cols, "agl_m") * 3.28084;
    st.groundSpeedKts = numOr(ac.cols, "groundspeed_mps") * 1.94384;
    st.tasKts = numOr(ac.cols, "tas_mps") * 1.94384;
    st.iasKts = numOr(ac.cols, "ias_kts");
    st.headingTrueDeg = numOr(ac.cols, "heading_true_deg");
    st.trackTrueDeg = numOr(ac.cols, "track_true_deg");
    st.verticalSpeedFpm = numOr(ac.cols, "vertical_speed_fpm");
    st.fuelTotalLbs = numOr(ac.cols, "fuel_kg") * 2.20462;
    st.onGround = numOr(ac.cols, "on_ground") >= 0.5;
    st.simPaused = numOr(ac.cols, "paused") >= 0.5;
    st.simZuluSec = numOr(ac.cols, "zulu_sec", -1.0);
    st.simLocalDayOfYear = static_cast<int>(std::lround(numOr(ac.cols, "day_of_year", -1.0)));

    st.weatherSource = 1; // default real weather if weather.csv has no column
    if (wx) {
        if (wx->cols.contains("sim/weather/region/weather_source")) {
            st.weatherSource = static_cast<int>(std::lround(numOr(wx->cols, "sim/weather/region/weather_source", 1.0)));
        }
        if (wx->cols.contains("sim/weather/region/rwx_time_source")) {
            st.weatherFollowsSimTime = numOr(wx->cols, "sim/weather/region/rwx_time_source") >= 0.5;
        }
        st.ambientTempC = numOr(wx->cols, "sim/weather/aircraft/temperature_ambient_deg_c");
        st.windSpeedKts = numOr(wx->cols, "sim/weather/aircraft/wind_now_speed_msc") * 1.94384;
        st.windDirTrueDeg = numOr(wx->cols, "sim/weather/aircraft/wind_now_direction_degt");
    }
    return st;
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("weather_watch_replay");

    QCommandLineParser parser;
    parser.setApplicationDescription("Replay a record-weather.py folder through Apron Dispatch WeatherWatch.");
    parser.addHelpOption();
    parser.addPositionalArgument("folder", "Recording folder created by scripts/record-weather.py");
    QCommandLineOption optPlan("lnmpln", "Little Navmap .lnmpln route file", "path");
    QCommandLineOption optCruise("cruise", "Cruise altitude in feet (default 35000)", "ft", "35000");
    QCommandLineOption optStep("step", "Evaluation step in seconds (default 60)", "sec", "60");
    QCommandLineOption optNoMove("no-movement", "Disable weather movement (V = 0, pure time blend)");
    parser.addOption(optPlan);
    parser.addOption(optCruise);
    parser.addOption(optStep);
    parser.addOption(optNoMove);
    parser.process(app);

    const QStringList args = parser.positionalArguments();
    if (args.isEmpty()) {
        std::cerr << "Usage: weather_watch_replay <recording-folder> [--lnmpln route.lnmpln] [--cruise 35000] [--no-movement]\n";
        return 1;
    }

    const QString recDir = args.first();
    const QList<CsvRow> aircraftRows = readCsv(recDir + "/aircraft.csv");
    if (aircraftRows.isEmpty()) {
        std::cerr << "Could not read any rows from " << (recDir + "/aircraft.csv").toStdString() << "\n";
        return 1;
    }
    const QList<CsvRow> weatherRows = readCsv(recDir + "/weather.csv");

    QList<RouteNode> route;
    int cruiseFt = parser.value(optCruise).toInt();
    if (cruiseFt <= 0) cruiseFt = 35000;

    if (parser.isSet(optPlan)) {
        QString err;
        const auto parsed = loadLnmPlanFile(parser.value(optPlan), &err);
        if (!parsed) {
            std::cerr << "Failed to parse .lnmpln: " << err.toStdString() << "\n";
            return 1;
        }
        if (parsed->route.cruisingAltFt > 0) cruiseFt = parsed->route.cruisingAltFt;
        for (const RouteWaypoint& wp : parsed->route.waypoints) {
            RouteNode n;
            n.ident = wp.ident;
            n.type = wp.type;
            n.latitude = wp.latitude;
            n.longitude = wp.longitude;
            route.append(n);
        }
    } else {
        RouteNode dep;
        dep.ident = "DEP";
        dep.type = "AIRPORT";
        dep.latitude = numOr(aircraftRows.first().cols, "lat_deg");
        dep.longitude = numOr(aircraftRows.first().cols, "lon_deg");
        RouteNode arr;
        arr.ident = "ARR";
        arr.type = "AIRPORT";
        arr.latitude = numOr(aircraftRows.last().cols, "lat_deg");
        arr.longitude = numOr(aircraftRows.last().cols, "lon_deg");
        route = {dep, arr};
    }

    WeatherWatchSettings settings;
    settings.useMovement = !parser.isSet(optNoMove);
    const int stepSec = std::max(10, parser.value(optStep).toInt());

    const QString wxDir = QDir(recDir + "/real-weather").exists() ? (recDir + "/real-weather") : recDir;
    XPlaneForecastReader forecastReader;

    WeatherWatchState state;
    state.missionId = "replay";
    int wxIdx = 0;
    QDateTime lastEvalUtc;
    int checks = 0;
    int alertsFired = 0;

    std::cout << "Replaying " << recDir.toStdString()
              << " (" << aircraftRows.size() << " aircraft rows, movement="
              << (settings.useMovement ? "ON" : "OFF (V=0)") << ", cruise=FL" << (cruiseFt / 100) << ")\n";

    for (const CsvRow& acRow : aircraftRows) {
        if (lastEvalUtc.isValid() && lastEvalUtc.secsTo(acRow.utc) < stepSec) continue;
        lastEvalUtc = acRow.utc;

        while (wxIdx + 1 < weatherRows.size() && weatherRows[wxIdx + 1].utc <= acRow.utc) ++wxIdx;
        const CsvRow* wxRow = weatherRows.isEmpty() ? nullptr : &weatherRows[wxIdx];

        WeatherWatchInput in;
        in.connected = true;
        in.missionActive = true;
        in.missionId = "replay";
        in.aircraft = buildState(acRow, wxRow);
        in.nowUtc = simWeatherTimeUtc(in.aircraft, acRow.utc);
        in.route = route;
        in.flightPath.cruiseFt = cruiseFt;
        in.plannedCruiseKts = 350;

        const ForecastPair pair = forecastReader.loadPair(wxDir, in.nowUtc);
        if (pair.before.isValid()) {
            const ForecastEntry entry = pair.before;
            in.forecastBefore.validUtc = entry.forecast->validUtc;
            in.forecastBefore.source = [&forecastReader, entry](WeatherLayer l, int lvl) {
                return forecastReader.loadField(entry, l, lvl);
            };
        }
        if (pair.after.isValid()) {
            const ForecastEntry entry = pair.after;
            in.forecastAfter.validUtc = entry.forecast->validUtc;
            in.forecastAfter.source = [&forecastReader, entry](WeatherLayer l, int lvl) {
                return forecastReader.loadField(entry, l, lvl);
            };
        }
        in.forecastKey = pair.before.key + "|" + pair.after.key;

        const WeatherWatchOutput out = evaluateWeatherWatch(in, state, settings);
        ++checks;

        if (out.state.status != state.status) {
            std::cout << "[" << in.nowUtc.toString(Qt::ISODate).toStdString()
                      << "] STATUS -> " << toString(out.state.status).toStdString() << "\n";
        }
        for (const WatchAlert& a : out.toSend) {
            ++alertsFired;
            std::cout << "[" << in.nowUtc.toString(Qt::ISODate).toStdString()
                      << "] " << toString(a.level).toUpper().toStdString()
                      << " (" << a.id.toStdString() << " r" << a.revision << ") "
                      << a.title.toStdString();
            if (!a.lines.isEmpty()) std::cout << " | " << a.lines.join(" ; ").toStdString();
            std::cout << " [" << a.note.toStdString() << ", conf=" << toString(a.confidence).toStdString()
                      << ", sound=" << (a.sound ? "yes" : "no") << "]\n";
        }
        for (const auto& c : out.toClear) {
            std::cout << "[" << in.nowUtc.toString(Qt::ISODate).toStdString()
                      << "] CLEAR " << c.first.toStdString() << " (" << c.second.toStdString() << ")\n";
        }
        state = out.state;
    }

    std::cout << "Done: " << checks << " checks evaluated, " << alertsFired << " alert messages emitted.\n";
    return 0;
}
