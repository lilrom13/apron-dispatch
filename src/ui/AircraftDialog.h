#pragma once

#include "domain/AircraftSpec.h"
#include "domain/BurnHistory.h"
#include "domain/Models.h"
#include "domain/PerformanceTables.h"
#include <QDialog>
#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace apron {

class AircraftDialog : public QDialog {
    Q_OBJECT
public:
    // Fields left at 0 / "From file" take their value from the aircraft file of the type (domain/AircraftSpec.h):
    // the dialog shows that value, and saves 0 so a corrected aircraft file applies to the tail at once.
    explicit AircraftDialog(const std::optional<Aircraft>& initial, const QList<PerformanceTables>& tables = {},
                            QWidget* parent = nullptr, const BurnHistory& burn = {});
    Aircraft resultAircraft() const;
    void setSimAircraft(const SimAircraft& sim); // offers the weights of the aircraft loaded in X-Plane

private slots:
    void onAccept();

private:
    void applyAircraftToFields(const Aircraft& ac);
    const PerformanceTables* matchingTables() const;
    void refreshFileHints();  // status line, "From file: ..." texts and differences, as the type is typed
    void resetToAircraftFile();
    QList<QSpinBox*> overridableSpins() const;
    QWidget* buildWeightBalancePage();
    QWidget* buildLimitsMaintenancePage();
    QWidget* buildChecklistPage();
    QWidget* buildEmergencyPage();
    WeightBalanceSpec weightSpecFromFields() const;
    QList<MaintenanceItem> maintenanceFromTable() const;

    const QList<PerformanceTables> m_tables;
    QLabel* m_fileStatus = nullptr;
    QPushButton* m_btnReset = nullptr;
    QString m_existingId;
    QList<MaintenanceItem> m_initialMaintenance; // keeps ids of existing items
    QList<Defect> m_defects; // edited on the Maintenance tab
    AtcSettings m_atc;         // from other windows, kept as they are
    QString m_xplaneFile;

    QSpinBox* m_bow = nullptr;
    QDoubleSpinBox* m_bowArm = nullptr;
    QSpinBox* m_maxRamp = nullptr;
    QSpinBox* m_mtow = nullptr;
    QSpinBox* m_mlw = nullptr;
    QSpinBox* m_mzfw = nullptr;
    QDoubleSpinBox* m_fuelArm = nullptr;
    QTableWidget* m_stations = nullptr;
    QTableWidget* m_envelope = nullptr;
    QLabel* m_envelopeGraph = nullptr;
    QPushButton* m_fromSim = nullptr;
    QLabel* m_simNote = nullptr;
    SimAircraft m_sim;
    void takeFromSim();
    void showEnvelope();

    QSpinBox* m_maxXwind = nullptr;
    QSpinBox* m_maxTwind = nullptr;
    QDoubleSpinBox* m_baseHours = nullptr;
    QSpinBox* m_baseCycles = nullptr;
    QTableWidget* m_maintTable = nullptr;
    QPlainTextEdit* m_checklists = nullptr;
    QPlainTextEdit* m_emergencies = nullptr;

    QLineEdit* m_tail = nullptr;
    QLineEdit* m_icaoType = nullptr;
    QLineEdit* m_model = nullptr;
    QComboBox* m_category = nullptr;
    QLineEdit* m_homeBase = nullptr;
    QSpinBox* m_maxPax = nullptr;
    QSpinBox* m_maxPayload = nullptr;
    double m_payloadBeforeKg = 0.0; // a number that is not touched stays exact
    QSpinBox* m_cruise = nullptr;
    QSpinBox* m_range = nullptr;
    QSpinBox* m_minRwy = nullptr;

    QSpinBox* m_burnCorrection = nullptr;
    QSpinBox* m_charterPrice = nullptr;
    QSpinBox* m_hourlyCost = nullptr;
    QLabel* m_fuelInfo = nullptr; // where the fuel figures come from; red for an estimate

    QPlainTextEdit* m_notes = nullptr;
};

} // namespace apron
