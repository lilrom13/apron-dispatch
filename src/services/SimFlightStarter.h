#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace apron {

// An aircraft that is installed in X-Plane
struct XPlaneAircraftFile {
    QString path; // from the X-Plane folder, with slashes: "Aircraft/Extra Aircraft/C510/C510.acf"
    QString name;
    QString icaoType;
};
QList<XPlaneAircraftFile> findXPlaneAircraft(const QString& xplaneFolder);

// Starts a flight in X-Plane on this computer: in the running program over its local web address (12.4 and later), or by
// starting X-Plane with it.
class SimFlightStarter : public QObject {
    Q_OBJECT
public:
    explicit SimFlightStarter(QObject* parent = nullptr, quint16 port = 8086);

    void look(); // answered with one of the three
    void start(const QByteArray& flight); // answered with started() or failed()

    // The program of this system in the folder, empty when it is not there
    static QString programIn(const QString& xplaneFolder);
    static bool startProgram(const QString& xplaneFolder, const QByteArray& flight, QString* errorOut);

signals:
    void ready(const QString& version);  // X-Plane is running and can do it
    void tooOld(const QString& version); // it is running and cannot; empty when it does not say its version
    void notRunning();
    void started();
    void failed(const QString& error);

private:
    QNetworkReply* watch(QNetworkReply* reply, int timeoutMs);

    QNetworkAccessManager* m_network;
    const quint16 m_port;
};

} // namespace apron
