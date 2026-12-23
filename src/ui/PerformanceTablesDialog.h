#pragma once

#include "domain/AviationCalc.h"
#include "domain/Models.h"
#include "domain/PerformanceTables.h"
#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QGroupBox;
class QLabel;
class QSpinBox;
class QTabWidget;
class QTableWidget;

namespace apron {

/**
 * The performance tables of the mission's aircraft, with the rows for the mission marked and its takeoff and flight
 * profile worked out. Every condition can be changed to see its effect; nothing is written back to the mission.
 */
class PerformanceTablesDialog : public QDialog {
    Q_OBJECT
public:
    // inputs.ac and inputs.tables must be set.
    PerformanceTablesDialog(
        const Mission& mission,
        const MissionInputs& inputs,
        const MissionMetrics& metrics,
        QWidget* parent = nullptr
    );

private slots:
    void recalculate();

private:
    QWidget* buildControls(const Mission& mission, const MissionMetrics& metrics);
    QGroupBox* buildSummary();
    void buildTables();
    RunwayState takeoffState() const;
    RunwayState landingState() const;
    void showTakeoff();
    void showLanding();
    void showProfile();
    void fillRunwayTable();
    void fillLevelTable();
    void fillGradientTable();
    void fillTakeoffTable();
    void fillLandingTable();
    void fillClimbTable();
    void fillCruiseTable();
    void fillDescentTable();
    void fillHoldingTable();

    const PerformanceTables m_perf;
    const Aircraft m_aircraft;
    const WeightBalanceSpec m_weights;
    const double m_landingFactor;
    std::optional<Airport> m_dep;
    std::optional<Airport> m_arr;
    const WeatherBriefing m_weather;
    int m_payloadLbs = 0;
    int m_distanceNm = 0;
    int m_altDistanceNm = 0;
    int m_altFuelLbs = 0;
    int m_extraFuelLbs = 0;
    bool m_fromRoute = false;
    QString m_depRunwayLabel;
    QString m_arrRunwayLabel;
    QString m_depIcao;
    QString m_arrIcao;
    QString m_altIcao;

    QComboBox* m_altCombo = nullptr;
    QSpinBox* m_towSpin = nullptr;
    QComboBox* m_cruiseMode = nullptr;
    QComboBox* m_descentMode = nullptr;
    QSpinBox* m_depPaSpin = nullptr;
    QSpinBox* m_oatSpin = nullptr;
    QComboBox* m_flapsCombo = nullptr;
    QCheckBox* m_antiIce = nullptr;
    // A runway: its length, wind (negative = tailwind), slope and surface
    struct RunwayFields {
        QSpinBox* length = nullptr;
        QSpinBox* wind = nullptr;
        QDoubleSpinBox* slope = nullptr;
        QComboBox* surface = nullptr;
    };
    RunwayFields runwayFields(QGroupBox* box, QGridLayout* grid, int firstRow, const QString& phase, const RunwayPlan& plan,
                              const std::optional<Airport>& airport, const QString& surface);
    static RunwayState stateOf(const RunwayFields& fields);
    RunwayFields m_depFields;
    RunwayFields m_arrFields;
    RouteForecast m_forecast; // of the mission; empty without one
    QSpinBox* m_enrouteWind = nullptr;
    QSpinBox* m_ldwSpin = nullptr; // null when the file has no landing table, as the next three
    QSpinBox* m_arrPaSpin = nullptr;
    QSpinBox* m_arrOatSpin = nullptr;
    QComboBox* m_landingFlaps = nullptr;

    QLabel* m_summaryTakeoff = nullptr;
    QLabel* m_summaryLimits = nullptr;
    QLabel* m_summaryLanding = nullptr;
    QLabel* m_summaryLine1 = nullptr;
    QLabel* m_summaryLine2 = nullptr;
    QLabel* m_summaryLine3 = nullptr;
    QLabel* m_summaryPoints = nullptr;

    QTabWidget* m_tabs = nullptr;
    QTableWidget* m_takeoffTable = nullptr; // null when the aircraft file has no such table, as the others
    QTableWidget* m_runwayTable = nullptr;
    QTableWidget* m_levelTable = nullptr;
    QTableWidget* m_gradientTable = nullptr;
    QTableWidget* m_landingTable = nullptr;
    QTableWidget* m_climbTable = nullptr;
    QTableWidget* m_cruiseTable = nullptr;
    QTableWidget* m_descentTable = nullptr;
    QTableWidget* m_holdingTable = nullptr;
};

} // namespace apron
