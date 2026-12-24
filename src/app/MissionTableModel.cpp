#include "MissionTableModel.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/Language.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <algorithm>

namespace apron {

namespace {
QFont tableMonoFont(bool bold = false) {
    QFont f("Courier New", 10);
    f.setBold(bold);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}
} // namespace

MissionTableModel::MissionTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void MissionTableModel::setDataSnapshot(const AppData& data, const QHash<QString, MissionMetrics>& metrics) {
    beginResetModel();
    m_data = data;
    m_metrics = metrics;
    m_airportIndex.clear();
    m_aircraftIndex.clear();
    for (int i = 0; i < m_data.airports.size(); ++i) m_airportIndex.insert(m_data.airports[i].id, i);
    for (int i = 0; i < m_data.aircraft.size(); ++i) m_aircraftIndex.insert(m_data.aircraft[i].id, i);
    QHash<QString, QStringList> trips; // by departure time, without cancelled ones
    QList<const Mission*> byTime;
    for (const Mission& m : m_data.missions) {
        if (m.status != MissionStatus::Cancelled) byTime.append(&m);
    }
    std::stable_sort(byTime.begin(), byTime.end(), [](const Mission* a, const Mission* b) { return a->departureDateTimeUtc < b->departureDateTimeUtc; });
    for (const Mission* m : byTime) trips[tripKey(*m)].append(m->id);
    m_tripPlace.clear();
    for (const QStringList& ids : trips) {
        for (int i = 0; ids.size() > 1 && i < ids.size(); ++i) m_tripPlace.insert(ids[i], QString("%1/%2").arg(i + 1).arg(ids.size()));
    }
    endResetModel();
}

const MissionMetrics& MissionTableModel::metricsAt(int row) const {
    const auto it = m_metrics.constFind(m_data.missions[row].id);
    return it == m_metrics.constEnd() ? m_emptyMetrics : it.value();
}

int MissionTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_data.missions.size();
}

int MissionTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColCount;
}

QString MissionTableModel::missionIdAt(int row) const {
    if (row < 0 || row >= m_data.missions.size()) return {};
    return m_data.missions[row].id;
}

const Airport* MissionTableModel::findAirport(const QString& id) const {
    const int i = m_airportIndex.value(id, -1);
    return i >= 0 ? &m_data.airports[i] : nullptr;
}

const Aircraft* MissionTableModel::findAircraft(const QString& id) const {
    const int i = m_aircraftIndex.value(id, -1);
    return i >= 0 ? &m_data.aircraft[i] : nullptr;
}

QVariant MissionTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case ColCode: return tl("MISSION ID");
        case ColStatus: return tl("STATUS");
        case ColType: return "TYPE";
        case ColDep: return "DEP";
        case ColArr: return "ARR";
        case ColAlt: return "ALT";
        case ColEtd: return "ETD (UTC)";
        case ColEta: return "ETA (UTC)";
        case ColDist: return "DIST";
        case ColEte: return "ETE";
        case ColAircraft: return tl("AIRCRAFT");
        case ColPax: return "PAX";
        case ColPayload: return tl("PAYLOAD");
        case ColFlags: return tl("FLAGS");
        case ColTitle: return tl("TITLE / REF");
        default: return {};
    }
}

QVariant MissionTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_data.missions.size()) return {};

    const Mission& m = m_data.missions[index.row()];
    const Airport* dep = findAirport(m.departureAirportId);
    const Airport* arr = findAirport(m.arrivalAirportId);
    const Airport* alt = findAirport(m.alternateAirportId);
    const Aircraft* ac = findAircraft(m.aircraftId);

    const QString status = toString(m.status);
    if (role == MissionIdRole) return m.id;
    if (role == StatusRole) return status;
    if (role == HasPayloadRole) return m.payload.hasPayload;
    if (role == HasTablesRole) return metricsAt(index.row()).hasPerformanceTables;

    if (role == SearchHaystackRole) {
        QString hay = m.missionCode + " " + m.title + " " + m.flightType + " " + tl(m.flightType) + " " +
                      status + " " + tl(status) + " " + m.payload.description + " " + m.proposedRoute.routeString;
        if (dep) hay += " " + dep->icao + " " + dep->city + " " + dep->name;
        if (arr) hay += " " + arr->icao + " " + arr->city + " " + arr->name;
        if (alt) hay += " " + alt->icao + " " + alt->city;
        if (ac) hay += " " + ac->tailNumber + " " + ac->model + " " + ac->icaoType;
        for (const auto& p : m.passengers) hay += " " + p.fullName;
        return hay.toLower();
    }

    const MissionMetrics& met = metricsAt(index.row());
    const int dangers = met.countAlerts(AlertLevel::Danger);
    const int warnings = met.countAlerts(AlertLevel::Warning);
    const bool hasAlert = dangers + warnings > 0;

    if (role == Qt::ToolTipRole) {
        if (index.column() == ColFlags && !met.alerts.isEmpty()) {
            QStringList lines;
            for (const auto& a : met.alerts) {
                const QString lvl = a.level == AlertLevel::Danger ? "DANGER"
                                  : a.level == AlertLevel::Warning ? tl("WARN") : "INFO";
                lines << QString("[%1] %2").arg(lvl, a.title);
            }
            return lines.join("\n");
        }
        if (index.column() == ColDist) {
            return met.distanceFromRoute ? tl("Little Navmap route distance (great circle %1 NM)").arg(met.greatCircleNm)
                                         : tl("Great-circle distance");
        }
        return {};
    }

    if (role == SortValueRole) {
        switch (index.column()) {
            case ColCode: return m.missionCode;
            case ColStatus: return static_cast<int>(m.status);
            case ColType: return tl(m.flightType);
            case ColDep: return dep ? dep->icao : "ZZZZ";
            case ColArr: return arr ? arr->icao : "ZZZZ";
            case ColAlt: return alt ? alt->icao : "ZZZZ";
            case ColEtd: return m.departureDateTimeUtc;
            case ColEta: return met.etaUtc.isValid() ? met.etaUtc.toUTC().toString(Qt::ISODate) : QString{};
            case ColDist: return met.distanceNm;
            case ColEte: return met.estimatedMinutes;
            case ColAircraft: return ac ? ac->tailNumber : "ZZZZ";
            case ColPax: return met.paxCount;
            case ColPayload: return met.cargoWeightKg;
            case ColFlags: return dangers * 100 + warnings;
            case ColTitle: return m.title;
            default: return {};
        }
    }

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColCode: return m.missionCode;
            case ColStatus: return tl(status).toUpper();
            case ColType: return tl(m.flightType);
            case ColDep: return dep ? dep->icao : "----";
            case ColArr: return arr ? arr->icao : "----";
            case ColAlt: return alt ? alt->icao : "-";
            case ColEtd: return formatUtcDateTime(m.departureDateTimeUtc);
            case ColEta: return formatUtcTimeOnly(met.etaUtc);
            case ColDist: return QString("%1 NM%2").arg(met.distanceNm).arg(met.distanceFromRoute ? " R" : "");
            case ColEte: return formatDuration(met.estimatedMinutes);
            case ColAircraft: return ac ? ac->tailNumber : tl("UNASSIGNED");
            case ColPax: return QString::number(met.paxCount);
            case ColPayload:
                return m.payload.hasPayload ? tl("YES ") + loadText(met.cargoWeightKg).toUpper() : tl("NO");
            case ColFlags:
                if (dangers > 0) return QString("DANGER %1").arg(dangers + warnings);
                if (warnings > 0) return tl("WARN %1").arg(warnings);
                return "OK";
            case ColTitle: {
                const QString leg = m_tripPlace.value(m.id);
                if (leg.isEmpty()) return m.title.isEmpty() ? "-" : m.title;
                return tl("Leg %1  %2").arg(leg, m.title).trimmed();
            }
            default: return {};
        }
    }

    if (role == Qt::FontRole) {
        switch (index.column()) {
            case ColCode:
            case ColStatus:
            case ColDep:
            case ColArr:
                return tableMonoFont(true);
            case ColAlt:
            case ColEtd:
            case ColEta:
            case ColDist:
            case ColEte:
            case ColAircraft:
            case ColPax:
                return tableMonoFont(false);
            case ColPayload:
                return tableMonoFont(m.payload.hasPayload);
            case ColFlags:
                return tableMonoFont(hasAlert);
            default:
                return {};
        }
    }

    if (role == Qt::ForegroundRole) {
        if (index.column() == ColStatus) {
            if (m.status == MissionStatus::Briefed) return QBrush(ink(QColor("#0a246a")));
            if (m.status == MissionStatus::Released || m.status == MissionStatus::InFlight) return QBrush(ink(QColor("#005c1c")));
            if (m.status == MissionStatus::Completed) return QBrush(ink(QColor("#505050")));
            if (m.status == MissionStatus::Cancelled) return QBrush(ink(QColor("#900000")));
        } else if (index.column() == ColPayload && m.payload.hasPayload) {
            return QBrush(ink(QColor("#5a4500")));
        } else if (index.column() == ColFlags && hasAlert) {
            return QBrush(ink(QColor(dangers > 0 ? "#900000" : "#7a4b00")));
        }
    }

    if (role == Qt::BackgroundRole) {
        if (index.column() == ColPayload && m.payload.hasPayload) {
            return QBrush(paper(QColor("#ffffcc")));
        }
        if (index.column() == ColFlags && hasAlert) {
            return QBrush(paper(QColor(dangers > 0 ? "#ffe4e4" : "#fff4d6")));
        }
        if (index.column() == ColStatus && m.status == MissionStatus::Released) {
            return QBrush(paper(QColor("#e6f4ea")));
        }
    }

    return {};
}

} // namespace apron
