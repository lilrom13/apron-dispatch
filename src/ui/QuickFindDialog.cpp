#include "QuickFindDialog.h"
#include "domain/Language.h"

#include <QApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace apron {

QuickFindDialog::QuickFindDialog(const QList<FindItem>& items, QWidget* parent, std::function<std::optional<FindItem>(const QString&)> offer)
    : QDialog(parent), m_items(items), m_offer(std::move(offer)) {
    setWindowTitle(tl("Go To"));
    resize(680, 420);
    auto* root = new QVBoxLayout(this);
    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(tl("A mission, an airport, an aircraft, a pilot or a command, for example: nice, F-HVLD, print.  A new flight: LFPB LSGG 1400"));
    m_query->setClearButtonEnabled(true);
    m_query->installEventFilter(this);
    root->addWidget(m_query);
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(3);
    m_list->setHeaderHidden(true);
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->header()->setStretchLastSection(true);
    m_list->setColumnWidth(0, 80);
    m_list->setColumnWidth(1, 210);
    root->addWidget(m_list, 1);
    connect(m_query, &QLineEdit::textChanged, this, &QuickFindDialog::showFound);
    connect(m_query, &QLineEdit::returnPressed, this, [this]() {
        if (chosen()) accept();
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, &QDialog::accept);
    showFound();
}

void QuickFindDialog::showFound() {
    m_found = quickFind(m_items, m_query->text());
    if (const auto offered = m_offer ? m_offer(m_query->text()) : std::nullopt) m_found.prepend(*offered);
    m_list->clear();
    for (const FindItem& item : m_found) new QTreeWidgetItem(m_list, {item.kind, item.title, item.detail});
    if (!m_found.isEmpty()) m_list->setCurrentItem(m_list->topLevelItem(0));
}

std::optional<FindItem> QuickFindDialog::chosen() const {
    const auto row = m_list->indexOfTopLevelItem(m_list->currentItem());
    if (row < 0 || row >= m_found.size()) return std::nullopt;
    return m_found[row];
}

bool QuickFindDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_query && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
            QApplication::sendEvent(m_list, event);
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

} // namespace apron
