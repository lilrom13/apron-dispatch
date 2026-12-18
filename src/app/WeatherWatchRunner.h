#pragma once

#include "domain/WeatherWatch.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QThread>
#include <optional>

class QFileSystemWatcher;
class QTimer;

namespace apron {

// Self-contained snapshot sent from the main thread to the background weather-watch worker.
struct WeatherWatchJob {
    quint64 generation = 0;
    QString configuredXPlaneFolder;
    QString missionCode;
    std::optional<Mission> mission;
    QList<Airport> airports;
    WeatherWatchInput input;
    WeatherWatchState state;
    WeatherWatchSettings settings;
};

struct WeatherWatchJobResult {
    quint64 generation = 0;
    QString missionId;
    QString missionCode;
    WeatherWatchOutput output;
    bool partialFileSeen = false;
};

/**
 * Runs WeatherWatch evaluation (GRIB2 pair decoding, METAR scan, advection & hazard checks)
 * on a dedicated worker thread so the desktop UI never freezes.
 * Triggers every 60 s, when Output/real weather changes on disk, and retries in 15 s on partial files.
 */
class WeatherWatchRunner : public QObject {
    Q_OBJECT
public:
    explicit WeatherWatchRunner(QObject* parent = nullptr);
    ~WeatherWatchRunner() override;

    void start();
    void stop();
    bool isRunning() const { return m_running; }
    bool isBusy() const { return m_busy; }

    // Watches <xplane>/Output/real weather so new GRIB/METAR downloads trigger a check right away.
    void setXPlaneFolder(const QString& configuredFolder);

    // Enqueues a check on the worker thread. Coalesces if a check is already running.
    void submitJob(const WeatherWatchJob& job);

signals:
    // Emitted on the main thread when a periodic, file-change, or retry check is due.
    void checkDue();
    void evaluationFinished(const apron::WeatherWatchJobResult& result);

private:
    class Worker;

    void onWorkerFinished(const apron::WeatherWatchJobResult& result);
    void dispatchJob(const WeatherWatchJob& job);

    QThread m_thread;
    Worker* m_worker = nullptr;
    QTimer* m_pollTimer = nullptr;
    QTimer* m_retryTimer = nullptr;
    QTimer* m_debounceTimer = nullptr;
    QFileSystemWatcher* m_fsWatcher = nullptr;
    QString m_watchedDir;

    bool m_running = false;
    bool m_busy = false;
    bool m_rerunPending = false;
};

} // namespace apron

Q_DECLARE_METATYPE(apron::WeatherWatchJob)
Q_DECLARE_METATYPE(apron::WeatherWatchJobResult)
