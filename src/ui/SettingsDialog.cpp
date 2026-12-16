#include "SettingsDialog.h"
#include "services/XPlaneWeatherReader.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QVBoxLayout>

namespace apron {

SettingsDialog::SettingsDialog(const DispatchSettings& settings, QWidget* parent)
    : QDialog(parent), m_initial(settings) {
    setWindowTitle("Dispatch & Simulator Settings");
    resize(540, 420);

    auto* root = new QVBoxLayout(this);

    auto* dispBox = new QGroupBox("Dispatch Office", this);
    auto* df = new QFormLayout(dispBox);
    m_dispatcher = new QLineEdit(settings.dispatcherName, dispBox);
    m_dispatcher->setPlaceholderText("Name printed on the sign-off block");
    m_license = new QLineEdit(settings.dispatcherLicense, dispBox);
    m_license->setPlaceholderText("e.g. FDL-FR-48219");
    m_station = new QLineEdit(settings.stationId, dispBox);
    m_station->setPlaceholderText("e.g. LFPB-OPS-01");
    df->addRow("Dispatcher Name *:", m_dispatcher);
    df->addRow("Dispatcher Licence:", m_license);
    m_landingFactor = new QDoubleSpinBox(dispBox);
    m_landingFactor->setRange(1.0, 3.0);
    m_landingFactor->setSingleStep(0.01);
    m_landingFactor->setPrefix("x ");
    m_landingFactor->setValue(settings.landingFactor);
    m_landingFactor->setToolTip("Runway needed at the planning stage = landing distance x this factor. "
                                "1.67 is the rule for commercial flights with jets, 1.43 for turboprops, 1.00 without a margin.");
    df->addRow("Station ID:", m_station);
    df->addRow("Landing Planning Factor:", m_landingFactor);
    root->addWidget(dispBox);

    auto* xpBox = new QGroupBox("X-Plane Live Flight && Weather Link", this);
    auto* xf = new QFormLayout(xpBox);
    m_xplaneHost = new QLineEdit(settings.xplaneHost.isEmpty() ? "127.0.0.1" : settings.xplaneHost, xpBox);
    m_xplaneHost->setPlaceholderText("127.0.0.1");
    m_xplanePort = new QSpinBox(xpBox);
    m_xplanePort->setRange(1024, 65535);
    m_xplanePort->setValue(settings.xplaneUdpPort > 0 ? settings.xplaneUdpPort : 49000);

    auto* folderRow = new QHBoxLayout();
    m_xplaneFolder = new QLineEdit(settings.xplaneFolder, xpBox);
    const QString detected = XPlaneWeatherReader::detectXPlaneFolder();
    m_xplaneFolder->setPlaceholderText(detected.isEmpty()
                                           ? "Optional: X-Plane 12 root folder for Output/real weather METARs"
                                           : "Auto-detected: " + detected);
    auto* btnBrowse = new QPushButton("Browse...", xpBox);
    connect(btnBrowse, &QPushButton::clicked, this, &SettingsDialog::onBrowseXPlaneFolder);
    folderRow->addWidget(m_xplaneFolder, 1);
    folderRow->addWidget(btnBrowse);

    xf->addRow("X-Plane Host / IP:", m_xplaneHost);
    xf->addRow("X-Plane UDP Port:", m_xplanePort);
    xf->addRow("X-Plane Folder:", folderRow);
    root->addWidget(xpBox);

    auto* note = new QLabel(
        "Briefing and releasing a mission records the dispatcher above. "
        "X-Plane UDP (default port 49000) streams live flight telemetry and weather radar with no plugin required.",
        this);
    note->setWordWrap(true);
    note->setStyleSheet("color:#444444;");
    root->addWidget(note);
    root->addStretch();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

void SettingsDialog::onBrowseXPlaneFolder() {
    const QString startDir = !m_xplaneFolder->text().trimmed().isEmpty()
        ? m_xplaneFolder->text().trimmed()
        : XPlaneWeatherReader::detectXPlaneFolder();
    const QString dir = QFileDialog::getExistingDirectory(this, "Select X-Plane 12 Root Folder", startDir);
    if (!dir.isEmpty()) {
        m_xplaneFolder->setText(dir);
    }
}

void SettingsDialog::onAccept() {
    if (m_dispatcher->text().trimmed().isEmpty()) {
        const auto ans = QMessageBox::question(
            this, "No Dispatcher",
            "Without a dispatcher name, missions cannot be briefed or released. Save anyway?",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ans != QMessageBox::Yes) return;
    }
    accept();
}

DispatchSettings SettingsDialog::settings() const {
    DispatchSettings s = m_initial;
    s.dispatcherName = m_dispatcher->text().trimmed();
    s.dispatcherLicense = m_license->text().trimmed();
    s.stationId = m_station->text().trimmed().toUpper();
    s.landingFactor = m_landingFactor->value();
    const QString host = m_xplaneHost->text().trimmed();
    s.xplaneHost = host.isEmpty() ? QStringLiteral("127.0.0.1") : host;
    s.xplaneUdpPort = m_xplanePort->value();
    s.xplaneFolder = m_xplaneFolder->text().trimmed();
    return s;
}

} // namespace apron
