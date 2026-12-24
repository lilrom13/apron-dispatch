#include "SettingsDialog.h"
#include "app/Theme.h"
#include "domain/ChartLink.h"
#include "services/PluginInstaller.h"
#include "services/XPlaneWeatherReader.h"
#include "domain/Language.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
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
    setWindowTitle(tl("Dispatch & Simulator Settings"));
    resize(560, 450);

    auto* root = new QVBoxLayout(this);

    auto* dispBox = new QGroupBox(tl("Dispatch Office"), this);
    auto* df = new QFormLayout(dispBox);
    m_dispatcher = new QLineEdit(settings.dispatcherName, dispBox);
    m_dispatcher->setPlaceholderText(tl("Name printed on the sign-off block"));
    m_license = new QLineEdit(settings.dispatcherLicense, dispBox);
    m_license->setPlaceholderText(tl("e.g. FDL-FR-48219"));
    m_station = new QLineEdit(settings.stationId, dispBox);
    m_station->setPlaceholderText(tl("e.g. LFPB-OPS-01"));
    df->addRow(tl("Dispatcher Name *:"), m_dispatcher);
    df->addRow(tl("Dispatcher Licence:"), m_license);
    m_landingFactor = new QDoubleSpinBox(dispBox);
    m_landingFactor->setRange(1.0, 3.0);
    m_landingFactor->setSingleStep(0.01);
    m_landingFactor->setPrefix("x ");
    m_landingFactor->setValue(settings.landingFactor);
    m_landingFactor->setToolTip(tl("Runway needed at the planning stage = landing distance x this factor. "
                                "1.67 is the rule for commercial flights with jets, 1.43 for turboprops, 1.00 without a margin."));
    df->addRow(tl("Station ID:"), m_station);
    df->addRow(tl("Landing Planning Factor:"), m_landingFactor);
    m_charts = new QLineEdit(settings.chartWebsite, dispBox);
    m_charts->setPlaceholderText(tl("None"));
    m_charts->setToolTip(tl("The page with the charts of an airport. {icao} stands for its code, for example https://chartfox.org/{icao}\n"
                         "The briefing and the tablet page link to it."));
    df->addRow(tl("Chart Website:"), m_charts);
    m_loadUnit = new QComboBox(dispBox);
    m_loadUnit->addItems({tl("Kilograms"), tl("Pounds")});
    m_loadUnit->setCurrentIndex(settings.loadsInPounds ? 1 : 0);
    m_loadUnit->setToolTip(tl("Passengers, bags, cargo and the payload of the aircraft"));
    df->addRow(tl("Loads in:"), m_loadUnit);
    m_weightUnit = new QComboBox(dispBox);
    m_weightUnit->addItems({tl("Pounds"), tl("Kilograms")});
    m_weightUnit->setCurrentIndex(settings.weightsInKilograms ? 1 : 0);
    m_weightUnit->setToolTip(tl("The fuel of a flight, its takeoff and landing weight. The Fleet Registry and the aircraft files stay in pounds."));
    df->addRow(tl("Fuel and Weights in:"), m_weightUnit);
    root->addWidget(dispBox);

    auto* xpBox = new QGroupBox(tl("X-Plane Live Flight && Weather Link"), this);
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
                                           ? tl("Optional: X-Plane 12 root folder for Output/real weather METARs")
                                           : tl("Auto-detected: ") + detected);
    auto* btnBrowse = new QPushButton(tl("Browse..."), xpBox);
    connect(btnBrowse, &QPushButton::clicked, this, &SettingsDialog::onBrowseXPlaneFolder);
    folderRow->addWidget(m_xplaneFolder, 1);
    folderRow->addWidget(btnBrowse);

    xf->addRow(tl("X-Plane Host / IP:"), m_xplaneHost);
    xf->addRow(tl("X-Plane UDP Port:"), m_xplanePort);
    xf->addRow(tl("X-Plane Folder:"), folderRow);

    auto* pluginRow = new QHBoxLayout();
    m_pluginStatus = new QLabel(xpBox);
    m_pluginStatus->setTextFormat(Qt::PlainText);
    m_btnInstallPlugin = new QPushButton(tl("Install X-Plane Plugin..."), xpBox);
    connect(m_btnInstallPlugin, &QPushButton::clicked, this, &SettingsDialog::onInstallPlugin);
    connect(m_xplaneFolder, &QLineEdit::textChanged, this, &SettingsDialog::refreshPluginStatus);
    pluginRow->addWidget(m_pluginStatus, 1);
    pluginRow->addWidget(m_btnInstallPlugin);
    xf->addRow(tl("Cockpit Plugin:"), pluginRow);
    refreshPluginStatus();
    root->addWidget(xpBox);

    auto* note = new QLabel(
        tl("Briefing and releasing a mission records the dispatcher above. "
        "X-Plane UDP (default port 49000) streams live flight telemetry and weather radar with no plugin required."),
        this);
    note->setWordWrap(true);
    note->setStyleSheet(themed("color:#444444;"));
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
    const QString dir = QFileDialog::getExistingDirectory(this, tl("Select X-Plane 12 Root Folder"), startDir);
    if (!dir.isEmpty()) {
        m_xplaneFolder->setText(dir);
    }
}

void SettingsDialog::refreshPluginStatus() {
    const QString folder = m_xplaneFolder->text().trimmed();
    const QString installed = installedXPlanePluginVersion(folder);
    const QString bundled = bundledXPlanePluginVersion();
    if (!installed.isEmpty()) {
        const bool updateReady = !bundled.isEmpty() && installed != bundled && installed != tl("installed");
        m_pluginStatus->setText(updateReady
                                    ? tl("Installed (%1) -- update %2 available").arg(installed, bundled)
                                    : tl("Installed (%1)").arg(installed));
        m_btnInstallPlugin->setText(updateReady ? tl("Update Plugin...") : tl("Reinstall Plugin..."));
    } else {
        m_pluginStatus->setText(tl("Not installed (optional cockpit alerts)"));
        m_btnInstallPlugin->setText(tl("Install X-Plane Plugin..."));
    }
}

void SettingsDialog::onInstallPlugin() {
    const QString folder = XPlaneWeatherReader::detectXPlaneFolder(m_xplaneFolder->text().trimmed());
    if (folder.isEmpty()) {
        QMessageBox::warning(this, tl("X-Plane Folder Required"),
                             tl("Select your X-Plane 12 root folder first before installing the cockpit plugin."));
        return;
    }
    const QString target = QDir::toNativeSeparators(folder + "/Resources/plugins/ApronDispatch");
    const auto ans = QMessageBox::question(
        this, tl("Install X-Plane Cockpit Plugin"),
        tl("Copy the Apron Dispatch weather-watch plugin into:\n\n%1\n\n"
                "Make sure X-Plane 12 is closed before replacing an existing plugin. Continue?")
            .arg(target),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (ans != QMessageBox::Yes) return;

    QString err;
    if (!installXPlanePlugin(folder, &err)) {
        QMessageBox::warning(this, tl("Plugin Install Failed"), err);
    } else {
        QMessageBox::information(this, tl("Plugin Installed"),
                                 tl("Apron Dispatch cockpit plugin installed.\n\n"
                                 "Start X-Plane 12 and open Plugins > Apron Dispatch."));
    }
    refreshPluginStatus();
}

void SettingsDialog::onAccept() {
    if (m_dispatcher->text().trimmed().isEmpty()) {
        const auto ans = QMessageBox::question(
            this, tl("No Dispatcher"),
            tl("Without a dispatcher name, missions cannot be briefed or released. Save anyway?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ans != QMessageBox::Yes) return;
    }
    if (!m_charts->text().trimmed().isEmpty() && !chartLink(m_charts->text(), "LFPB").isValid()) {
        QMessageBox::warning(this, tl("Chart Website"), tl("The address has to start with https:// and to contain {icao}, for example https://chartfox.org/{icao}"));
        return;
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
    s.chartWebsite = m_charts->text().trimmed();
    s.loadsInPounds = m_loadUnit->currentIndex() == 1;
    s.weightsInKilograms = m_weightUnit->currentIndex() == 1;
    return s;
}

} // namespace apron
