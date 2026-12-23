#include "PassengerTableModel.h"
#include "domain/RandomPassenger.h"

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

int PassengerTableModel::totalBaggageKg() const {
    int total = 0;
    for (const auto& p : m_passengers) {
        if (p.fullName.trimmed().isEmpty()) continue;
        total += std::max(0, p.baggageKg);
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
        return QStringLiteral("Standard carry-on bag (+8 kg)");
    }
    if (role == Qt::ToolTipRole && index.column() == ColWeight) {
        return QString("Body weight used for weight & balance (standard %1 kg)").arg(kStandardPaxWeightKg);
    }
    if (role == Qt::ToolTipRole && index.column() == ColName && p.fullName.trimmed().isEmpty()) {
        return QStringLiteral("Unnamed rows are not saved and do not count toward baggage or weight");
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
            case ColRole:     return p.role;
            case ColDocument: return p.documentRef;
            case ColCarryOn:  return p.hasCarryOn ? QStringLiteral("Yes (+8 kg)") : QStringLiteral("No");
            case ColBaggage:  return QString("%1 kg").arg(p.baggageKg);
            case ColWeight:   return QString("%1 kg").arg(p.weightKg);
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
            case ColBaggage:  return p.baggageKg;
            case ColWeight:   return p.weightKg;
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
        p.baggageKg = checked ? std::min(150, p.baggageKg + 8) : std::max(0, p.baggageKg - 8);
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
            const int kg = std::clamp(value.toInt(), 1, 250);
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
            const int kg = std::clamp(value.toInt(), 0, 150);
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
        case ColName:     return "Full Name";
        case ColRole:     return "Role";
        case ColDocument: return "Passport / ID";
        case ColCarryOn:  return "Carry-On";
        case ColBaggage:  return "Bag (kg)";
        case ColWeight:   return "Weight (kg)";
        case ColNotes:    return "Passenger Notes";
        default:          return {};
    }
}

} // namespace apron
