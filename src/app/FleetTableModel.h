#pragma once

#include "domain/Models.h"
#include "domain/PerformanceTables.h"
#include <QAbstractTableModel>

namespace apron {

class FleetTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColTail = 0,
        ColIcaoType,
        ColModel,
        ColCategory,
        ColBase,
        ColPax,
        ColMaxLoad,
        ColCruise,
        ColRange,
        ColMinRwy,
        ColWeights,
        ColFuelProfile,
        ColTables,
        ColNotes,
        ColCount
    };

    enum Role {
        AircraftIdRole = Qt::UserRole + 1,
        SortValueRole
    };

    explicit FleetTableModel(QObject* parent = nullptr);

    void setAircraft(const QList<Aircraft>& aircraft, const QList<PerformanceTables>& tables);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

private:
    QList<Aircraft> m_aircraft;
    QList<WeightBalanceSpec> m_weights; // one per aircraft, as the next
    QStringList m_tableNames;
};

} // namespace apron
