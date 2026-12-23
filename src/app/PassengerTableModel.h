#pragma once

#include "domain/Models.h"
#include <QAbstractTableModel>

namespace apron {

class PassengerTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColName = 0,
        ColRole,
        ColDocument,
        ColCarryOn,
        ColBaggage,
        ColWeight,
        ColNotes,
        ColCount
    };

    enum Role {
        PassengerIdRole = Qt::UserRole + 1,
        KnownNamesRole // names to offer while typing
    };

    explicit PassengerTableModel(QObject* parent = nullptr);

    // People from earlier missions: typing one of their names fills in the rest of an empty row.
    void setKnownPassengers(const QList<Passenger>& passengers);
    void setPassengers(const QList<Passenger>& passengers);
    QList<Passenger> passengers() const;
    // Only rows with a name count: unnamed rows are dropped by passengers().
    double totalBaggageKg() const;

    void addPassenger(const Passenger& pax = Passenger{});
    void addRandomPassenger();
    bool removePassenger(int row);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

signals:
    void baggageTotalChanged(double totalKg);
    void manifestChanged();

private:
    void fillFromKnown(int row);

    QList<Passenger> m_passengers;
    QList<Passenger> m_known;
};

} // namespace apron
