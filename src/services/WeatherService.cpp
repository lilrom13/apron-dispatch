#include "WeatherService.h"
#include "domain/AppInfo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

namespace apron {

namespace {


std::optional<double> numberOrNull(const QJsonValue& v) {
    if (v.isDouble()) return v.toDouble();
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().toDouble(&ok);
        if (ok) return d;
    }
    return std::nullopt;
}

// "6+", "10", "1 1/2", "3/4", "P6SM" -> statute miles
std::optional<double> parseVisibilitySm(const QJsonValue& v) {
    if (v.isDouble()) return v.toDouble();
    QString s = v.toString().trimmed().toUpper();
    s.remove("SM").remove('+').remove('P').remove('M').remove('<');
    if (s.isEmpty()) return std::nullopt;
    double total = 0.0;
    bool any = false;
    for (const QString& part : s.split(' ', Qt::SkipEmptyParts)) {
        if (part.contains('/')) {
            const QStringList f = part.split('/');
            bool ok1 = false, ok2 = false;
            const double n = f.value(0).toDouble(&ok1);
            const double d = f.value(1).toDouble(&ok2);
            if (ok1 && ok2 && d != 0.0) {
                total += n / d;
                any = true;
            }
        } else {
            bool ok = false;
            const double n = part.toDouble(&ok);
            if (ok) {
                total += n;
                any = true;
            }
        }
    }
    return any ? std::optional<double>(total) : std::nullopt;
}

QString utcIso(qint64 epochSecs) {
    return QDateTime::fromSecsSinceEpoch(epochSecs, QTimeZone::utc()).toString(Qt::ISODate);
}

} // namespace

QString deriveFlightCategory(std::optional<int> ceilingFt, std::optional<double> visibilitySm) {
    const int ceil = ceilingFt.value_or(99999);
    const double vis = visibilitySm.value_or(99.0);
    if (ceil < 500 || vis < 1.0) return "LIFR";
    if (ceil < 1000 || vis < 3.0) return "IFR";
    if (ceil <= 3000 || vis <= 5.0) return "MVFR";
    return visibilitySm ? "VFR" : QString(); // good weather is never assumed
}

QList<StationWeather> parseMetarJson(const QByteArray& json, QString* error) {
    QList<StationWeather> out;
    if (json.trimmed().isEmpty()) return out; // HTTP 204: no observations
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        if (error) *error = "Unexpected METAR response: " + err.errorString();
        return out;
    }

    QHash<QString, qint64> newest;
    for (const auto& v : doc.array()) {
        const QJsonObject o = v.toObject();
        StationWeather s;
        s.icao = o.value("icaoId").toString().trimmed().toUpper();
        if (s.icao.isEmpty()) continue;
        const qint64 obs = static_cast<qint64>(o.value("obsTime").toDouble(0));
        if (newest.contains(s.icao) && newest.value(s.icao) >= obs) continue;

        s.metarRaw = o.value("rawOb").toString().trimmed();
        s.observedUtc = obs > 0 ? utcIso(obs) : o.value("reportTime").toString();
        s.tempC = numberOrNull(o.value("temp"));
        s.dewpointC = numberOrNull(o.value("dewp"));
        if (auto altim = numberOrNull(o.value("altim"))) {
            // The feed reports hPa; guard against inHg (e.g. 29.92) from older formats.
            s.qnhHpa = *altim < 100.0 ? *altim * 33.8639 : *altim;
        }

        const QJsonValue wdir = o.value("wdir");
        if (wdir.isString() && wdir.toString().compare("VRB", Qt::CaseInsensitive) == 0) {
            s.windVariable = true;
        } else if (auto d = numberOrNull(wdir)) {
            s.windDirDegTrue = static_cast<int>(std::lround(*d)) % 360;
        }
        s.windSpeedKts = static_cast<int>(std::lround(numberOrNull(o.value("wspd")).value_or(0.0)));
        if (auto g = numberOrNull(o.value("wgst")); g.has_value() && *g > 0) {
            s.windGustKts = static_cast<int>(std::lround(*g));
        }

        const QJsonValue vis = o.value("visib");
        s.visibility = vis.isDouble() ? QString::number(vis.toDouble()) : vis.toString();
        for (const auto& cv : o.value("clouds").toArray()) {
            const QJsonObject c = cv.toObject();
            const QString cover = c.value("cover").toString().toUpper();
            if (cover != "BKN" && cover != "OVC" && cover != "OVX") continue;
            if (auto base = numberOrNull(c.value("base"))) {
                const int b = static_cast<int>(*base);
                if (!s.ceilingFt.has_value() || b < *s.ceilingFt) s.ceilingFt = b;
            }
        }
        if (auto vv = numberOrNull(o.value("vertVis")); vv.has_value() && *vv > 0) {
            const int b = static_cast<int>(*vv);
            if (!s.ceilingFt.has_value() || b < *s.ceilingFt) s.ceilingFt = b;
        }
        s.flightCategory = o.value("fltCat").toString().trimmed().toUpper();
        if (s.flightCategory.isEmpty()) {
            s.flightCategory = deriveFlightCategory(s.ceilingFt, parseVisibilitySm(vis));
        }

        newest.insert(s.icao, obs);
        bool replaced = false;
        for (auto& existing : out) {
            if (existing.icao == s.icao) {
                existing = s;
                replaced = true;
                break;
            }
        }
        if (!replaced) out.append(s);
    }
    return out;
}

QHash<QString, QString> parseTafJson(const QByteArray& json, QString* error) {
    QHash<QString, QString> out;
    if (json.trimmed().isEmpty()) return out;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        if (error) *error = "Unexpected TAF response: " + err.errorString();
        return out;
    }
    QHash<QString, qint64> newest;
    for (const auto& v : doc.array()) {
        const QJsonObject o = v.toObject();
        const QString icao = o.value("icaoId").toString().trimmed().toUpper();
        const QString raw = o.value("rawTAF").toString().simplified();
        if (icao.isEmpty() || raw.isEmpty()) continue;
        const qint64 issued = static_cast<qint64>(o.value("issueTime").isDouble()
                                                      ? o.value("issueTime").toDouble()
                                                      : QDateTime::fromString(o.value("issueTime").toString(), Qt::ISODate)
                                                            .toSecsSinceEpoch());
        if (newest.contains(icao) && newest.value(icao) >= issued) continue;
        newest.insert(icao, issued);
        out.insert(icao, raw);
    }
    return out;
}

WeatherBriefing buildWeatherBriefing(
    const QStringList& icaos,
    const QList<StationWeather>& metars,
    const QHash<QString, QString>& tafs,
    const QDateTime& fetchedAtUtc
) {
    WeatherBriefing b;
    b.fetchedAtUtc = fetchedAtUtc.toUTC().toString(Qt::ISODate);
    for (const QString& raw : icaos) {
        const QString icao = raw.trimmed().toUpper();
        if (icao.isEmpty() || b.find(icao)) continue;
        StationWeather s;
        s.icao = icao;
        for (const auto& m : metars) {
            if (m.icao == icao) {
                s = m;
                break;
            }
        }
        s.tafRaw = tafs.value(icao);
        b.stations.append(s);
    }
    return b;
}

QString stationsWithoutReport(const WeatherBriefing& briefing) {
    QStringList missing;
    for (const auto& s : briefing.stations) {
        if (s.metarRaw.isEmpty()) missing << s.icao;
    }
    return missing.join(", ");
}

// ---- Network client ------------------------------------------------------------------------

const QString kWeatherApiBase = "https://aviationweather.gov/api/data";

WeatherApiClient::WeatherApiClient(QObject* parent, const QString& apiBase)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)), m_apiBase(apiBase) {}

void WeatherApiClient::cancel(const QString& tag) { m_running.remove(tag); }

void WeatherApiClient::fetch(const QString& tag, const QStringList& icaos) {
    auto f = std::make_shared<Fetch>();
    f->tag = tag;
    f->icaos = icaos;
    start(f);
}

void WeatherApiClient::fetchTafs(const QString& tag, const QStringList& icaos, const QList<StationWeather>& metars,
                                 const QString& source) {
    auto f = std::make_shared<Fetch>();
    f->tag = tag;
    f->icaos = icaos;
    f->knownMetars = metars;
    f->source = source;
    f->metar.done = true;
    start(f);
}

void WeatherApiClient::start(const FetchPtr& fetch) {
    QStringList icaos;
    for (const QString& i : fetch->icaos) {
        const QString c = i.trimmed().toUpper();
        if (c.size() >= 3 && !icaos.contains(c)) icaos << c;
    }
    fetch->icaos = icaos;
    if (icaos.isEmpty()) {
        cancel(fetch->tag);
        emit weatherFailed(fetch->tag, "No aerodrome codes to fetch weather for.");
        return;
    }
    m_running[fetch->tag] = fetch;
    if (!fetch->metar.done) request(fetch, "metar", &Fetch::metar);
    request(fetch, "taf", &Fetch::taf);
}

void WeatherApiClient::request(const FetchPtr& fetch, const QString& product, Answer Fetch::*answer) {
    QUrl url(m_apiBase + "/" + product);
    QUrlQuery q;
    q.addQueryItem("ids", fetch->icaos.join(','));
    q.addQueryItem("format", "json");
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setRawHeader("Accept", "application/json");
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, fetch, reply, answer]() {
        reply->deleteLater();
        if (m_running.value(fetch->tag) != fetch) return; // cancelled, or replaced by a newer fetch
        Answer& a = (*fetch).*answer;
        a.done = true;
        if (reply->error() != QNetworkReply::NoError) a.error = reply->errorString();
        else a.body = reply->readAll();
        finishIfComplete(fetch);
    });
}

void WeatherApiClient::finishIfComplete(const FetchPtr& fetch) {
    if (!fetch->metar.done || !fetch->taf.done) return;
    m_running.remove(fetch->tag);
    if (!fetch->metar.error.isEmpty()) {
        emit weatherFailed(fetch->tag, "METAR request failed: " + fetch->metar.error);
        return;
    }
    QString parseError;
    const QList<StationWeather> metars =
        fetch->knownMetars ? *fetch->knownMetars : parseMetarJson(fetch->metar.body, &parseError);
    if (!parseError.isEmpty()) {
        emit weatherFailed(fetch->tag, parseError);
        return;
    }
    QString tafError;
    const QHash<QString, QString> tafs = fetch->taf.error.isEmpty() ? parseTafJson(fetch->taf.body, &tafError)
                                                                    : QHash<QString, QString>{};
    QStringList notes;
    if (!fetch->taf.error.isEmpty()) notes << "TAF request failed: " + fetch->taf.error;
    if (!tafError.isEmpty()) notes << tafError;

    WeatherBriefing b = buildWeatherBriefing(fetch->icaos, metars, tafs, QDateTime::currentDateTimeUtc());
    b.source = fetch->source;
    if (const QString missing = stationsWithoutReport(b); !missing.isEmpty()) notes << "No METAR available for " + missing;
    emit weatherReady(fetch->tag, b, notes.join("; "));
}

} // namespace apron
