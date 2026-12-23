#include "Visibility.h"

#include <QRegularExpression>

namespace apron {

std::optional<double> visibilitySm(const QString& text) {
    QString s = text.trimmed().toUpper();
    if (s.isEmpty()) return std::nullopt;
    if (s == "CAVOK" || s.contains("10+") || s.contains(">10") || s.contains("P6SM")) return 10.0;
    if (s.contains("9999")) return 6.2;
    if (s.endsWith('+')) s.chop(1); // "6+"

    // Mixed fraction e.g. "1 1/2 SM" or "1 1/2"
    static const QRegularExpression reMixed(R"((\d+)\s+(\d+)/(\d+))");
    if (const auto m = reMixed.match(s); m.hasMatch()) {
        const double den = m.captured(3).toDouble();
        if (den > 0.0) return m.captured(1).toDouble() + m.captured(2).toDouble() / den;
    }
    // Simple fraction e.g. "1/2 SM" or "M1/4SM"
    static const QRegularExpression reFrac(R"((\d+)/(\d+))");
    if (const auto m = reFrac.match(s); m.hasMatch()) {
        const double den = m.captured(2).toDouble();
        if (den > 0.0) return m.captured(1).toDouble() / den;
    }
    // Statute miles e.g. "3 SM" or "2.5SM"
    static const QRegularExpression reSm(R"((\d+(?:\.\d+)?)\s*SM)");
    if (const auto m = reSm.match(s); m.hasMatch()) {
        return m.captured(1).toDouble();
    }
    // Metric meters e.g. "4000M" or "800 M"
    static const QRegularExpression reMeters(R"((\d+(?:\.\d+)?)\s*M\b)");
    if (const auto m = reMeters.match(s); m.hasMatch()) {
        return m.captured(1).toDouble() / 1609.344;
    }
    // Bare 4-digit metric e.g. "0800"
    static const QRegularExpression reFourDigit(R"(^(\d{4})$)");
    if (const auto m = reFourDigit.match(s); m.hasMatch()) {
        return m.captured(1).toDouble() / 1609.344;
    }
    bool ok = false;
    const double val = s.toDouble(&ok);
    if (ok) return val;
    return std::nullopt;
}

} // namespace apron
