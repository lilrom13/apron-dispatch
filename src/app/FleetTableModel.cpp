#include "FleetTableModel.h"
#include "domain/WeightBalance.h"

#include <QFont>
#include <cmath>

namespace apron {

namespace {
QFont fltMonoFont(bool bold = false) {
    QFont f("Courier New", 10);
    f.setBold(bold);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}
} // namespace

FleetTableModel::FleetTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void FleetTableModel::setAircraft(const QList<Aircraft>& aircraft, const QList<PerformanceTables>& tables) {
    beginResetModel();
    m_aircraft = aircraft;
    m_weights.clear();
    m_tableNames.clear();
    for (const Aircraft& ac : aircraft) {
        const PerformanceTables* t = findPerformanceTables(tables, &ac);
        m_weights << effectiveWeightSpec(ac, t);
        m_tableNames << (t ? t->name : QString());
    }
    endResetModel();
}

int FleetTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_aircraft.size();
}

int FleetTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColCount;
}

QVariant FleetTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case ColTail: return "TAIL / REG";
        case ColIcaoType: return "TYPE";
        case ColModel: return "MODEL";
        case ColCategory: return "CATEGORY";
        case ColBase: return "BASE";
        case ColPax: return "PAX";
        case ColMaxLoad: return "MAX LOAD (KG)";
        case ColCruise: return "CRUISE (KTAS)";
        case ColRange: return "RANGE (NM)";
        case ColMinRwy: return "MIN RWY (FT)";
        case ColWeights: return "MTOW / MLW (LB)";
        case ColFuelProfile: return "FUEL PROFILE";
        case ColTables: return "AIRCRAFT FILE";
        case ColNotes: return "NOTES";
        default: return {};
    }
}

QVariant FleetTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_aircraft.size()) return {};
    const Aircraft& ac = m_aircraft[index.row()];

    if (role == AircraftIdRole) return ac.id;

    if (role == SortValueRole) {
        switch (index.column()) {
            case ColTail: return ac.tailNumber;
            case ColIcaoType: return ac.icaoType;
            case ColModel: return ac.model;
            case ColCategory: return ac.category;
            case ColBase: return ac.homeBaseIcao;
            case ColPax: return ac.maxPassengers;
            case ColMaxLoad: return ac.maxPayloadKg;
            case ColCruise: return ac.cruiseSpeedKts;
            case ColRange: return ac.maxRangeNm;
            case ColMinRwy: return ac.minRunwayFt;
            case ColWeights: return m_weights[index.row()].mtowLbs;
            case ColFuelProfile: return ac.perf.hasFuelProfile ? ac.perf.usableFuelLbs : -1.0;
            case ColTables: return m_tableNames[index.row()];
            case ColNotes: return ac.notes;
            default: return {};
        }
    }

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColTail: return ac.tailNumber;
            case ColIcaoType: return ac.icaoType.isEmpty() ? "-" : ac.icaoType;
            case ColModel: return ac.model;
            case ColCategory: return ac.category;
            case ColBase: return ac.homeBaseIcao.isEmpty() ? "-" : ac.homeBaseIcao;
            case ColPax: return QString::number(ac.maxPassengers);
            case ColMaxLoad: return QString::number(ac.maxPayloadKg);
            case ColCruise: return QString::number(ac.cruiseSpeedKts);
            case ColRange: return QString::number(ac.maxRangeNm);
            case ColMinRwy: return QString::number(ac.minRunwayFt);
            case ColWeights: {
                const WeightBalanceSpec& wb = m_weights[index.row()];
                if (!wb.hasWeights()) return "-";
                return QString("%1 / %2").arg(wb.mtowLbs).arg(wb.mlwLbs > 0 ? QString::number(wb.mlwLbs) : QString("-"));
            }
            case ColFuelProfile:
                return ac.perf.hasFuelProfile
                    ? QString("%1 lb | %2 lb/h")
                          .arg(static_cast<int>(std::lround(ac.perf.usableFuelLbs)))
                          .arg(static_cast<int>(std::lround(ac.perf.cruiseFuelFlowLph)))
                    : "-";
            case ColTables: return m_tableNames[index.row()].isEmpty() ? "-" : m_tableNames[index.row()];
            case ColNotes: {
                const QString first = ac.notes.section('\n', 0, 0);
                return first.isEmpty() ? "-" : first;
            }
            default: return {};
        }
    }

    if (role == Qt::FontRole) {
        if (index.column() == ColTail) return fltMonoFont(true);
        if (index.column() == ColIcaoType || index.column() == ColBase ||
            index.column() == ColPax || index.column() == ColMaxLoad ||
            index.column() == ColCruise || index.column() == ColRange ||
            index.column() == ColMinRwy || index.column() == ColFuelProfile) {
            return fltMonoFont(false);
        }
    }

    return {};
}

} // namespace apron
