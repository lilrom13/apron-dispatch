#include "app/DispatchController.h"
#include "domain/AppInfo.h"
#include "services/CrashReport.h"
#include "services/JsonDataStore.h"
#include "services/LogFile.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QTabWidget>
#include <QTimer>
#include <QFont>
#include <QIcon>
#include <QPalette>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QSysInfo>
#include <memory>

namespace {
void applyClassicAviationStyle(QApplication& app) {
    // Authentic classic Win32 / Windows 2000 widget rendering
    if (auto* style = QStyleFactory::create("Windows")) {
        app.setStyle(style);
    }

    QPalette pal;
    const QColor winGray(212, 208, 200);       // #D4D0C8 classic battleship gray
    const QColor light(255, 255, 255);
    const QColor midlight(236, 233, 216);
    const QColor dark(128, 128, 128);
    const QColor mid(160, 160, 160);
    const QColor shadow(64, 64, 64);
    const QColor text(0, 0, 0);
    const QColor navy(10, 36, 106);            // #0A246A classic active navy
    const QColor altRow(244, 246, 249);

    pal.setColor(QPalette::Window, winGray);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, light);
    pal.setColor(QPalette::AlternateBase, altRow);
    pal.setColor(QPalette::ToolTipBase, QColor(255, 255, 225));
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, winGray);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, light);
    pal.setColor(QPalette::Light, light);
    pal.setColor(QPalette::Midlight, midlight);
    pal.setColor(QPalette::Mid, mid);
    pal.setColor(QPalette::Dark, dark);
    pal.setColor(QPalette::Shadow, shadow);
    pal.setColor(QPalette::Highlight, navy);
    pal.setColor(QPalette::HighlightedText, light);
    pal.setColor(QPalette::Disabled, QPalette::Text, dark);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, dark);
    app.setPalette(pal);

    QFont uiFont("Tahoma");
    uiFont.setPointSizeF(9.5);
    uiFont.setStyleStrategy(QFont::PreferAntialias);
    app.setFont(uiFont);

    // Subtle classic gridlines & readable padding without overriding Win32 bevels
    app.setStyleSheet(R"(
        QTableView, QTableWidget {
            gridline-color: #b4b4b4;
            selection-background-color: #0a246a;
            selection-color: #ffffff;
        }
        QTableView::item, QTableWidget::item {
            padding: 2px 5px;
        }
        QHeaderView::section {
            background-color: #d4d0c8;
            color: #000000;
            font-weight: bold;
            padding: 4px 8px;
            border-top: 1px solid #ffffff;
            border-left: 1px solid #ffffff;
            border-right: 1px solid #808080;
            border-bottom: 1px solid #404040;
        }
        QGroupBox {
            font-weight: bold;
            color: #0a246a;
            margin-top: 10px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 5px;
        }
        QToolBar {
            spacing: 4px;
            padding: 4px 6px;
            border-bottom: 1px solid #808080;
        }
    )");
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("ApronDispatch");
    // Asked for before there is an organization name, which would put a second folder around this one.
    const QString appFolder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    app.setOrganizationName("ApronDispatch");
    app.setApplicationVersion(QStringLiteral(APRON_VERSION));
    QIcon icon(":/app/apron-dispatch.png");
    icon.addFile(":/app/apron-dispatch-32.png"); // simpler drawings, clear at small sizes
    icon.addFile(":/app/apron-dispatch-16.png");
    app.setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription(QString(apron::kAppName) + ": flight dispatch and mission briefing for flight simulators");
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption dataFileOpt(
        "data-file", "Use this JSON data file instead of the one in the user's app data folder.", "path");
    const QCommandLineOption screenshotOpt(
        "screenshots", "Render every tab to PNG files in <dir>, then exit (documentation / smoke test).", "dir");
    QCommandLineOption crashOpt("crash-test", "Crash on purpose, to test the crash report.", "memory|stack|exception|fatal");
    crashOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(crashOpt);
    parser.addOption(dataFileOpt);
    parser.addOption(screenshotOpt);
    parser.addPositionalArgument("file", "A Little Navmap flight plan (.lnmpln) for a new mission, or an aircraft file (.json) to add.", "[file]");
    parser.process(app);

    applyClassicAviationStyle(app);

    QString dataPath = parser.value(dataFileOpt);
    if (dataPath.isEmpty()) {
        dataPath = appFolder + "/apron-dispatch-data.json";
    } else {
        dataPath = QDir::current().absoluteFilePath(dataPath);
        QDir().mkpath(QFileInfo(dataPath).absolutePath());
    }

    const QString logFolder = QFileInfo(dataPath).absolutePath() + "/logs";
    const QString about = QString("%1 %2, Qt %3, %4").arg(apron::kAppName, app.applicationVersion(), qVersion(), QSysInfo::prettyProductName());
    const QString crashReport = apron::takeCrashReport(logFolder, logFolder + "/apron-dispatch.log");
    apron::installCrashHandler(logFolder, about);
    apron::startLogFile(logFolder + "/apron-dispatch.log");
    apron::logLine("START " + about);
    if (!crashReport.isEmpty()) apron::logLine("THE LAST RUN CRASHED, SEE " + QFileInfo(crashReport).fileName());

    auto store = std::make_unique<apron::JsonDataStore>(dataPath);
    apron::DispatchController controller(std::move(store));
    QObject::connect(&controller, &apron::DispatchController::statusMessage, &app, [](const QString& text) { apron::logLine(text); });
    // Performance files where people find them. With a data file of its own, only the folder next to that file counts.
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const bool ownData = parser.isSet(dataFileOpt) || documents.isEmpty();
    controller.watchAircraftFiles(ownData ? QString{} : documents + "/" + apron::kAppName + "/Aircraft Files");
    apron::MainWindow window(&controller);
    window.show();

    const QString shotDir = parser.value(screenshotOpt);
    if (shotDir.isEmpty()) {
        // After the window is up, so it opens at once and the status bar shows the progress.
        QTimer::singleShot(0, &controller, [&controller, &window]() {
            controller.enableAutomaticRunways();
            controller.enableAutomaticStands();
            controller.startPluginLink();
            controller.startWeatherWatch();
            window.startWebViewIfWanted();
            window.checkForUpdatesIfWanted();
        });
        if (const QStringList files = parser.positionalArguments(); !files.isEmpty()) {
            QTimer::singleShot(0, &window, [&window, file = QDir::current().absoluteFilePath(files.first())]() { window.openFile(file); });
        }
        if (!crashReport.isEmpty()) QTimer::singleShot(0, &window, [&window, crashReport]() { window.showCrashReport(crashReport); });
        if (const QString kind = parser.value(crashOpt); !kind.isEmpty()) {
            QTimer::singleShot(500, &window, [kind]() { apron::crashForTest(kind); });
        }
    } else {
        QDir().mkpath(shotDir);
        QTimer::singleShot(1200, &window, [&window, shotDir]() {
            auto* tabs = window.findChild<QTabWidget*>();
            int failures = 0;
            for (int i = 0; tabs && i < tabs->count(); ++i) {
                tabs->setCurrentIndex(i);
                QApplication::processEvents();
                const QString name = QString("%1/%2-%3.png")
                                         .arg(shotDir)
                                         .arg(i + 1, 2, 10, QChar('0'))
                                         .arg(tabs->tabText(i).section(" [", 0, 0).remove("&& ").replace(' ', '-').toLower());
                if (!window.grab().save(name)) ++failures;
            }
            QApplication::exit(tabs && failures == 0 ? 0 : 3);
        });
    }

    const int result = app.exec();
    apron::logLine("END");
    return result;
}
