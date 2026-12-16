#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace apron {

class DispatchController;
class WeatherWebServer;

// Starts and stops the web view for a tablet, and shows the address and code to open it.
class WebViewDialog : public QDialog {
    Q_OBJECT
public:
    WebViewDialog(DispatchController* controller, WeatherWebServer* server, QWidget* parent = nullptr);

private:
    void toggle();
    void refresh();
    void saveOptions();
    void newCode();

    DispatchController* m_controller;
    WeatherWebServer* m_server;
    QLabel* m_status = nullptr;
    QLabel* m_address = nullptr;
    QLabel* m_otherAddresses = nullptr;
    QLabel* m_code = nullptr;
    QLabel* m_devices = nullptr;
    QSpinBox* m_port = nullptr;
    QCheckBox* m_briefing = nullptr;
    QLabel* m_qr = nullptr;
    QString m_qrText = "nothing drawn yet";
    QPushButton* m_newCode = nullptr;
    QCheckBox* m_autoStart = nullptr;
    QPushButton* m_toggle = nullptr;
    QPushButton* m_copy = nullptr;
};

} // namespace apron
