#include "Theme.h"

#include <QRegularExpression>
#include <algorithm>

namespace apron {

namespace {
Theme g_theme = Theme::Classic;

QColor withLightness(const QColor& c, double lightness, double mostSaturation = 1.0) {
    return QColor::fromHslF(std::max(0.0f, c.hslHueF()), std::min<double>(c.hslSaturationF(), mostSaturation), std::clamp(lightness, 0.0, 1.0), c.alphaF());
}
} // namespace

Theme currentTheme() { return g_theme; }
void setCurrentTheme(Theme theme) { g_theme = theme; }

QColor ink(const QColor& c) {
    if (g_theme == Theme::Classic || !c.isValid() || c.lightnessF() >= 0.6) return c;
    return withLightness(c, 0.88 - 0.14 * c.hslSaturationF() * (c.lightnessF() > 0.0 ? 1.0 : 0.0), 0.85);
}

QColor paper(const QColor& c) {
    if (g_theme == Theme::Classic || !c.isValid() || c.lightnessF() <= 0.4) return c;
    const double most = c.hslSaturationF() < 0.2f ? 0.03 : 0.4; // a warm grey would look like mud
    return withLightness(c, 0.11 + (1.0 - c.lightnessF()) * 0.26, most);
}

QColor edge(const QColor& c) {
    if (g_theme == Theme::Classic || !c.isValid()) return c;
    return withLightness(c, c.lightnessF() > 0.6 ? 0.29 : 0.07, 0.3);
}

QColor mark(const QColor& c) {
    if (g_theme == Theme::Classic || !c.isValid()) return c;
    return withLightness(c, 0.28, 0.5);
}

QString themed(const QString& styles) {
    if (g_theme == Theme::Classic) return styles;
    static const QRegularExpression declaration("([a-z-]+)(\\s*:\\s*)([^;:{}'\"]*)");
    static const QRegularExpression hex("#(?:[0-9a-fA-F]{6}|[0-9a-fA-F]{3})\\b");
    QString out;
    qsizetype done = 0;
    for (auto it = declaration.globalMatch(styles); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const QString name = m.captured(1), value = m.captured(3);
        const auto change = name.startsWith("background") || name.endsWith("background-color") ? paper
                          : name.startsWith("border") || name.startsWith("gridline") ? edge
                          : name.endsWith("color") ? ink : nullptr;
        if (!change) continue;
        QString changed;
        qsizetype from = 0;
        for (auto h = hex.globalMatch(value); h.hasNext();) {
            const QRegularExpressionMatch colour = h.next();
            changed += value.mid(from, colour.capturedStart() - from) + change(QColor(colour.captured())).name();
            from = colour.capturedEnd();
        }
        out += styles.mid(done, m.capturedStart(3) - done) + changed + value.mid(from);
        done = m.capturedEnd(3);
    }
    return out + styles.mid(done);
}

QPalette themePalette() {
    const QColor grey("#d4d0c8"), white(Qt::white), black(Qt::black), navy("#0a246a");
    const bool dark = g_theme == Theme::Dark;
    QPalette pal;
    pal.setColor(QPalette::Window, paper(grey));
    pal.setColor(QPalette::WindowText, ink(black));
    pal.setColor(QPalette::Base, paper(white));
    pal.setColor(QPalette::AlternateBase, paper(QColor("#f4f6f9")));
    pal.setColor(QPalette::ToolTipBase, paper(QColor("#ffffe1")));
    pal.setColor(QPalette::ToolTipText, ink(black));
    pal.setColor(QPalette::Text, ink(black));
    pal.setColor(QPalette::Button, paper(grey));
    pal.setColor(QPalette::ButtonText, ink(black));
    pal.setColor(QPalette::BrightText, white);
    pal.setColor(QPalette::Light, edge(white));
    pal.setColor(QPalette::Midlight, dark ? QColor("#3a3a39") : QColor("#ece9d8"));
    pal.setColor(QPalette::Mid, dark ? QColor("#222221") : QColor("#a0a0a0"));
    pal.setColor(QPalette::Dark, edge(QColor("#808080")));
    pal.setColor(QPalette::Shadow, edge(QColor("#404040")));
    pal.setColor(QPalette::Highlight, dark ? QColor("#23499f") : navy);
    pal.setColor(QPalette::HighlightedText, white);
    pal.setColor(QPalette::Disabled, QPalette::Text, QColor("#808080"));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#808080"));
    if (dark) {
        pal.setColor(QPalette::Link, ink(QColor("#0000ee")));
        pal.setColor(QPalette::PlaceholderText, QColor("#808080"));
        pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#808080"));
    }
    return pal;
}

} // namespace apron
