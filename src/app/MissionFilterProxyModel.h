#pragma once

#include <QSortFilterProxyModel>
#include <QString>

namespace apron {

class MissionFilterProxyModel : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit MissionFilterProxyModel(QObject* parent = nullptr);

    void setSearchText(const QString& text);
    void setStatusFilter(const QString& status); // "All" or specific status
    void setPayloadOnly(bool only);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    QString m_searchLower;
    QString m_statusFilter = "All";
    bool m_payloadOnly = false;
};

} // namespace apron
