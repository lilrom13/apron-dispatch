#pragma once

#include <QStyledItemDelegate>

namespace apron {

/**
 * Custom item delegate for PassengerTableModel so the passenger QTableView
 * uses lightweight on-demand QComboBox (Role) and QSpinBox (Baggage kg) editors
 * instead of heavy per-row embedded cell widgets.
 */
class PassengerItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit PassengerItemDelegate(QObject* parent = nullptr);

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void setModelData(QWidget* editor, QAbstractItemModel* model,
                      const QModelIndex& index) const override;
    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override;
};

} // namespace apron
