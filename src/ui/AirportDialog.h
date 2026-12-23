#pragma once

#include "domain/Models.h"
#include "services/AirportsApiClient.h"
#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

class AirportDialog : public QDialog {
    Q_OBJECT
public:
    explicit AirportDialog(const std::optional<Airport>& initial, QWidget* parent = nullptr,
                           const QString& xplaneFolder = {});
    Airport resultAirport() const;

private slots:
    void onLookupIcao();
    void onLookupSucceeded(const Airport& apt);
    void onLookupFailed(const QString& error);
    void onAccept();

private:
    AirportsApiClient* m_api = nullptr;
    QString m_existingId;

    QLineEdit* m_icao = nullptr;
    QLineEdit* m_iata = nullptr;
    QPushButton* m_btnLookup = nullptr;
    QLabel* m_lookupStatus = nullptr;

    QLineEdit* m_name = nullptr;
    QComboBox* m_airportType = nullptr;
    QLineEdit* m_city = nullptr;
    QLineEdit* m_region = nullptr;
    QLineEdit* m_country = nullptr;
    QLineEdit* m_countryCode = nullptr;
    QLineEdit* m_continent = nullptr;

    QDoubleSpinBox* m_lat = nullptr;
    QDoubleSpinBox* m_lon = nullptr;
    QCheckBox* m_hasElev = nullptr;
    QSpinBox* m_elev = nullptr;
    QCheckBox* m_hasRwy = nullptr;
    QSpinBox* m_rwy = nullptr;
    QLineEdit* m_fbo = nullptr;
    QDoubleSpinBox* m_fuelPrice = nullptr;
    QPlainTextEdit* m_notes = nullptr;
    QLineEdit* m_timeZone = nullptr;
    QLineEdit* m_openingHours = nullptr;
    void showGuessedZone();
    QTableWidget* m_runways = nullptr;
    QList<Runway> m_initialRunways; // keeps fields the table does not show
    QTableWidget* m_parking = nullptr;
    QList<ParkingSpot> m_initialParking;
    QList<RadioFrequency> m_frequencies; // from X-Plane, not edited here
    QList<LandingAid> m_landingAids;
    QList<AirportNotice> m_notices; // have a window of their own
    QLabel* m_radio = nullptr;
    void showRadio();
    QString m_xplaneFolder;

    QList<Runway> runwaysFromTable() const;
    QList<ParkingSpot> parkingFromTable() const;
    void populateParkingTable(const QList<ParkingSpot>& spots);
};

} // namespace apron
