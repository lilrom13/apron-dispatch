#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/Models.h"
#include "domain/WeatherWords.h"

#include <QStyleFactory>
#include <QApplication>
#include <QAbstractItemView>
#include <QAction>
#include <QEvent>
#include <QHeaderView>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>

namespace apron {

QString reportToolTip(const StationWeather& w) {
    QString html;
    for (const QString& raw : {w.metarRaw, w.tafRaw}) {
        if (raw.isEmpty()) continue;
        html += "<p><b>" + raw.toHtmlEscaped() + "</b>";
        for (const QString& line : weatherInWords(raw)) html += "<br>" + line.toHtmlEscaped();
        html += "</p>";
    }
    return html;
}

QFont monoFont(qreal pointSize, bool bold) {
    QFont f("Courier New");
    f.setPointSizeF(pointSize);
    f.setBold(bold);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

void styleAsRecordList(QAbstractItemView* view) {
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setAlternatingRowColors(true);
}

QTableWidget* makeRecordTable(QWidget* parent, const QStringList& headers) {
    auto* t = new QTableWidget(0, headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    styleAsRecordList(t);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(24);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}

QPushButton* makeButton(QAction* action, QWidget* parent, const char* styleSheet) {
    auto* button = new QPushButton(parent);
    if (styleSheet) button->setStyleSheet(themed(styleSheet));
    const auto follow = [button, action]() {
        button->setText(action->text());
        button->setToolTip(action->toolTip() == action->iconText() ? QString() : action->toolTip());
        button->setEnabled(action->isEnabled());
        button->setVisible(action->isVisible());
    };
    follow();
    QObject::connect(action, &QAction::changed, button, follow);
    QObject::connect(button, &QPushButton::clicked, action, &QAction::trigger);
    return button;
}

QPushButton* makeMenuButton(const QString& text, QMenu* menu, QWidget* parent) {
    auto* button = new QPushButton(text, parent);
    button->setMenu(menu);
    return button;
}

RefreshWhenShown::RefreshWhenShown(QWidget* widget, std::function<void()> refresh)
    : QObject(widget), m_widget(widget), m_refresh(std::move(refresh)) {
    widget->installEventFilter(this);
}

void RefreshWhenShown::request() {
    m_waiting = true;
    if (m_widget->isVisible()) flush();
}

void RefreshWhenShown::flush() {
    if (!m_waiting) return;
    m_waiting = false;
    m_refresh();
}

bool RefreshWhenShown::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show) flush();
    return QObject::eventFilter(watched, event);
}

void applyTheme(QApplication& app) {
    // The bevels of classic Windows
    if (auto* style = QStyleFactory::create("Windows")) app.setStyle(style);
    app.setPalette(themePalette());

    QFont uiFont("Tahoma");
    uiFont.setPointSizeF(9.5);
    uiFont.setStyleStrategy(QFont::PreferAntialias);
    app.setFont(uiFont);

    app.setStyleSheet(themed(R"(
        QTableView, QTableWidget {
            gridline-color: #b4b4b4;
            selection-background-color: #0a246a;
            selection-color: #ffffff;
        }
        QTableView::item, QTableWidget::item {
            padding: 2px 5px;
        }
        QHeaderView::section {
            background-color: #d4d0c8;
            color: #000000;
            font-weight: bold;
            padding: 4px 8px;
            border-top: 1px solid #ffffff;
            border-left: 1px solid #ffffff;
            border-right: 1px solid #808080;
            border-bottom: 1px solid #404040;
        }
        QGroupBox {
            font-weight: bold;
            color: #0a246a;
            margin-top: 10px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 5px;
        }
        QToolBar {
            spacing: 4px;
            padding: 4px 6px;
            border-bottom: 1px solid #808080;
        }
    )"));
}

} // namespace apron
