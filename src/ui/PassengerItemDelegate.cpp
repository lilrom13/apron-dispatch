#include "PassengerItemDelegate.h"
#include "app/PassengerTableModel.h"
#include "domain/Models.h"
#include "domain/Units.h"
#include "UiHelpers.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QCompleter>
#include <QLineEdit>
#include <QSpinBox>

namespace apron {

PassengerItemDelegate::PassengerItemDelegate(QObject* parent)
    : QStyledItemDelegate(parent) {}

QWidget* PassengerItemDelegate::createEditor(
    QWidget* parent,
    const QStyleOptionViewItem& option,
    const QModelIndex& index
) const {
    if (index.column() == PassengerTableModel::ColName) {
        auto* edit = new QLineEdit(parent);
        edit->setFrame(false);
        auto* names = new QCompleter(index.data(PassengerTableModel::KnownNamesRole).toStringList(), edit);
        names->setCaseSensitivity(Qt::CaseInsensitive);
        names->setFilterMode(Qt::MatchContains);
        edit->setCompleter(names);
        return edit;
    }
    if (index.column() == PassengerTableModel::ColRole) {
        auto* combo = new QComboBox(parent);
        addChoices(combo, passengerRoleList());
        return combo;
    }
    if (index.column() == PassengerTableModel::ColBaggage) {
        auto* spin = new QSpinBox(parent);
        spin->setRange(0, shownLoad(150));
        spin->setSuffix(" " + loadUnitName());
        return spin;
    }
    if (index.column() == PassengerTableModel::ColWeight) {
        auto* spin = new QSpinBox(parent);
        spin->setRange(1, shownLoad(250));
        spin->setSuffix(" " + loadUnitName());
        spin->setToolTip(tl("Body weight for weight & balance (child / infant weights are allowed)"));
        return spin;
    }
    return QStyledItemDelegate::createEditor(parent, option, index);
}

void PassengerItemDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    if (index.column() == PassengerTableModel::ColRole) {
        if (auto* combo = qobject_cast<QComboBox*>(editor)) {
            selectChoice(combo, index.data(Qt::EditRole).toString());
            return;
        }
    }
    if (index.column() == PassengerTableModel::ColBaggage || index.column() == PassengerTableModel::ColWeight) {
        if (auto* spin = qobject_cast<QSpinBox*>(editor)) {
            spin->setValue(index.data(Qt::EditRole).toInt());
            return;
        }
    }
    QStyledItemDelegate::setEditorData(editor, index);
}

void PassengerItemDelegate::setModelData(
    QWidget* editor,
    QAbstractItemModel* model,
    const QModelIndex& index
) const {
    if (index.column() == PassengerTableModel::ColRole) {
        if (auto* combo = qobject_cast<QComboBox*>(editor)) {
            model->setData(index, combo->currentData().toString(), Qt::EditRole);
            return;
        }
    }
    if (index.column() == PassengerTableModel::ColBaggage || index.column() == PassengerTableModel::ColWeight) {
        if (auto* spin = qobject_cast<QSpinBox*>(editor)) {
            spin->interpretText();
            model->setData(index, spin->value(), Qt::EditRole);
            return;
        }
    }
    QStyledItemDelegate::setModelData(editor, model, index);
}

void PassengerItemDelegate::updateEditorGeometry(
    QWidget* editor,
    const QStyleOptionViewItem& option,
    const QModelIndex& /*index*/
) const {
    editor->setGeometry(option.rect);
}

} // namespace apron
