#pragma once

#include "domain/Models.h"
#include <QDialog>

class QLabel;
class QLineEdit;
class QDoubleSpinBox;
class QComboBox;
class QPushButton;
class QSpinBox;

namespace apron {

// Dispatch office & X-Plane live connection settings.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(const DispatchSettings& settings, QWidget* parent = nullptr);

    DispatchSettings settings() const;

private:
    void onAccept();
    void onBrowseXPlaneFolder();
    void onInstallPlugin();
    void refreshPluginStatus();

    DispatchSettings m_initial;
    QLineEdit* m_dispatcher = nullptr;
    QLineEdit* m_license = nullptr;
    QLineEdit* m_station = nullptr;

    QLineEdit* m_xplaneHost = nullptr;
    QDoubleSpinBox* m_landingFactor = nullptr;
    QSpinBox* m_xplanePort = nullptr;
    QLineEdit* m_xplaneFolder = nullptr;
    QLineEdit* m_charts = nullptr;
    QComboBox* m_loadUnit = nullptr;
    QComboBox* m_weightUnit = nullptr;
    QLabel* m_pluginStatus = nullptr;
    QPushButton* m_btnInstallPlugin = nullptr;
};

} // namespace apron
