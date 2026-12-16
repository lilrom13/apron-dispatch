#pragma once

#include "domain/Models.h"
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace apron {

struct AirportSearchQuery {
    QString countryCode; // Optional ISO alpha-2 country code (uses /countries/{code}/airports)
    QString codeFilter;  // filter[code]
    QString nameFilter;  // filter[name]
    QString typeFilter;  // filter[type]
    QString cursor;      // page[cursor]
    int pageSize = 50;   // page[size]
};

struct AirportSearchPage {
    QList<Airport> airports;
    QString nextCursor;
    QString prevCursor;
};

/**
 * Asynchronous Qt6::Network client for https://airportsapi.com/api
 * Implements JSON:API parsing for AirportResource, CountryResource, and RegionResource.
 */
class AirportsApiClient : public QObject {
    Q_OBJECT
public:
    explicit AirportsApiClient(QObject* parent = nullptr);

    // Fetches all countries (auto-following cursor pagination), optionally filtered by continent (EU, NA, ...).
    void fetchAllCountries(const QString& continentFilter = {});

    // Searches airports via GET /airports or GET /countries/{code}/airports with include=country,region.
    void searchAirports(const AirportSearchQuery& query);

    // Exact lookup via GET /airports/{code}?include=country,region.
    void lookupAirportByCode(const QString& code);

signals:
    void countriesLoaded(const QList<CountryInfo>& countries);
    void countriesFailed(const QString& error);

    void airportsLoaded(const AirportSearchPage& page);
    void airportsFailed(const QString& error);

    void airportLookupSucceeded(const Airport& airport);
    void airportLookupFailed(const QString& error);

private:
    void fetchCountriesPage(const QString& continentFilter, const QString& cursor, QList<CountryInfo> acc);
    static QString extractJsonApiError(const QByteArray& body, const QString& fallback);
    static Airport parseAirportResource(
        const QJsonObject& resource,
        const QHash<QString, CountryInfo>& includedCountries,
        const QHash<QString, QString>& includedRegions
    );

    QNetworkAccessManager* m_nam = nullptr;
    // One request per kind in flight: a new request aborts the previous one so a slow,
    // stale answer can never overwrite the result the user asked for last.
    QPointer<QNetworkReply> m_countriesReply;
    QPointer<QNetworkReply> m_searchReply;
    QPointer<QNetworkReply> m_lookupReply;
};

} // namespace apron
