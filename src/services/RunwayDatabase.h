#pragma once

#include "domain/Models.h"
#include "domain/NearbyAirports.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace apron {

// Public-domain runway list maintained by OurAirports (about 4 MB).
QString ourAirportsRunwaysUrl();

// Splits one CSV line (RFC 4180 quoting, "" escapes).
QStringList splitCsvLine(const QString& line, QChar separator = ',');

// Parses OurAirports runways.csv. Keeps only the given airport idents (upper case);
// an empty set keeps every airport. Returns ident -> runways.
QHash<QString, QList<Runway>> parseOurAirportsRunways(
    const QByteArray& csv,
    const QSet<QString>& idents,
    QString* error = nullptr
);

// The airports of the world with an ICAO code and a paved runway of 1,500 ft or more, from the same file. Quick enough for
// the screen thread: it takes a few fields of each line.
QList<Airfield> parseAirfields(const QByteArray& csv);

// Downloads runways.csv. A new download aborts the one in flight.
class RunwayDataClient : public QObject {
    Q_OBJECT
public:
    explicit RunwayDataClient(QObject* parent = nullptr);
    void setSource(const QUrl& url) { m_source = url; }
    void download();
    bool isBusy() const;

signals:
    void progress(qint64 received, qint64 total);
    void downloaded(const QByteArray& csv);
    void failed(const QString& error);

private:
    QNetworkAccessManager* m_nam = nullptr;
    QUrl m_source{ourAirportsRunwaysUrl()};
    QPointer<QNetworkReply> m_reply;
};

} // namespace apron
