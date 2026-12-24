#pragma once

#include <QFont>
#include <QObject>
#include <QString>
#include <functional>

class QAbstractItemView;
class QAction;
class QApplication;
class QComboBox;
class QMenu;
class QPushButton;
class QTableWidget;
class QWidget;

namespace apron {

struct StationWeather;
enum class Language;

void startLanguage(QApplication& app, Language language); // of all texts, also those of Qt's own buttons and menus
void applyTheme(QApplication& app); // palette, font and the style sheet of all windows

QFont monoFont(qreal pointSize, bool bold = false);

QString reportToolTip(const StationWeather& weather); // METAR and TAF, each in plain words below it

// Fixed choices that the data file keeps in English: shown in the language of the program.
void addChoices(QComboBox* combo, const QStringList& values);
void selectChoice(QComboBox* combo, const QString& value); // nothing changes when it is not one of them
QString shownSurface(const QString& surface); // "wet" -> "Wet"

// Read-only list of whole rows with striped background, one row selected at a time.
void styleAsRecordList(QAbstractItemView* view);
QTableWidget* makeRecordTable(QWidget* parent, const QStringList& headers);

// Push button that runs the action and follows its text, tooltip, and enabled and visible state.
QPushButton* makeButton(QAction* action, QWidget* parent, const char* styleSheet = nullptr);
// Push button that opens the menu.
QPushButton* makeMenuButton(const QString& text, QMenu* menu, QWidget* parent);

/**
 * Runs a refresh function now if the widget is on screen, otherwise once when it is next shown.
 * Tabs use it so that only the one the user looks at is redrawn after a data change.
 */
class RefreshWhenShown : public QObject {
public:
    RefreshWhenShown(QWidget* widget, std::function<void()> refresh);

    void request();
    void flush(); // runs a refresh that is waiting

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* m_widget;
    std::function<void()> m_refresh;
    bool m_waiting = false;
};

} // namespace apron
