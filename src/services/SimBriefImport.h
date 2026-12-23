#pragma once

#include "LnmPlanParser.h"
#include "domain/AirportNotices.h"

#include <QObject>
#include <QString>
#include <functional>
#include <optional>

class QNetworkAccessManager;

namespace apron {

// The latest flight plan of a SimBrief user. Figures that the plan does not have stay 0.
struct SimBriefPlan {
    LnmPlanParseResult plan; // route and airports, as from a Little Navmap file
    QString flightNumber;    // with the airline code
    QString aircraftReg;
    QString aircraftIcaoType;
    QString departureTimeUtc; // yyyy-MM-ddTHH:mm
    int enrouteMinutes = 0;
    int tripFuelLbs = 0;
    int blockFuelLbs = 0;
    int zeroFuelLbs = 0;
    int takeoffLbs = 0;
    QList<NoticeOf> notices; // NOTAMs of the airports

    // "SIMBRIEF: ETE 1h 32m, TRIP 1200 LB, BLOCK 2100 LB, ZFW 7900 LB, TOW 9900 LB"
    QString summary() const;
};

// The answer of SimBrief's fetch service with json=1. Text and numbers are accepted for every figure.
std::optional<SimBriefPlan> parseSimBriefPlan(const QByteArray& json, QString* error = nullptr);

extern const QString kSimBriefUrl;

class SimBriefClient : public QObject {
    Q_OBJECT
public:
    explicit SimBriefClient(QObject* parent = nullptr, const QString& url = kSimBriefUrl);
    // Pilot ID (digits) or user name. `done` is called once, with the plan or with an error.
    void fetch(const QString& pilot, std::function<void(const std::optional<SimBriefPlan>&, const QString& error)> done);

private:
    QNetworkAccessManager* m_nam;
    QString m_url;
};

} // namespace apron
