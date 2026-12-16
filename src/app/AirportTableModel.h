#pragma once

#include "domain/Models.h"
#include <QAbstractTableModel>

namespace apron {

class AirportTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColIcao = 0,
        ColIata,
        ColName,
        ColType,
        ColCity,
        ColCountry,
        ColLat,
        ColLon,
        ColElev,
        ColRunway,
        ColFbo,
        ColNotes,
        ColCount
    };

    enum Role {
        AirportIdRole = Qt::UserRole + 1,
        SearchHaystackRole,
        SortValueRole
    };

    explicit AirportTableModel(QObject* parent = nullptr);

    void setAirports(const QList<Airport>& airports);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

private:
    QList<Airport> m_airports;
};

} // namespace apron
