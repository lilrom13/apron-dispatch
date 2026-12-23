#pragma once

#include <QString>
#include <QStringList>

namespace apron {

// A METAR or a TAF in plain words, for those who do not read the code every day. One line for the report and one for
// each group of a forecast or a trend. What it does not know is left out, and remarks are not read.
QStringList weatherInWords(const QString& raw);

} // namespace apron
