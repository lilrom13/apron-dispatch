#include "PassengerTableModel.h"
#include "domain/RandomPassenger.h"
#include "domain/Units.h"
#include "domain/Language.h"

#include <QRandomGenerator>
#include <algorithm>

namespace apron {

PassengerTableModel::PassengerTableModel(QObject* parent)
    : QAbstractTableModel(parent) {}

void PassengerTableModel::setKnownPassengers(const QList<Passenger>& passengers) { m_known = passengers; }

void PassengerTableModel::fillFromKnown(int row) {
    Passenger& p = m_passengers[row];
    if (!p.documentRef.isEmpty() || !p.notes.isEmpty()) return; // somebody else's details are never replaced
    const auto it = std::find_if(m_known.cbegin(), m_known.cend(), [&](const Passenger& k) {
        return k.fullName.trimmed().compare(p.fullName.trimmed(), Qt::CaseInsensitive) == 0;
    });
    if (it == m_known.cend()) return;
    const QString id = p.id;
    p = *it;
    p.id = id;
    emit dataChanged(index(row, 0), index(row, ColCount - 1));
    emit baggageTotalChanged(totalBaggageKg());
}

void PassengerTableModel::setPassengers(const QList<Passenger>& passengers) {
    beginResetModel();
    m_passengers = passengers;
    endResetModel();
    emit baggageTotalChanged(totalBaggageKg());
    emit manifestChanged();
}

QList<Passenger> PassengerTableModel::passengers() const {
    QList<Passenger> out;
    out.reserve(m_passengers.size());
    for (const auto& p : m_passengers) {
        if (p.fullName.trimmed().isEmpty()) continue;
        Passenger clean = p;
        clean.fullName = p.fullName.trimmed();
        clean.documentRef = p.documentRef.trimmed();
        clean.notes = p.notes.trimmed();
        out.append(clean);
    }
    return out;
}

double PassengerTableModel::totalBaggageKg() const {
    double total = 0;
    for (const auto& p : m_passengers) {
        if (p.fullName.trimmed().isEmpty()) continue;
        total += std::max(0.0, p.baggageKg);
    }
    return total;
}

void PassengerTableModel::addPassenger(const Passenger& pax) {
    const int row = m_passengers.size();
    Passenger item = pax;
    if (item.role.isEmpty()) {
        item.role = (row == 0) ? "VIP" : "Guest";
    }
    beginInsertRows(QModelIndex(), row, row);
    m_passengers.append(item);
    endInsertRows();
    emit baggageTotalChanged(totalBaggageKg());
    emit manifestChanged();
}

void PassengerTableModel::addRandomPassenger() {
    addPassenger(randomPassenger(m_passengers, *QRandomGenerator::global()));
}

bool PassengerTableModel::removePassenger(int row) {
    if (row < 0 || row >= m_passengers.size()) return false;
    beginRemoveRows(QModelIndex(), row, row);
    m_passengers.removeAt(row);
    endRemoveRows();
    emit baggageTotalChanged(totalBaggageKg());
    emit manifestChanged();
    return true;
}

int PassengerTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_passengers.size();
}

int PassengerTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColCount;
}

QVariant PassengerTableModel::data(const QModelIndex& index, int role) const {
    if (role == KnownNamesRole) {
        QStringList names;
        for (const Passenger& p : m_known) names << p.fullName;
        return names;
    }
    if (!index.isValid() || index.row() < 0 || index.row() >= m_passengers.size()) return {};
    const Passenger& p = m_passengers[index.row()];

    if (role == PassengerIdRole) return p.id;

    if (role == Qt::ToolTipRole && index.column() == ColCarryOn) {
        return tl("Standard carry-on bag (+%1)").arg(loadText(kCarryOnKg));
    }
    if (role == Qt::ToolTipRole && index.column() == ColWeight) {
        return tl("Body weight used for weight & balance (standard %1)").arg(loadText(kStandardPaxWeightKg));
    }
    if (role == Qt::ToolTipRole && index.column() == ColName && p.fullName.trimmed().isEmpty()) {
        return tl("Unnamed rows are not saved and do not count toward baggage or weight");
    }

    if (role == Qt::TextAlignmentRole) {
        if (index.column() == ColCarryOn) return int(Qt::AlignCenter);
        if (index.column() == ColBaggage || index.column() == ColWeight) return int(Qt::AlignRight | Qt::AlignVCenter);
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (role == Qt::CheckStateRole && index.column() == ColCarryOn) {
        return p.hasCarryOn ? Qt::Checked : Qt::Unchecked;
    }

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColName:     return p.fullName;
            case ColRole:     return tl(p.role);
            case ColDocument: return p.documentRef;
            case ColCarryOn:  return p.hasCarryOn ? tl("Yes (+%1)").arg(loadText(kCarryOnKg)) : tl("No");
            case ColBaggage:  return loadText(p.baggageKg);
            case ColWeight:   return loadText(p.weightKg);
            case ColNotes:    return p.notes;
            default:          return {};
        }
    }

    if (role == Qt::EditRole) {
        switch (index.column()) {
            case ColName:     return p.fullName;
            case ColRole:     return p.role;
            case ColDocument: return p.documentRef;
            case ColCarryOn:  return p.hasCarryOn;
            case ColBaggage:  return shownLoad(p.baggageKg);
            case ColWeight:   return shownLoad(p.weightKg);
            case ColNotes:    return p.notes;
            default:          return {};
        }
    }

    return {};
}

bool PassengerTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_passengers.size()) return false;
    Passenger& p = m_passengers[index.row()];

    if (index.column() == ColCarryOn && role == Qt::CheckStateRole) {
        const bool checked = (value.toInt() == Qt::Checked);
        if (p.hasCarryOn == checked) return false;
        p.hasCarryOn = checked;
        p.baggageKg = checked ? std::min(150.0, p.baggageKg + kCarryOnKg) : std::max(0.0, p.baggageKg - kCarryOnKg);
        emit dataChanged(index, this->index(index.row(), ColBaggage),
                         {Qt::CheckStateRole, Qt::DisplayRole, Qt::EditRole});
        emit baggageTotalChanged(totalBaggageKg());
        emit manifestChanged();
        return true;
    }

    if (role != Qt::EditRole) return false;

    switch (index.column()) {
        case ColName: {
            const bool wasCounted = !p.fullName.trimmed().isEmpty();
            p.fullName = value.toString();
            emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
            if (wasCounted != !p.fullName.trimmed().isEmpty()) emit baggageTotalChanged(totalBaggageKg());
            fillFromKnown(index.row());
            emit manifestChanged();
            return true;
        }
        case ColWeight: {
            const double kg = std::clamp(enteredLoad(value.toInt(), p.weightKg), 1.0, 250.0);
            if (p.weightKg == kg) return false;
            p.weightKg = kg;
            emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
            emit manifestChanged();
            return true;
        }
        case ColRole:
            p.role = value.toString();
            break;
        case ColDocument:
            p.documentRef = value.toString();
            break;
        case ColBaggage: {
            const double kg = std::clamp(enteredLoad(value.toInt(), p.baggageKg), 0.0, 150.0);
            if (p.baggageKg == kg) return false;
            p.baggageKg = kg;
            emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
            emit baggageTotalChanged(totalBaggageKg());
            emit manifestChanged();
            return true;
        }
        case ColNotes:
            p.notes = value.toString();
            break;
        default:
            return false;
    }

    emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
    return true;
}

Qt::ItemFlags PassengerTableModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    const Qt::ItemFlags base = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (index.column() == ColCarryOn) {
        return base | Qt::ItemIsUserCheckable;
    }
    return base | Qt::ItemIsEditable;
}

QVariant PassengerTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case ColName:     return tl("Full Name");
        case ColRole:     return tl("Role");
        case ColDocument: return tl("Passport / ID");
        case ColCarryOn:  return tl("Carry-On");
        case ColBaggage:  return tl("Bag (%1)").arg(loadUnitName());
        case ColWeight:   return tl("Weight (%1)").arg(loadUnitName());
        case ColNotes:    return tl("Passenger Notes");
        default:          return {};
    }
}

} // namespace apron
