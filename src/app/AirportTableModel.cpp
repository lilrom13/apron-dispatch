#include "AirportTableModel.h"
#include "domain/RunwayPlanning.h"
#include "domain/AviationCalc.h"
#include "domain/Language.h"

#include <QFont>

namespace apron {

namespace {
QFont aptMonoFont(bool bold = false) {
    QFont f("Courier New", 10);
    f.setBold(bold);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}
} // namespace

AirportTableModel::AirportTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void AirportTableModel::setAirports(const QList<Airport>& airports) {
    beginResetModel();
    m_airports = airports;
    endResetModel();
}

int AirportTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_airports.size();
}

int AirportTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColCount;
}

QVariant AirportTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case ColIcao: return "ICAO";
        case ColIata: return "IATA";
        case ColName: return tl("AIRPORT NAME");
        case ColType: return "TYPE";
        case ColCity: return tl("CITY / REGION");
        case ColCountry: return tl("COUNTRY");
        case ColLat: return "LATITUDE";
        case ColLon: return "LONGITUDE";
        case ColElev: return tl("ELEV (FT)");
        case ColRunway: return tl("MAX RWY (FT)");
        case ColFbo: return tl("PREFERRED FBO");
        case ColNotes: return "NOTES";
        default: return {};
    }
}

QVariant AirportTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_airports.size()) return {};
    const Airport& a = m_airports[index.row()];

    if (role == AirportIdRole) return a.id;
    if (role == SearchHaystackRole) {
        return (a.icao + " " + a.iata + " " + a.name + " " + a.city + " " +
                a.regionName + " " + a.country + " " + a.countryCode + " " +
                a.airportType + " " + airportTypeLabel(a.airportType) + " " + a.fboName + " " + a.notes).toLower();
    }

    if (role == SortValueRole) {
        switch (index.column()) {
            case ColIcao: return a.icao;
            case ColIata: return a.iata;
            case ColName: return a.name;
            case ColType: return a.airportType;
            case ColCity: return a.city;
            case ColCountry: return a.country;
            case ColLat: return a.latitude;
            case ColLon: return a.longitude;
            case ColElev: return a.elevationFt.value_or(-99999);
            case ColRunway: return longestRunwayFt(a).value_or(-1);
            case ColFbo: return a.fboName;
            case ColNotes: return a.notes;
            default: return {};
        }
    }

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case ColIcao: return a.icao;
            case ColIata: return a.iata.isEmpty() ? "-" : a.iata;
            case ColName: return a.name;
            case ColType: return a.airportType.isEmpty() ? "-" : airportTypeLabel(a.airportType);
            case ColCity: return a.city.isEmpty() ? (a.regionName.isEmpty() ? "-" : a.regionName) : a.city;
            case ColCountry:
                return a.countryCode.isEmpty()
                    ? a.country
                    : QString("%1 [%2]").arg(a.country, a.countryCode);
            case ColLat: return formatCoordinate(a.latitude, true);
            case ColLon: return formatCoordinate(a.longitude, false);
            case ColElev: return a.elevationFt.has_value() ? QString::number(*a.elevationFt) : "-";
            case ColRunway: {
                const auto longest = longestRunwayFt(a);
                if (!longest.has_value()) return "-";
                return a.runways.isEmpty() ? QString("%1 *").arg(*longest)
                                           : QString("%1 (%2)").arg(*longest).arg(a.runways.size());
            }
            case ColFbo: return a.fboName.isEmpty() ? "-" : a.fboName;
            case ColNotes: return a.notes.isEmpty() ? "-" : a.notes;
            default: return {};
        }
    }

    if (role == Qt::ToolTipRole && index.column() == ColRunway) {
        if (a.runways.isEmpty()) {
            return a.longestRunwayFt.has_value()
                ? tl("Manual value: no runway list. Import OurAirports runways for runway-specific checks.")
                : tl("No runway data. Import OurAirports runways (Airports Directory).");
        }
        QStringList lines;
        for (const auto& r : a.runways) {
            lines << QString("%1/%2  %3 x %4 ft  %5%6")
                         .arg(r.leIdent, r.heIdent).arg(r.lengthFt).arg(r.widthFt)
                         .arg(r.surface, r.closed ? tl("  CLOSED") : "");
        }
        return lines.join("\n");
    }

    if (role == Qt::FontRole) {
        if (index.column() == ColIcao) return aptMonoFont(true);
        if (index.column() == ColIata || index.column() == ColType ||
            index.column() == ColLat || index.column() == ColLon ||
            index.column() == ColElev || index.column() == ColRunway) {
            return aptMonoFont(false);
        }
    }

    return {};
}

} // namespace apron
