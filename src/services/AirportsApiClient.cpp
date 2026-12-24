#include "AirportsApiClient.h"
#include "domain/AppInfo.h"
#include "domain/Language.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <utility>

namespace apron {

namespace {
const QString kBaseUrl = QStringLiteral("https://airportsapi.com/api");

QNetworkRequest makeJsonApiRequest(const QUrl& url) {
    QNetworkRequest req(url);
    req.setRawHeader("Accept", "application/vnd.api+json, application/json");
    req.setRawHeader("User-Agent", kUserAgent);
    req.setTransferTimeout(15000);
    return req;
}

// The answer to an older question no longer counts. A timeout is also reported as cancelled, but has to be told.
void supersede(QPointer<QNetworkReply>& reply) {
    if (QNetworkReply* old = std::exchange(reply, nullptr)) old->abort();
}

void parseIncluded(
    const QJsonObject& root,
    QHash<QString, CountryInfo>& countriesOut,
    QHash<QString, QString>& regionsOut
) {
    for (const auto& val : root.value("included").toArray()) {
        const QJsonObject obj = val.toObject();
        const QString type = obj.value("type").toString();
        const QString id = obj.value("id").toString();
        const QJsonObject attrs = obj.value("attributes").toObject();

        if (type == "countries") {
            CountryInfo c;
            c.id = id;
            c.code = attrs.value("code").toString().toUpper();
            c.name = attrs.value("name").toString();
            c.continent = attrs.value("continent").toString().toUpper();
            countriesOut.insert(id, c);
        } else if (type == "regions") {
            regionsOut.insert(id, attrs.value("name").toString());
        }
    }
}
} // namespace

AirportsApiClient::AirportsApiClient(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {}

QString AirportsApiClient::extractJsonApiError(const QByteArray& body, const QString& fallback) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        const QJsonArray errs = doc.object().value("errors").toArray();
        if (!errs.isEmpty()) {
            const QJsonObject e = errs.first().toObject();
            const QString detail = e.value("detail").toString();
            const QString title = e.value("title").toString();
            if (!detail.isEmpty()) return detail;
            if (!title.isEmpty()) return title;
        }
        const QString msg = doc.object().value("message").toString();
        if (!msg.isEmpty()) return msg;
    }
    return fallback;
}

Airport AirportsApiClient::parseAirportResource(
    const QJsonObject& resource,
    const QHash<QString, CountryInfo>& includedCountries,
    const QHash<QString, QString>& includedRegions
) {
    const QJsonObject attrs = resource.value("attributes").toObject();
    const QJsonObject rels = resource.value("relationships").toObject();

    Airport a;
    const QString icaoAttr = attrs.value("icao_code").toString().trimmed().toUpper();
    const QString codeAttr = attrs.value("code").toString().trimmed().toUpper();
    const QString gpsAttr = attrs.value("gps_code").toString().trimmed().toUpper();

    a.icao = !icaoAttr.isEmpty() ? icaoAttr : (!codeAttr.isEmpty() ? codeAttr : gpsAttr);
    a.iata = attrs.value("iata_code").toString().trimmed().toUpper();
    a.name = attrs.value("name").toString().trimmed();
    a.airportType = attrs.value("type").toString().trimmed();

    if (!attrs.value("latitude").isNull()) {
        a.latitude = attrs.value("latitude").toDouble();
    }
    if (!attrs.value("longitude").isNull()) {
        a.longitude = attrs.value("longitude").toDouble();
    }
    if (attrs.contains("elevation") && !attrs.value("elevation").isNull()) {
        a.elevationFt = static_cast<int>(std::lround(attrs.value("elevation").toDouble()));
    }

    const QString countryId = rels.value("country").toObject().value("data").toObject().value("id").toString();
    if (includedCountries.contains(countryId)) {
        const CountryInfo& c = includedCountries[countryId];
        a.country = c.name;
        a.countryCode = c.code;
        a.continent = c.continent;
    } else if (!countryId.isEmpty()) {
        a.countryCode = countryId.toUpper();
        a.country = countryId.toUpper();
    }

    const QString regionId = rels.value("region").toObject().value("data").toObject().value("id").toString();
    if (includedRegions.contains(regionId)) {
        a.regionName = includedRegions[regionId];
    }

    // AirportsAPI provides RegionResource; use region name as city fallback so missions always display a location
    a.city = !a.regionName.isEmpty() ? a.regionName : a.country;

    return a;
}

void AirportsApiClient::fetchAllCountries(const QString& continentFilter) {
    supersede(m_countriesReply);
    fetchCountriesPage(continentFilter.trimmed().toUpper(), QString{}, {});
}

void AirportsApiClient::fetchCountriesPage(
    const QString& continentFilter,
    const QString& cursor,
    QList<CountryInfo> acc
) {
    QUrl url(kBaseUrl + "/countries");
    QUrlQuery q;
    q.addQueryItem("sort", "name");
    q.addQueryItem("page[size]", "100");
    if (!continentFilter.isEmpty()) {
        q.addQueryItem("filter[continent]", continentFilter);
    }
    if (!cursor.isEmpty()) {
        q.addQueryItem("page[cursor]", cursor);
    }
    url.setQuery(q);

    QNetworkReply* reply = m_nam->get(makeJsonApiRequest(url));
    m_countriesReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, continentFilter, acc]() mutable {
        const QByteArray body = reply->readAll();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (m_countriesReply != reply) return; // superseded

        if (netErr != QNetworkReply::NoError) {
            emit countriesFailed(extractJsonApiError(body, errStr));
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit countriesFailed(tl("Invalid response from Airports API."));
            return;
        }

        const QJsonObject root = doc.object();
        for (const auto& val : root.value("data").toArray()) {
            const QJsonObject obj = val.toObject();
            const QJsonObject attrs = obj.value("attributes").toObject();
            CountryInfo c;
            c.id = obj.value("id").toString();
            c.code = attrs.value("code").toString().toUpper();
            c.name = attrs.value("name").toString();
            c.continent = attrs.value("continent").toString().toUpper();
            if (!c.code.isEmpty() && !c.name.isEmpty()) {
                acc.append(c);
            }
        }

        const QString nextCursor = root.value("meta").toObject().value("next_cursor").toString();
        if (!nextCursor.isEmpty() && acc.size() < 400) {
            fetchCountriesPage(continentFilter, nextCursor, std::move(acc));
            return;
        }

        std::sort(acc.begin(), acc.end(), [](const CountryInfo& a, const CountryInfo& b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        emit countriesLoaded(acc);
    });
}

void AirportsApiClient::searchAirports(const AirportSearchQuery& query) {
    QString path = "/airports";
    if (!query.countryCode.trimmed().isEmpty()) {
        path = "/countries/" + QUrl::toPercentEncoding(query.countryCode.trimmed().toUpper()) + "/airports";
    }

    QUrl url(kBaseUrl + path);
    QUrlQuery q;
    q.addQueryItem("include", "country,region");
    q.addQueryItem("page[size]", QString::number(std::clamp(query.pageSize, 1, 100)));
    if (!query.codeFilter.trimmed().isEmpty()) {
        q.addQueryItem("filter[code]", query.codeFilter.trimmed().toUpper());
    }
    if (!query.nameFilter.trimmed().isEmpty()) {
        q.addQueryItem("filter[name]", query.nameFilter.trimmed());
    }
    if (!query.typeFilter.trimmed().isEmpty()) {
        q.addQueryItem("filter[type]", query.typeFilter.trimmed());
    }
    if (!query.cursor.trimmed().isEmpty()) {
        q.addQueryItem("page[cursor]", query.cursor.trimmed());
    }
    url.setQuery(q);

    supersede(m_searchReply);
    QNetworkReply* reply = m_nam->get(makeJsonApiRequest(url));
    m_searchReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (m_searchReply != reply) return; // superseded

        if (netErr != QNetworkReply::NoError) {
            emit airportsFailed(extractJsonApiError(body, errStr));
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            emit airportsFailed(tl("Invalid JSON response from Airports API."));
            return;
        }

        const QJsonObject root = doc.object();
        QHash<QString, CountryInfo> countries;
        QHash<QString, QString> regions;
        parseIncluded(root, countries, regions);

        AirportSearchPage page;
        for (const auto& val : root.value("data").toArray()) {
            page.airports.append(parseAirportResource(val.toObject(), countries, regions));
        }

        const QJsonObject meta = root.value("meta").toObject();
        page.nextCursor = meta.value("next_cursor").toString();
        page.prevCursor = meta.value("prev_cursor").toString();
        emit airportsLoaded(page);
    });
}

void AirportsApiClient::lookupAirportByCode(const QString& code) {
    const QString cleaned = code.trimmed().toUpper();
    if (cleaned.isEmpty()) {
        emit airportLookupFailed(tl("Enter an ICAO or airport code first."));
        return;
    }

    QUrl url(kBaseUrl + "/airports/" + QUrl::toPercentEncoding(cleaned));
    QUrlQuery q;
    q.addQueryItem("include", "country,region");
    url.setQuery(q);

    supersede(m_lookupReply);
    QNetworkReply* reply = m_nam->get(makeJsonApiRequest(url));
    m_lookupReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, cleaned]() {
        const QByteArray body = reply->readAll();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        if (m_lookupReply != reply) return; // superseded

        if (netErr != QNetworkReply::NoError) {
            if (httpStatus == 404) {
                emit airportLookupFailed(tl("Airport code '%1' not found in AirportsAPI.").arg(cleaned));
            } else {
                emit airportLookupFailed(extractJsonApiError(body, errStr));
            }
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject() || !doc.object().value("data").isObject()) {
            emit airportLookupFailed(tl("Unexpected response format from AirportsAPI."));
            return;
        }

        const QJsonObject root = doc.object();
        QHash<QString, CountryInfo> countries;
        QHash<QString, QString> regions;
        parseIncluded(root, countries, regions);

        const Airport apt = parseAirportResource(root.value("data").toObject(), countries, regions);
        emit airportLookupSucceeded(apt);
    });
}

} // namespace apron
