#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"
#include <QAbstractTableModel>
#include <QHash>

namespace apron {

class MissionTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColCode = 0,
        ColStatus,
        ColType,
        ColDep,
        ColArr,
        ColAlt,
        ColEtd,
        ColEta,
        ColDist,
        ColEte,
        ColAircraft,
        ColPax,
        ColPayload,
        ColFlags,
        ColTitle,
        ColCount
    };

    enum Role {
        MissionIdRole = Qt::UserRole + 1,
        StatusRole,
        HasPayloadRole,
        HasTablesRole,
        SearchHaystackRole,
        SortValueRole
    };

    explicit MissionTableModel(QObject* parent = nullptr);

    // Metrics come from the controller cache (one computation per mission per data change).
    void setDataSnapshot(const AppData& data, const QHash<QString, MissionMetrics>& metrics);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    QString missionIdAt(int row) const;

private:
    const Airport* findAirport(const QString& id) const;
    const Aircraft* findAircraft(const QString& id) const;

    const MissionMetrics& metricsAt(int row) const;

    AppData m_data;
    QHash<QString, MissionMetrics> m_metrics;
    QHash<QString, int> m_airportIndex;
    QHash<QString, int> m_aircraftIndex;
    QHash<QString, QString> m_tripPlace; // "2/3" by mission id, only for the legs of a trip
    MissionMetrics m_emptyMetrics;
};

} // namespace apron
