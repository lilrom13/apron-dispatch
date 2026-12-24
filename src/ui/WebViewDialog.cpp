#include "WebViewDialog.h"
#include "app/DispatchController.h"
#include "app/WeatherWebServer.h"
#include "app/Theme.h"
#include "domain/QrCode.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace apron {

namespace {

QPixmap qrPixmap(const QString& text) {
    const auto code = encodeQrCode(text.toUtf8());
    if (!code) return {};
    constexpr int kModule = 5;
    constexpr int kQuiet = 4; // light modules around it, which readers need
    const int side = (code->size + 2 * kQuiet) * kModule;
    QPixmap out(side, side);
    out.fill(Qt::white);
    QPainter p(&out);
    for (int y = 0; y < code->size; ++y) {
        for (int x = 0; x < code->size; ++x) {
            if (code->dark(x, y)) p.fillRect((x + kQuiet) * kModule, (y + kQuiet) * kModule, kModule, kModule, Qt::black);
        }
    }
    return out;
}

QString addressWithCode(const WeatherWebServer& server, const QString& url) {
    return QString("%1/?code=%2").arg(url, server.accessCode());
}

} // namespace

WebViewDialog::WebViewDialog(DispatchController* controller, WeatherWebServer* server, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_server(server) {
    setWindowTitle(tl("Web View for iPad"));
    setMinimumWidth(470);
    const DispatchSettings& settings = m_controller->data().settings;

    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(tl("Shows the live map, its weather and the flight plan in the browser of an iPad, tablet or phone on the same "
                             "Wi-Fi network as this PC. The page can only be looked at; it cannot change anything here."), this);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto* form = new QFormLayout();
    const auto bigLabel = [this]() {
        auto* label = new QLabel(this);
        QFont f("Courier New");
        f.setPointSizeF(13.0);
        f.setBold(true);
        label->setFont(f);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return label;
    };
    m_status = new QLabel(this);
    m_address = bigLabel();
    m_otherAddresses = new QLabel(this);
    m_otherAddresses->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_code = bigLabel();
    m_devices = new QLabel(this);
    m_port = new QSpinBox(this);
    m_port->setRange(1024, 65535);
    m_port->setValue(settings.webServerPort);
    form->addRow(tl("Status:"), m_status);
    form->addRow(tl("Open on the iPad:"), m_address);
    form->addRow("", m_otherAddresses);
    m_newCode = new QPushButton(tl("New Code"), this);
    m_newCode->setToolTip(tl("Locks out every device until it gets the new code."));
    auto* codeRow = new QHBoxLayout();
    codeRow->addWidget(m_code);
    codeRow->addWidget(m_newCode);
    codeRow->addStretch();
    form->addRow(tl("Access code:"), codeRow);
    m_qr = new QLabel(this);
    form->addRow(tl("Or scan with its camera:"), m_qr);
    form->addRow(tl("Connected devices:"), m_devices);
    form->addRow(tl("Port:"), m_port);
    root->addLayout(form);

    m_autoStart = new QCheckBox(tl("Start the web view together with the application"), this);
    m_autoStart->setChecked(settings.webServerAutoStart);
    root->addWidget(m_autoStart);
    m_briefing = new QCheckBox(tl("Also show the briefing sheet, with the names of crew and passengers"), this);
    m_briefing->setChecked(settings.webServerBriefing);
    root->addWidget(m_briefing);

    auto* note = new QLabel(tl("If Windows asks whether to allow access, tick private networks and allow it. "
                            "If the iPad cannot open the page, check that the PC's Wi-Fi is set as a private network."), this);
    note->setWordWrap(true);
    note->setStyleSheet(themed("color:#444444;"));
    root->addWidget(note);
    root->addStretch();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_toggle = buttons->addButton("", QDialogButtonBox::ActionRole);
    m_copy = buttons->addButton(tl("Copy Address"), QDialogButtonBox::ActionRole);
    root->addWidget(buttons);

    connect(m_toggle, &QPushButton::clicked, this, &WebViewDialog::toggle);
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        const QStringList urls = m_server->urls();
        if (!urls.isEmpty()) {
            QGuiApplication::clipboard()->setText(addressWithCode(*m_server, urls.first()));
        }
    });
    connect(m_autoStart, &QCheckBox::toggled, this, &WebViewDialog::saveOptions);
    connect(m_briefing, &QCheckBox::toggled, this, &WebViewDialog::saveOptions);
    connect(m_newCode, &QPushButton::clicked, this, &WebViewDialog::newCode);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_server, &WeatherWebServer::runningChanged, this, &WebViewDialog::refresh);
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &WebViewDialog::refresh);
    timer->start(2000);
    refresh();
}

void WebViewDialog::saveOptions() {
    DispatchSettings settings = m_controller->data().settings;
    if (settings.webServerPort == m_port->value() && settings.webServerAutoStart == m_autoStart->isChecked() &&
        settings.webServerBriefing == m_briefing->isChecked()) {
        return;
    }
    settings.webServerPort = m_port->value();
    settings.webServerAutoStart = m_autoStart->isChecked();
    settings.webServerBriefing = m_briefing->isChecked();
    m_controller->saveSettings(m_controller->data().defaultCaptain, settings);
}

void WebViewDialog::newCode() {
    m_server->renewAccessCode();
    refresh();
}

void WebViewDialog::toggle() {
    if (m_server->isRunning()) {
        m_server->stop();
        return;
    }
    saveOptions();
    QString error;
    if (!m_server->start(&error)) {
        QMessageBox::warning(this, tl("Web View"),
                             tl("The web view could not start on port %1:\n%2\n\nTry another port.")
                                 .arg(m_port->value()).arg(error));
    }
}

void WebViewDialog::refresh() {
    const bool on = m_server->isRunning();
    const QStringList urls = on ? m_server->urls() : QStringList{};
    m_status->setText(on ? tl("ON", "web") : tl("OFF", "web"));
    m_status->setStyleSheet(themed(on ? "color:#006400; font-weight:bold;" : "color:#800000; font-weight:bold;"));
    const auto setIfChanged = [](QLabel* label, const QString& text) { // keeps a text selection
        if (label->text() != text) label->setText(text);
    };
    setIfChanged(m_address, !on ? "---" : urls.isEmpty() ? tl("This PC is not on a local network") : urls.first());
    setIfChanged(m_otherAddresses, urls.size() > 1 ? tl("If that does not open, try ") + urls.mid(1).join(tl(" or ")) : QString());
    m_otherAddresses->setVisible(urls.size() > 1);
    setIfChanged(m_code, on ? m_server->accessCode() : "---");
    const QString scan = urls.isEmpty() ? QString() : addressWithCode(*m_server, urls.first());
    if (scan != m_qrText) {
        m_qrText = scan;
        if (scan.isEmpty()) m_qr->setText("---");
        else m_qr->setPixmap(qrPixmap(scan));
    }
    m_newCode->setEnabled(on);
    m_devices->setText(on ? QString::number(m_server->connectedDevices()) : "---");
    m_toggle->setText(on ? tl("Stop") : tl("Start"));
    m_copy->setEnabled(!urls.isEmpty());
    m_port->setEnabled(!on);
}

} // namespace apron
