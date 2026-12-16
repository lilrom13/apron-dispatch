#include "MissionFilterProxyModel.h"
#include "MissionTableModel.h"

namespace apron {

MissionFilterProxyModel::MissionFilterProxyModel(QObject* parent)
    : QSortFilterProxyModel(parent) {
    setSortRole(MissionTableModel::SortValueRole);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    setDynamicSortFilter(true);
}

void MissionFilterProxyModel::setSearchText(const QString& text) {
    const QString lower = text.trimmed().toLower();
    if (m_searchLower == lower) return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_searchLower = lower;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_searchLower = lower;
    invalidateFilter();
#endif
}

void MissionFilterProxyModel::setStatusFilter(const QString& status) {
    if (m_statusFilter == status) return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_statusFilter = status;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_statusFilter = status;
    invalidateFilter();
#endif
}

void MissionFilterProxyModel::setPayloadOnly(bool only) {
    if (m_payloadOnly == only) return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_payloadOnly = only;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_payloadOnly = only;
    invalidateFilter();
#endif
}

bool MissionFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    if (!idx.isValid()) return false;

    if (m_statusFilter != "All") {
        if (idx.data(MissionTableModel::StatusRole).toString() != m_statusFilter) return false;
    }
    if (m_payloadOnly) {
        if (!idx.data(MissionTableModel::HasPayloadRole).toBool()) return false;
    }
    if (!m_searchLower.isEmpty()) {
        if (!idx.data(MissionTableModel::SearchHaystackRole).toString().contains(m_searchLower)) {
            return false;
        }
    }
    return true;
}

} // namespace apron
