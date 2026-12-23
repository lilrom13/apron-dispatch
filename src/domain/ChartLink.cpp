#include "ChartLink.h"

#include <QRegularExpression>

namespace apron {

QUrl chartLink(const QString& website, const QString& icao) {
    static const QRegularExpression code("^[A-Z0-9]{3,5}$");
    const QString airport = icao.trimmed().toUpper();
    QString address = website.trimmed();
    if (!address.contains("{icao}", Qt::CaseInsensitive) || !code.match(airport).hasMatch()) return {};
    const QUrl url(address.replace("{icao}", airport, Qt::CaseInsensitive), QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == "https" || url.scheme() == "http") ? url : QUrl();
}

} // namespace apron
