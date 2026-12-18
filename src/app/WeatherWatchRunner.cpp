#include "WeatherWatchRunner.h"
#include "services/XPlaneForecastReader.h"
#include "services/XPlaneWeatherReader.h"

#include <QDir>
#include <QFileSystemWatcher>
#include <QMetaType>
#include <QTimer>

namespace apron {

class WeatherWatchRunner::Worker : public QObject {
    Q_OBJECT
public:
    Worker() = default;

public slots:
    void evaluate(const apron::WeatherWatchJob& job) {
        WeatherWatchJobResult res;
        res.missionId = job.input.missionId;
        res.missionCode = job.missionCode;

        WeatherWatchInput input = job.input;
        const QString xpFolder = XPlaneWeatherReader::detectXPlaneFolder(job.configuredXPlaneFolder);

        if (input.connected && input.missionActive && !xpFolder.isEmpty() && input.nowUtc.isValid()) {
            const ForecastPair pair = m_forecastReader.loadPair(xpFolder, input.nowUtc);
            res.partialFileSeen = pair.partialFileSeen;

            if (pair.before.isValid()) {
                const ForecastEntry entry = pair.before;
                input.forecastBefore.validUtc = entry.forecast->validUtc;
                input.forecastBefore.source = [this, entry](WeatherLayer layer, int level) {
                    return m_forecastReader.loadField(entry, layer, level);
                };
            }
            if (pair.after.isValid()) {
                const ForecastEntry entry = pair.after;
                input.forecastAfter.validUtc = entry.forecast->validUtc;
                input.forecastAfter.source = [this, entry](WeatherLayer layer, int level) {
                    return m_forecastReader.loadField(entry, layer, level);
                };
            }
            input.forecastKey = pair.before.key + "|" + pair.after.key;

            const XPlaneRouteWeatherReport wx = m_weatherReader.resolveRouteAndVicinityWeather(
                job.configuredXPlaneFolder,
                job.mission ? &(*job.mission) : nullptr,
                job.airports,
                input.aircraft.valid ? &input.aircraft : nullptr,
                input.connected,
                input.nowUtc);
            input.airportReports = wx.stations;
        }

        res.output = evaluateWeatherWatch(input, job.state, job.settings);
        emit finished(res);
    }

signals:
    void finished(const apron::WeatherWatchJobResult& result);

private:
    XPlaneForecastReader m_forecastReader;
    XPlaneWeatherReader m_weatherReader;
};

WeatherWatchRunner::WeatherWatchRunner(QObject* parent) : QObject(parent) {
    qRegisterMetaType<apron::WeatherWatchJob>();
    qRegisterMetaType<apron::WeatherWatchJobResult>();

    m_worker = new Worker();
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::finished, this, &WeatherWatchRunner::onWorkerFinished, Qt::QueuedConnection);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(60000);
    connect(m_pollTimer, &QTimer::timeout, this, &WeatherWatchRunner::checkDue);

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    m_retryTimer->setInterval(15000);
    connect(m_retryTimer, &QTimer::timeout, this, &WeatherWatchRunner::checkDue);

    m_debounceTimer = new QTimer(this);
    m_debounceTimer->setSingleShot(true);
    m_debounceTimer->setInterval(2000);
    connect(m_debounceTimer, &QTimer::timeout, this, &WeatherWatchRunner::checkDue);

    m_fsWatcher = new QFileSystemWatcher(this);
    connect(m_fsWatcher, &QFileSystemWatcher::directoryChanged, this, [this]() {
        if (m_running) m_debounceTimer->start();
    });
}

WeatherWatchRunner::~WeatherWatchRunner() {
    stop();
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait();
    } else if (m_worker) {
        delete m_worker;
        m_worker = nullptr;
    }
}

void WeatherWatchRunner::start() {
    if (m_running) return;
    m_running = true;
    if (!m_thread.isRunning()) m_thread.start();
    m_pollTimer->start();
}

void WeatherWatchRunner::stop() {
    m_running = false;
    m_pollTimer->stop();
    m_retryTimer->stop();
    m_debounceTimer->stop();
    m_pendingJob.reset();
}

void WeatherWatchRunner::setXPlaneFolder(const QString& configuredFolder) {
    const QString xp = XPlaneWeatherReader::detectXPlaneFolder(configuredFolder);
    QString dir;
    if (!xp.isEmpty()) {
        const QString rw = xp + "/Output/real weather";
        if (QDir(rw).exists()) dir = rw;
    }
    if (dir == m_watchedDir) return;
    if (!m_watchedDir.isEmpty()) m_fsWatcher->removePath(m_watchedDir);
    m_watchedDir = dir;
    if (!m_watchedDir.isEmpty()) m_fsWatcher->addPath(m_watchedDir);
}

void WeatherWatchRunner::submitJob(const WeatherWatchJob& job) {
    if (!m_thread.isRunning()) m_thread.start();
    if (m_busy) {
        m_pendingJob = job;
        return;
    }
    dispatchJob(job);
}

void WeatherWatchRunner::dispatchJob(const WeatherWatchJob& job) {
    m_busy = true;
    QMetaObject::invokeMethod(m_worker, "evaluate", Qt::QueuedConnection,
                              Q_ARG(apron::WeatherWatchJob, job));
}

void WeatherWatchRunner::onWorkerFinished(const apron::WeatherWatchJobResult& result) {
    m_busy = false;
    if (m_running && result.partialFileSeen) {
        m_retryTimer->start();
    }
    emit evaluationFinished(result);

    if (m_pendingJob.has_value()) {
        WeatherWatchJob next = *m_pendingJob;
        m_pendingJob.reset();
        dispatchJob(next);
    }
}

} // namespace apron

#include "WeatherWatchRunner.moc"
