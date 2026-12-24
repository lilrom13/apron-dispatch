#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/AppInfo.h"
#include "domain/Language.h"
#include "services/CrashReport.h"
#include "services/JsonDataStore.h"
#include "services/LogFile.h"
#include "services/RunningCopy.h"
#include "ui/MainWindow.h"
#include "ui/UiHelpers.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QTabWidget>
#include <QTimer>
#include <QIcon>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <memory>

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

    // The choice of the setup file or of the View menu, else the language of the system.
    const QString chosenLanguage = QSettings().value("ui/language").toString();
    apron::startLanguage(app, chosenLanguage.isEmpty() ? apron::languageFor(QLocale(QLocale::system().uiLanguages().value(0)))
                                                       : apron::languageFromCode(chosenLanguage));
    apron::setCurrentTheme(QSettings().value("ui/theme").toString() == "dark" ? apron::Theme::Dark : apron::Theme::Classic);
    apron::applyTheme(app);

    QString dataPath = parser.value(dataFileOpt);
    if (dataPath.isEmpty()) {
        dataPath = appFolder + "/apron-dispatch-data.json";
    } else {
        dataPath = QDir::current().absoluteFilePath(dataPath);
        QDir().mkpath(QFileInfo(dataPath).absolutePath());
    }

    // Started twice, or by a double-click on a file: the copy that runs takes over
    apron::RunningCopy runningCopy(dataPath);
    const QStringList files = parser.positionalArguments();
    const QString fileToOpen = files.isEmpty() ? QString() : QDir::current().absoluteFilePath(files.first());
    const bool forPeople = !parser.isSet(screenshotOpt) && !parser.isSet(crashOpt);
    if (forPeople && runningCopy.handOver(fileToOpen)) return 0;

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
        if (!fileToOpen.isEmpty()) QTimer::singleShot(0, &window, [&window, fileToOpen]() { window.openFile(fileToOpen); });
        if (forPeople && !controller.isReadOnly()) runningCopy.listen();
        QObject::connect(&runningCopy, &apron::RunningCopy::opened, &window, &apron::MainWindow::openFromSecondStart);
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
