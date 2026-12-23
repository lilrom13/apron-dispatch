#pragma once

#include <QColor>

namespace apron {

// The contrast of two colours by WCAG, 1 to 21; text needs 4.5.
inline constexpr double kReadableContrast = 4.5;
double contrast(const QColor& a, const QColor& b);
QColor readableOn(const QColor& background); // black or white

} // namespace apron
