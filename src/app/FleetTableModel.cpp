#include "FleetTableModel.h"
#include "app/Theme.h"
#include "domain/FuelPlanner.h"
#include "domain/WeightBalance.h"
#include "domain/Units.h"
#include "domain/Language.h"

#include <QColor>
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
    m_aircraft.clear();
    m_tableNames.clear();
    m_fuel.clear();
    for (const Aircraft& ac : aircraft) {
        const PerformanceTables* t = findPerformanceTables(tables, &ac);
        m_aircraft << resolveAircraft(ac, t);
        m_tableNames << (t ? t->name : QString());
        // Fuel from the file's tables, or an estimate for the category (shown in red).
        FleetFuel fuel;
        fuel.estimate = !t || !t->hasProfile();
        fuel.usableLbs = t ? t->usableFuelLbs : categoryFuel(m_aircraft.last().aircraft.category).usableLbs;
        fuel.burnLph = static_cast<int>(std::lround(typicalCruiseFuelFlowLph(m_aircraft.last().aircraft, t)));
        m_fuel << fuel;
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
        case ColTail: return tl("TAIL / REG");
        case ColIcaoType: return "TYPE";
        case ColModel: return tl("MODEL");
        case ColCategory: return tl("CATEGORY");
        case ColBase: return "BASE";
        case ColPax: return "PAX";
        case ColMaxLoad: return tl("MAX LOAD (") + loadUnitName().toUpper() + ")";
        case ColCruise: return tl("CRUISE (KTAS)");
        case ColRange: return tl("RANGE (NM)");
        case ColMinRwy: return tl("MIN RWY (FT)");
        case ColWeights: return QString("MTOW / MLW (%1)").arg(weightUnitName().toUpper());
        case ColFuelProfile: return tl("FUEL");
        case ColTables: return tl("AIRCRAFT FILE");
        case ColNotes: return "NOTES";
        default: return {};
    }
}

QVariant FleetTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_aircraft.size()) return {};
    const Aircraft& ac = m_aircraft[index.row()].aircraft;
    const AircraftSources& src = m_aircraft[index.row()].sources;
    // An estimate (neither the tail nor its aircraft file gives the figure) is shown as "~1000".
    const auto shown = [](int value, ValueSource source) {
        return (source == ValueSource::Estimate ? QStringLiteral("~") : QString()) + QString::number(value);
    };
    const auto sourceOf = [&](int column) {
        switch (column) {
            case ColCategory: return src.category;
            case ColPax: return src.maxPassengers;
            case ColMaxLoad: return src.maxPayloadKg;
            case ColCruise: return src.cruiseSpeedKts;
            case ColRange: return src.maxRangeNm;
            case ColMinRwy: return src.minRunwayFt;
            case ColWeights: return src.mtowLbs;
            default: return ValueSource::None;
        }
    };

    if (role == AircraftIdRole) return ac.id;

    if (role == Qt::ToolTipRole) {
        switch (sourceOf(index.column())) {
            case ValueSource::Tail: return tl("Entered for this aircraft");
            case ValueSource::File: return tl("From the aircraft file ") + m_tableNames[index.row()];
            case ValueSource::Estimate: return tl("Estimate: set it in Edit Aircraft or in the aircraft file");
            case ValueSource::None: break;
        }
        if (index.column() == ColFuelProfile) {
            return m_fuel[index.row()].estimate
                ? tl("Estimate for the aircraft category: no aircraft file with climb, cruise and descent tables")
                : tl("From the aircraft file ") + m_tableNames[index.row()];
        }
        return {};
    }

    if (role == SortValueRole) {
        switch (index.column()) {
            case ColTail: return ac.tailNumber;
            case ColIcaoType: return ac.icaoType;
            case ColModel: return ac.model;
            case ColCategory: return tl(ac.category);
            case ColBase: return ac.homeBaseIcao;
            case ColPax: return ac.maxPassengers;
            case ColMaxLoad: return ac.maxPayloadKg;
            case ColCruise: return ac.cruiseSpeedKts;
            case ColRange: return ac.maxRangeNm;
            case ColMinRwy: return ac.minRunwayFt;
            case ColWeights: return ac.wb.mtowLbs;
            case ColFuelProfile: return m_fuel[index.row()].usableLbs;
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
            case ColCategory: return ac.category.isEmpty() ? "-" : tl(ac.category);
            case ColBase: return ac.homeBaseIcao.isEmpty() ? "-" : ac.homeBaseIcao;
            case ColPax: return shown(ac.maxPassengers, src.maxPassengers);
            case ColMaxLoad: return shown(shownLoad(ac.maxPayloadKg), src.maxPayloadKg);
            case ColCruise: return shown(ac.cruiseSpeedKts, src.cruiseSpeedKts);
            case ColRange: return shown(ac.maxRangeNm, src.maxRangeNm);
            case ColMinRwy: return shown(ac.minRunwayFt, src.minRunwayFt);
            case ColWeights: {
                const WeightBalanceSpec& wb = ac.wb;
                if (!wb.hasWeights()) return "-";
                return QString("%1 / %2").arg(shownWeight(wb.mtowLbs)).arg(wb.mlwLbs > 0 ? QString::number(shownWeight(wb.mlwLbs)) : QString("-"));
            }
            case ColFuelProfile: {
                const FleetFuel& f = m_fuel[index.row()];
                return QString("%1%2 | %3%4").arg(f.estimate ? "~" : "").arg(weightText(f.usableLbs)).arg(flowText(f.burnLph)).arg(f.estimate ? " (est.)" : "");
            }
            case ColTables: return m_tableNames[index.row()].isEmpty() ? "-" : m_tableNames[index.row()];
            case ColNotes: {
                const QString first = ac.notes.section('\n', 0, 0);
                return first.isEmpty() ? "-" : first;
            }
            default: return {};
        }
    }

    if (role == Qt::ForegroundRole && index.column() == ColFuelProfile && m_fuel[index.row()].estimate) {
        return ink(QColor("#c00000"));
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
