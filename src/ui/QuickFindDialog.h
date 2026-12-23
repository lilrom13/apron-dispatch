#pragma once

#include "domain/QuickFind.h"

#include <QDialog>
#include <optional>

class QLineEdit;
class QTreeWidget;

namespace apron {

// One line to type in, and what it finds below: missions, airports, aircraft and the commands of the menus.
class QuickFindDialog : public QDialog {
    Q_OBJECT
public:
    explicit QuickFindDialog(const QList<FindItem>& items, QWidget* parent = nullptr);
    std::optional<FindItem> chosen() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override; // the arrow keys move in the list while typing

private:
    void showFound();

    const QList<FindItem> m_items;
    QList<FindItem> m_found;
    QLineEdit* m_query = nullptr;
    QTreeWidget* m_list = nullptr;
};

} // namespace apron
