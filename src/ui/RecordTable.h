#pragma once

#include <QTableView>

class QSortFilterProxyModel;

namespace apron {

/**
 * Sortable list of missions, airports or aircraft. Records are known by their id, and the selected one
 * stays selected when the model is reset, sorted or filtered.
 */
class RecordTable : public QTableView {
    Q_OBJECT
public:
    // The proxy must already have its source model. idRole gives the record id of a row.
    RecordTable(QSortFilterProxyModel* proxy, int idRole, int sortColumn, QWidget* parent = nullptr);

    QString selectedId() const;
    void selectId(const QString& id); // the first row when the id is empty or not in the list
    void fitColumns();                // after a data or filter change; keeps the selection

signals:
    void selectedRecordChanged();
    void recordOpened(const QString& id); // double click

private:
    int m_idRole;
    QString m_idBeforeReset;
};

} // namespace apron
