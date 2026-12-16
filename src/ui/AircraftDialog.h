#pragma once

#include "domain/Models.h"
#include "domain/PerformanceTables.h"
#include <QDialog>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

class AircraftDialog : public QDialog {
    Q_OBJECT
public:
    // The weights of an aircraft can be filled in from the aircraft file for its type.
    explicit AircraftDialog(const std::optional<Aircraft>& initial, const QList<PerformanceTables>& tables = {},
                            QWidget* parent = nullptr);
    Aircraft resultAircraft() const;

private slots:
    void onImportLnmPerf();
    void onAccept();

private:
    void applyAircraftToFields(const Aircraft& ac);
    const PerformanceTables* matchingTables() const;
    void loadWeightsFromTables();
    QWidget* buildWeightBalancePage();
    QWidget* buildLimitsMaintenancePage();
    WeightBalanceSpec weightSpecFromFields() const;
    QList<MaintenanceItem> maintenanceFromTable() const;

    const QList<PerformanceTables> m_tables;
    QPushButton* m_btnWeights = nullptr;
    QString m_existingId;
    AircraftPerfProfile m_perf;
    QList<MaintenanceItem> m_initialMaintenance; // keeps ids of existing items

    QSpinBox* m_bow = nullptr;
    QDoubleSpinBox* m_bowArm = nullptr;
    QSpinBox* m_maxRamp = nullptr;
    QSpinBox* m_mtow = nullptr;
    QSpinBox* m_mlw = nullptr;
    QSpinBox* m_mzfw = nullptr;
    QDoubleSpinBox* m_fuelArm = nullptr;
    QTableWidget* m_stations = nullptr;
    QTableWidget* m_envelope = nullptr;

    QSpinBox* m_maxXwind = nullptr;
    QSpinBox* m_maxTwind = nullptr;
    QDoubleSpinBox* m_baseHours = nullptr;
    QSpinBox* m_baseCycles = nullptr;
    QTableWidget* m_maintTable = nullptr;

    QLineEdit* m_tail = nullptr;
    QLineEdit* m_icaoType = nullptr;
    QLineEdit* m_model = nullptr;
    QComboBox* m_category = nullptr;
    QLineEdit* m_homeBase = nullptr;
    QSpinBox* m_maxPax = nullptr;
    QSpinBox* m_maxPayload = nullptr;
    QSpinBox* m_cruise = nullptr;
    QSpinBox* m_range = nullptr;
    QSpinBox* m_minRwy = nullptr;

    QCheckBox* m_hasFuelProfile = nullptr;
    QDoubleSpinBox* m_usableFuel = nullptr;
    QDoubleSpinBox* m_cruiseFlow = nullptr;
    QDoubleSpinBox* m_taxiFuel = nullptr;
    QDoubleSpinBox* m_reserveFuel = nullptr;
    QDoubleSpinBox* m_contingencyPct = nullptr;
    QDoubleSpinBox* m_climbFlow = nullptr;
    QDoubleSpinBox* m_descentFlow = nullptr;

    QPlainTextEdit* m_notes = nullptr;
};

} // namespace apron
