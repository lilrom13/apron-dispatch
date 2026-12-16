#include "services/LogFile.h"
#include "services/CrashReport.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <cstdlib>
#include <exception>
#include <memory>

namespace apron {
namespace {

constexpr qint64 kMaxBytes = 1024 * 1024;

QMutex g_mutex; // Qt sends messages from any thread
std::unique_ptr<QFile> g_file;
QtMessageHandler g_previousHandler = nullptr;
std::terminate_handler g_previousTerminate = nullptr;

void write(const char* level, const QString& text) {
    const QMutexLocker lock(&g_mutex);
    if (!g_file) return;
    g_file->write(QString("%1 %2 %3\n")
                      .arg(QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm:ss.zzzZ"), QLatin1String(level),
                           text.simplified())
                      .toUtf8());
    g_file->flush(); // nothing is lost when the program crashes on the next line
}

void onQtMessage(QtMsgType type, const QMessageLogContext& context, const QString& text) {
    const char* level = type == QtDebugMsg ? "DEBUG" : type == QtInfoMsg ? "INFO " : type == QtWarningMsg ? "WARN "
                        : type == QtCriticalMsg ? "ERROR" : "FATAL";
    write(level, text);
    if (g_previousHandler) g_previousHandler(type, context, text);
    if (type == QtFatalMsg) endWithCrashReport(text); // Qt would end the program now
}

[[noreturn]] void onTerminate() {
    QString what = "unknown error";
    if (const std::exception_ptr error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            what = QString::fromLocal8Bit(e.what());
        } catch (...) {
        }
    }
    write("FATAL", "The program stopped: " + what);
    endWithCrashReport(what);
}

} // namespace

bool startLogFile(const QString& path) {
    stopLogFile();
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFileInfo(path).size() > kMaxBytes) {
        QFile::remove(path + ".old");
        QFile::rename(path, path + ".old");
    }
    auto file = std::make_unique<QFile>(path);
    if (!file->open(QIODevice::Append | QIODevice::Text)) return false;
    {
        const QMutexLocker lock(&g_mutex);
        g_file = std::move(file);
    }
    g_previousHandler = qInstallMessageHandler(onQtMessage);
    g_previousTerminate = std::set_terminate(onTerminate);
    return true;
}

void logLine(const QString& text) { write("INFO ", text); }

void stopLogFile() {
    const QMutexLocker lock(&g_mutex);
    if (!g_file) return;
    qInstallMessageHandler(g_previousHandler);
    std::set_terminate(g_previousTerminate);
    g_file.reset();
}

} // namespace apron
