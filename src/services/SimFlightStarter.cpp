#include "SimFlightStarter.h"
#include "domain/Language.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>

namespace apron {

namespace {
constexpr int kLookMs = 3000;
constexpr int kLoadMs = 10 * 60 * 1000; // a flight with much scenery takes minutes
constexpr qint64 kMostToRead = 2 * 1024 * 1024; // name and type are among the first lines
}

QList<XPlaneAircraftFile> findXPlaneAircraft(const QString& xplaneFolder) {
    QList<XPlaneAircraftFile> out;
    const QDir root(xplaneFolder);
    if (xplaneFolder.isEmpty() || !root.exists("Aircraft")) return out;
    QDirIterator it(root.filePath("Aircraft"), {"*.acf"}, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
    while (it.hasNext()) {
        QFile file(it.next());
        XPlaneAircraftFile a;
        a.path = root.relativeFilePath(file.fileName());
        a.name = QFileInfo(file.fileName()).completeBaseName();
        if (!file.open(QIODevice::ReadOnly)) continue;
        bool named = false;
        while (!file.atEnd() && file.pos() < kMostToRead && (a.icaoType.isEmpty() || !named)) {
            const QByteArray line = file.readLine(4096);
            if (line.startsWith("P acf/_ICAO ")) a.icaoType = QString::fromUtf8(line.mid(12)).trimmed().toUpper();
            else if (line.startsWith("P acf/_name ")) {
                named = true;
                if (const QString name = QString::fromUtf8(line.mid(12)).trimmed(); !name.isEmpty()) a.name = name;
            }
        }
        out << a;
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return out;
}

SimFlightStarter::SimFlightStarter(QObject* parent, quint16 port) : QObject(parent), m_network(new QNetworkAccessManager(this)), m_port(port) {
    m_network->setProxy(QNetworkProxy::NoProxy); // it is this computer
}

QNetworkReply* SimFlightStarter::watch(QNetworkReply* reply, int timeoutMs) {
    QTimer::singleShot(timeoutMs, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return reply;
}

void SimFlightStarter::look() {
    QNetworkRequest request(QUrl(QString("http://localhost:%1/api/capabilities").arg(m_port)));
    request.setRawHeader("Accept", "application/json");
    QNetworkReply* reply = watch(m_network->get(request), kLookMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        // No answer at all: nothing listens there. X-Plane before 12.1.4 answers, but does not know this address.
        if (!reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid()) {
            emit notRunning();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        const QString version = answer["x-plane"].toObject()["version"].toString();
        if (answer["api"].toObject()["versions"].toArray().contains("v3")) emit ready(version);
        else emit tooOld(version);
    });
}

void SimFlightStarter::start(const QByteArray& flight) {
    QNetworkRequest request(QUrl(QString("http://localhost:%1/api/v3/flight").arg(m_port)));
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const QJsonObject body{{"data", QJsonDocument::fromJson(flight).object()}};
    QNetworkReply* reply = watch(m_network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact)), kLoadMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply->error() == QNetworkReply::NoError) {
            emit started();
            return;
        }
        const QString why = QJsonDocument::fromJson(reply->readAll()).object()["error_message"].toString();
        emit failed(!why.isEmpty() ? tl("X-Plane says: ") + why : tl("X-Plane did not start the flight: ") + reply->errorString());
    });
}

QString SimFlightStarter::programIn(const QString& xplaneFolder) {
    if (xplaneFolder.isEmpty()) return {};
#if defined(Q_OS_WIN)
    const char* const name = "X-Plane.exe";
#elif defined(Q_OS_MACOS)
    const char* const name = "X-Plane.app/Contents/MacOS/X-Plane";
#else
    const char* const name = "X-Plane-x86_64";
#endif
    const QFileInfo program(QDir(xplaneFolder).filePath(name));
    return program.isFile() ? program.absoluteFilePath() : QString();
}

bool SimFlightStarter::startProgram(const QString& xplaneFolder, const QByteArray& flight, QString* errorOut) {
    const auto fail = [errorOut](const QString& why) {
        if (errorOut) *errorOut = why;
        return false;
    };
    const QString program = programIn(xplaneFolder);
    if (program.isEmpty()) return fail(tl("X-Plane was not found. Choose its folder in File > Settings."));
    const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath("apron-dispatch-flight.json");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(flight) != flight.size()) return fail(tl("The file for X-Plane could not be written: ") + file.errorString());
    file.close();
    if (!QProcess::startDetached(program, {"--new_flight_json=" + QDir::toNativeSeparators(path)}, QFileInfo(program).absolutePath())) {
        return fail(tl("X-Plane could not be started: ") + QDir::toNativeSeparators(program));
    }
    return true;
}

} // namespace apron
