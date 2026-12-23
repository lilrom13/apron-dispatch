#pragma once

#include "domain/QuickFind.h"

#include <QDialog>
#include <functional>
#include <optional>

class QLineEdit;
class QTreeWidget;

namespace apron {

// One line to type in, and what it finds below: missions, airports, aircraft and the commands of the menus.
class QuickFindDialog : public QDialog {
    Q_OBJECT
public:
    // offer: a line that comes before the found ones, for what was typed
    explicit QuickFindDialog(const QList<FindItem>& items, QWidget* parent = nullptr,
                             std::function<std::optional<FindItem>(const QString&)> offer = {});
    std::optional<FindItem> chosen() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override; // the arrow keys move in the list while typing

private:
    void showFound();

    const QList<FindItem> m_items;
    const std::function<std::optional<FindItem>(const QString&)> m_offer;
    QList<FindItem> m_found;
    QLineEdit* m_query = nullptr;
    QTreeWidget* m_list = nullptr;
};

} // namespace apron
