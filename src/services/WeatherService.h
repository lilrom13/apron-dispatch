#pragma once

#include "domain/Models.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

class QNetworkAccessManager;

namespace apron {

// ---- Pure parsers for https://aviationweather.gov/api/data (format=json) -----------------

// One entry per station (newest observation when several are returned).
QList<StationWeather> parseMetarJson(const QByteArray& json, QString* error = nullptr);
// ICAO (upper case) -> raw TAF text.
QHash<QString, QString> parseTafJson(const QByteArray& json, QString* error = nullptr);
// One station per requested ICAO, in request order; stations without data keep empty fields.
WeatherBriefing buildWeatherBriefing(
    const QStringList& icaos,
    const QList<StationWeather>& metars,
    const QHash<QString, QString>& tafs,
    const QDateTime& fetchedAtUtc
);
// "LFPB, EGLF": the stations of a briefing that have no METAR.
QString stationsWithoutReport(const WeatherBriefing& briefing);
// "VFR" / "MVFR" / "IFR" / "LIFR" from ceiling and visibility (statute miles) when the feed has none.
QString deriveFlightCategory(std::optional<int> ceilingFt, std::optional<double> visibilitySm);

extern const QString kWeatherApiBase;

/**
 * Fetches METAR + TAF for a set of aerodromes. The tag (a mission ID) is returned with the result.
 * Fetches with different tags run side by side; a new one for the same tag replaces the one in flight.
 */
class WeatherApiClient : public QObject {
    Q_OBJECT
public:
    explicit WeatherApiClient(QObject* parent = nullptr, const QString& apiBase = kWeatherApiBase);
    void fetch(const QString& tag, const QStringList& icaos);
    // For METARs that are already there, from X-Plane: asks for the TAFs only.
    void fetchTafs(const QString& tag, const QStringList& icaos, const QList<StationWeather>& metars, const QString& source);
    void cancel(const QString& tag);

signals:
    void weatherReady(const QString& tag, const WeatherBriefing& briefing, const QString& note);
    void weatherFailed(const QString& tag, const QString& error);

private:
    struct Answer {
        bool done = false;
        QByteArray body;
        QString error;
    };
    struct Fetch {
        QString tag;
        QStringList icaos;
        std::optional<QList<StationWeather>> knownMetars;
        QString source;
        Answer metar;
        Answer taf;
    };
    using FetchPtr = std::shared_ptr<Fetch>;

    void start(const FetchPtr& fetch);
    void request(const FetchPtr& fetch, const QString& product, Answer Fetch::*answer);
    void finishIfComplete(const FetchPtr& fetch);

    QNetworkAccessManager* m_nam = nullptr;
    QString m_apiBase;
    QHash<QString, FetchPtr> m_running; // by tag
};

} // namespace apron
