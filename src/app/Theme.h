#pragma once

#include <QColor>
#include <QPalette>
#include <QString>

// The colours of the windows are written down once, for the classic look: dark text on light grey. The dark look is made
// from them. A light surface turns dark and dark text turns light; what is light on dark already stays as it is.
namespace apron {

enum class Theme { Classic, Dark };

Theme currentTheme();
void setCurrentTheme(Theme theme); // before the windows are made

QColor ink(const QColor& colour);   // of text and thin lines
QColor paper(const QColor& colour); // of a surface
QColor edge(const QColor& colour);  // of borders
QColor mark(const QColor& colour);  // of a small coloured surface whose colour says something, with text on it

// The colours in a style sheet, or in the style of rich text: "color:#0a246a; background:#ffffff;"
QString themed(const QString& styles);

QPalette themePalette();

} // namespace apron
