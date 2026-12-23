#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"
#include "services/SimBriefImport.h"
#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableView;

namespace apron {

// The airport an airport field means by what was typed: a whole label, else an ICAO or IATA code, else the
// first label that starts with it, else the first that contains it (name, city). -1 when none.
int matchTypedAirport(const QStringList& labels, const QString& typed);

class DispatchController;
class FlightWeatherMapWidget;
class PassengerTableModel;
class WeatherLayerPicker;

// In two steps: the details of the flight, then its weather and route next to a map.
class MissionDialog : public QDialog {
    Q_OBJECT
public:
    // pendingAirports: airports from a Little Navmap plan that are not in the directory yet
    // (ids start with kPendingAirportPrefix). They are saved only with the mission.
    MissionDialog(
        const std::optional<Mission>& initial,
        DispatchController* controller,
        const QList<Airport>& pendingAirports = {},
        QWidget* parent = nullptr
    );

    Mission resultMission() const;
    QList<Airport> resultPendingAirports() const { return m_pendingAirports; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void defaultCaptainSaved(const QString& captainPic);

private slots:
    void onLoadLnmPlan();
    void onClearLnmPlan();
    void onFetchWeather();          // X-Plane's weather (its files when it does not answer)
    void onFetchRealWorldWeather(); // aviationweather.gov, now
    void onPlanInLittleNavmap();
    void onPlanInSimBrief();
    void onGetSimBriefPlan();
    void addPassengerRow();
    void addRandomPassenger();
    void importPassengers();
    void removeSelectedPassengerRow();
    void syncBaggageFromPassengers();
    void randomizeDispatchDetails();
    void updateLiveSummary();
    void onGoToPlanning();
    void onAccept();

private:
    const Airport* findAirport(const QString& id) const;
    const Airport* findAirportByIcao(const QString& icao) const;
    int ensureAirportInCombos(const RouteWaypoint& wp);
    int addPendingAirport(Airport created);
    void suggestAlternates();
    void updateRouteBanner();
    void takeOwnRoute(const QString& typed); // empty = find one
    // Saves the form as it is and keeps it open (weather belongs to a saved mission). False when it cannot.
    bool saveInPlace();
    void applySimBriefPlan(const SimBriefPlan& plan);
    void showPlanState(const QString& text);
    void selectRunway(QComboBox* combo, const QString& ident);

    QWidget* buildIdentificationGroup(QWidget* parent);
    QWidget* buildPassengerGroup(QWidget* parent);
    QWidget* buildLoadGroup(QWidget* parent);
    QWidget* buildCrewGroup(QWidget* parent);
    QWidget* buildWeatherGroup(QWidget* parent);
    QWidget* buildRoutingGroup(QWidget* parent);
    QWidget* buildFuelGroup(QWidget* parent);
    void showFuel(const MissionMetrics& metrics, const Airport* alternate);
    QWidget* buildMapPanel(QWidget* parent);
    void showPage(int page);
    bool detailsAreComplete(); // says what is missing
    void fetchWeatherFrom(bool realWorld);
    void updateWeatherSection(const Mission& preview, const MissionInputs& inputs, const MissionMetrics& met);
    void updateMap(const Mission& preview, const MissionInputs& inputs, const MissionMetrics& met);
    QLayout* buildFooter();
    void showMission(const Mission& m);
    void connectInputs();
    void sizeToContent(const QSize& content);
    void setPayloadEnabled(bool on);
    bool isNew() const;
    const Aircraft* findAircraft(const QString& id) const;
    MissionInputs previewInputs(const Mission& m) const;
    void compareTimes();
    void refillSurfaceCombos(const PerformanceTables* tables, const QString& departure, const QString& arrival);
    void refillFlapCombos(const PerformanceTables* tables, const QString& takeoff, const QString& landing);
    void refillRunwayCombo(QComboBox* combo, const Airport* apt, const QString& keepIdent);
    void refillParkingCombo(QComboBox* combo, const Airport* apt, const QString& keepName);
    void onLoadXPlaneParkingForMission();

    DispatchController* m_controller = nullptr;
    QList<Airport> m_airports;
    QList<Aircraft> m_aircraft;
    QList<Airport> m_pendingAirports;
    std::optional<Mission> m_initial; // carries fields the dialog does not edit
    QString m_existingId;
    ProposedRoute m_proposedRoute;

    bool m_editsExisting = false; // else a new mission, also after its weather was fetched (which saves it)
    QStackedWidget* m_pages = nullptr;
    QPushButton* m_btnBack = nullptr;
    QPushButton* m_btnNext = nullptr;
    QPushButton* m_btnGenerate = nullptr;
    FlightWeatherMapWidget* m_map = nullptr;
    WeatherLayerPicker* m_layerPicker = nullptr;

    QLabel* m_summaryBanner = nullptr;
    QLabel* m_alertBanner = nullptr;

    QLineEdit* m_code = nullptr;
    QComboBox* m_type = nullptr;
    QComboBox* m_status = nullptr;
    QLineEdit* m_title = nullptr;
    QComboBox* m_depAirport = nullptr;
    QComboBox* m_arrAirport = nullptr;
    QComboBox* m_altAirport = nullptr;
    QPushButton* m_btnAlternates = nullptr;
    QComboBox* m_depRunway = nullptr;
    QComboBox* m_arrRunway = nullptr;
    QComboBox* m_depParking = nullptr;
    QComboBox* m_arrParking = nullptr;
    QPushButton* m_btnLoadParking = nullptr;
    QLabel* m_performanceInfo = nullptr;
    QComboBox* m_depSurface = nullptr; // runway surface
    QComboBox* m_arrSurface = nullptr;
    QComboBox* m_takeoffFlaps = nullptr;
    QComboBox* m_landingFlaps = nullptr;
    QCheckBox* m_antiIce = nullptr;
    QLabel* m_runwayInfo = nullptr;
    QPushButton* m_btnLoadLnm = nullptr;
    QPushButton* m_btnClearLnm = nullptr;
    QLabel* m_planState = nullptr;     // what Little Navmap and SimBrief did
    QPushButton* m_btnWxXPlane = nullptr;
    QPushButton* m_btnWxReal = nullptr;
    QLabel* m_wxStatus = nullptr;
    QLabel* m_wxSource = nullptr;
    QLabel* m_wxStations = nullptr;
    QLabel* m_wxHazards = nullptr;
    QLabel* m_wxLevel = nullptr;
    QLabel* m_routeSummary = nullptr;
    QLineEdit* m_routeText = nullptr;
    QDateTimeEdit* m_etd = nullptr;
    QLabel* m_localTimes = nullptr;
    QComboBox* m_aircraftCombo = nullptr;
    QSpinBox* m_eteOverride = nullptr;

    PassengerTableModel* m_paxModel = nullptr;
    QTableView* m_paxView = nullptr;
    QLineEdit* m_paxNotes = nullptr;

    QCheckBox* m_hasPayload = nullptr;
    QLineEdit* m_payloadDesc = nullptr;
    QSpinBox* m_payloadWeight = nullptr;
    QCheckBox* m_autoSumBaggage = nullptr;
    QSpinBox* m_baggageWeight = nullptr;
    QLineEdit* m_specialHandling = nullptr;
    QLabel* m_loadLine = nullptr;
    QLabel* m_fuelBasis = nullptr;
    QLabel* m_fuelTotal = nullptr;
    QLabel* m_fuelParts = nullptr;
    QSpinBox* m_price = nullptr;    // these two only when the airline counts its money
    QLabel* m_moneyLine = nullptr;
    QLabel* m_uplift = nullptr;
    QLabel* m_towLine = nullptr;
    QSpinBox* m_extraFuel = nullptr;
    int m_extraFuelBefore = 0; // in pounds, as the form opened
    QLabel* m_wbLine = nullptr;
    QLabel* m_loadingGraph = nullptr;

    QComboBox* m_captain = nullptr;
    QComboBox* m_firstOfficer = nullptr;
    QLineEdit* m_depFbo = nullptr;
    void suggestTerminals(QLineEdit* field, const Airport* airport);
    QLineEdit* m_arrFbo = nullptr;
    QLineEdit* m_catering = nullptr;
    QLineEdit* m_groundTrans = nullptr;
    QPlainTextEdit* m_opsNotes = nullptr;
    QPushButton* m_btnTables = nullptr;
};

} // namespace apron
