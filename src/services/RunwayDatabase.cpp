#include "RunwayDatabase.h"
#include "domain/AppInfo.h"
#include "domain/Geo.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <cmath>
#include <utility>

namespace apron {

QString ourAirportsRunwaysUrl() {
    return "https://davidmegginson.github.io/ourairports-data/runways.csv";
}

QStringList splitCsvLine(const QString& line, QChar separator) {
    QStringList out;
    QString field;
    bool inQuotes = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line.at(i + 1) == '"') {
                    field += '"';
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field += c;
            }
        } else if (c == '"') {
            inQuotes = true;
        } else if (c == separator) {
            out << field;
            field.clear();
        } else {
            field += c;
        }
    }
    out << field;
    return out;
}

namespace {

std::optional<int> toOptInt(const QString& s) {
    bool ok = false;
    const double d = s.trimmed().toDouble(&ok);
    if (!ok) return std::nullopt;
    return static_cast<int>(std::lround(d));
}

double toHeading(const QString& s) {
    bool ok = false;
    const double d = s.trimmed().toDouble(&ok);
    return ok ? geo::normalizeDeg(d) : -1.0;
}

} // namespace

QHash<QString, QList<Runway>> parseOurAirportsRunways(
    const QByteArray& csv,
    const QSet<QString>& idents,
    QString* error
) {
    QHash<QString, QList<Runway>> out;
    const QString text = QString::fromUtf8(csv);
    const QStringList lines = text.split('\n');
    if (lines.isEmpty()) {
        if (error) *error = "The runway file is empty.";
        return out;
    }

    const QStringList header = splitCsvLine(lines.first().trimmed());
    QHash<QString, int> col;
    for (int i = 0; i < header.size(); ++i) col.insert(header[i].trimmed(), i);
    const QStringList required = {"airport_ident", "length_ft", "le_ident", "he_ident"};
    for (const QString& r : required) {
        if (!col.contains(r)) {
            if (error) *error = QString("Not an OurAirports runways.csv file (column '%1' missing).").arg(r);
            return out;
        }
    }
    auto field = [&col](const QStringList& row, const char* name) -> QString {
        const int i = col.value(QString::fromLatin1(name), -1);
        return (i >= 0 && i < row.size()) ? row[i].trimmed() : QString{};
    };

    for (int li = 1; li < lines.size(); ++li) {
        const QString line = lines[li].trimmed();
        if (line.isEmpty()) continue;
        const QStringList row = splitCsvLine(line);
        const QString ident = field(row, "airport_ident").toUpper();
        if (ident.isEmpty() || (!idents.isEmpty() && !idents.contains(ident))) continue;

        Runway r;
        r.lengthFt = toOptInt(field(row, "length_ft")).value_or(0);
        if (r.lengthFt <= 0) continue;
        r.widthFt = toOptInt(field(row, "width_ft")).value_or(0);
        r.surface = field(row, "surface");
        r.lighted = field(row, "lighted") == "1";
        r.closed = field(row, "closed") == "1";
        r.leIdent = field(row, "le_ident");
        r.heIdent = field(row, "he_ident");
        r.leHeadingTrue = toHeading(field(row, "le_heading_degT"));
        r.heHeadingTrue = toHeading(field(row, "he_heading_degT"));
        r.leDisplacedThresholdFt = toOptInt(field(row, "le_displaced_threshold_ft")).value_or(0);
        r.heDisplacedThresholdFt = toOptInt(field(row, "he_displaced_threshold_ft")).value_or(0);
        r.leElevationFt = toOptInt(field(row, "le_elevation_ft"));
        r.heElevationFt = toOptInt(field(row, "he_elevation_ft"));

        // Missing headings: use the bearing between the two thresholds when both are surveyed.
        if (r.leHeadingTrue < 0.0 || r.heHeadingTrue < 0.0) {
            bool ok1 = false, ok2 = false, ok3 = false, ok4 = false;
            const double lat1 = field(row, "le_latitude_deg").toDouble(&ok1);
            const double lon1 = field(row, "le_longitude_deg").toDouble(&ok2);
            const double lat2 = field(row, "he_latitude_deg").toDouble(&ok3);
            const double lon2 = field(row, "he_longitude_deg").toDouble(&ok4);
            if (ok1 && ok2 && ok3 && ok4 && (lat1 != lat2 || lon1 != lon2)) {
                const double brg = geo::initialBearingDeg(lat1, lon1, lat2, lon2);
                if (r.leHeadingTrue < 0.0) r.leHeadingTrue = brg;
                if (r.heHeadingTrue < 0.0) r.heHeadingTrue = geo::normalizeDeg(brg + 180.0);
            }
        }
        out[ident].append(r);
    }
    return out;
}

RunwayDataClient::RunwayDataClient(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {}

bool RunwayDataClient::isBusy() const {
    return m_reply && m_reply->isRunning(); // a finished reply lives until the next event loop pass
}

void RunwayDataClient::download() {
    if (QNetworkReply* old = std::exchange(m_reply, nullptr)) old->abort();
    QNetworkRequest req{m_source};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    QNetworkReply* reply = m_nam->get(req);
    m_reply = reply;
    connect(reply, &QNetworkReply::downloadProgress, this, &RunwayDataClient::progress);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (m_reply != reply) return; // superseded; a timeout also counts as cancelled, but has to be told
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        emit downloaded(reply->readAll());
    });
}

} // namespace apron
