#pragma once

#include <QString>
#include <QUrl>

namespace apron {

// The page with the charts of an airport on the user's chart website, for example "https://chartfox.org/{icao}".
// Invalid without a website, without {icao} in it, for another address than a web page, or for no usual airport code.
QUrl chartLink(const QString& website, const QString& icao);

} // namespace apron
