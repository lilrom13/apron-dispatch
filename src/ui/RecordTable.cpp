#include "RecordTable.h"
#include "UiHelpers.h"

#include <QHeaderView>
#include <QItemSelectionModel>
#include <QSortFilterProxyModel>

namespace apron {

RecordTable::RecordTable(QSortFilterProxyModel* proxy, int idRole, int sortColumn, QWidget* parent)
    : QTableView(parent), m_idRole(idRole) {
    setModel(proxy);
    styleAsRecordList(this);
    setShowGrid(true);
    setSortingEnabled(true);
    sortByColumn(sortColumn, Qt::AscendingOrder);
    verticalHeader()->setVisible(false);
    verticalHeader()->setDefaultSectionSize(25);
    horizontalHeader()->setStretchLastSection(true);
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setResizeContentsPrecision(100); // rows measured for the column widths

    // A reset clears the current row. Connected after the proxy, which has then reset as well.
    connect(proxy->sourceModel(), &QAbstractItemModel::modelAboutToBeReset, this,
            [this]() { m_idBeforeReset = selectedId(); });
    connect(proxy->sourceModel(), &QAbstractItemModel::modelReset, this, [this]() { selectId(m_idBeforeReset); });

    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, &RecordTable::selectedRecordChanged);
    connect(this, &QTableView::doubleClicked, this, [this]() {
        const QString id = selectedId();
        if (!id.isEmpty()) emit recordOpened(id);
    });
}

QString RecordTable::selectedId() const {
    return currentIndex().data(m_idRole).toString();
}

void RecordTable::selectId(const QString& id) {
    const int rows = model()->rowCount();
    if (rows == 0) return;
    int target = 0;
    for (int r = 0; r < rows && !id.isEmpty(); ++r) {
        if (model()->index(r, 0).data(m_idRole).toString() == id) {
            target = r;
            break;
        }
    }
    selectRow(target);
}

void RecordTable::fitColumns() {
    const QString id = selectedId();
    resizeColumnsToContents();
    horizontalHeader()->setStretchLastSection(true);
    selectId(id);
}

} // namespace apron
