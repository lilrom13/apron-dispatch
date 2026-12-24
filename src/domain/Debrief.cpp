#include "Debrief.h"
#include "Geo.h"
#include "PostFlight.h"
#include "Language.h"

#include <QTimeZone>
#include <algorithm>
#include <array>
#include <cmath>

namespace apron {

namespace {

constexpr int kDaySec = 86400;
enum Event { OffBlock, Takeoff, Landing, OnBlock, EventCount };

struct Times {
    std::array<QDateTime, EventCount> at;
    bool simulatorClock = false;
    bool all() const { return std::all_of(at.cbegin(), at.cend(), [](const QDateTime& t) { return t.isValid(); }); }
    std::optional<int> minutes(Event from, Event to) const {
        if (!at[from].isValid() || !at[to].isValid()) return std::nullopt;
        return static_cast<int>(std::lround(static_cast<double>(at[from].secsTo(at[to])) / 60.0));
    }
};

// By the simulator's clock when it is known: the mission has its times in the simulator's world, and that clock stands
// still during a pause. X-Plane does not tell the year, so the times are put next to the ETD.
Times flightTimes(const Mission& mission, const FlightLog& log) {
    Times t;
    const std::array<const FlightMoment*, EventCount> moments{&log.offBlock, &log.takeoff, &log.landing, &log.onBlock};
    const QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    const PostFlightRecord& r = mission.postFlight;
    const std::array<QString, EventCount> texts{r.offBlockUtc, r.takeoffUtc, r.landingUtc, r.onBlockUtc};
    // Times that were corrected by hand are the ones that count.
    bool asRecorded = true;
    for (int i = 0; i < EventCount; ++i) {
        const QDateTime text = parseUtcDateTime(texts[i]);
        if (!text.isValid() || std::abs(text.toSecsSinceEpoch() - moments[i]->epochSec) > 60) asRecorded = false;
    }
    const bool simKnown = asRecorded && etd.isValid() && std::all_of(moments.cbegin(), moments.cend(),
                                                       [](const FlightMoment* m) { return m->known() && m->simZuluSec >= 0.0; });
    if (simKnown) {
        const auto after = [](double from, double to) { return static_cast<qint64>(std::lround(std::fmod(to - from + kDaySec, kDaySec))); };
        const double etdSec = QTime(0, 0).secsTo(etd.toUTC().time());
        qint64 fromEtd = after(etdSec, moments[OffBlock]->simZuluSec);
        if (fromEtd > kDaySec / 2) fromEtd -= kDaySec;
        t.at[OffBlock] = etd.addSecs(fromEtd);
        for (int i = Takeoff; i < EventCount; ++i) {
            t.at[i] = t.at[i - 1].addSecs(after(moments[i - 1]->simZuluSec, moments[i]->simZuluSec));
        }
        // A clock that was set back during the flight looks like most of a day.
        constexpr qint64 kLongestFlightSec = 20 * 3600;
        if (t.at[OffBlock].secsTo(t.at[OnBlock]) < kLongestFlightSec) {
            t.simulatorClock = true;
            return t;
        }
    }
    for (int i = 0; i < EventCount; ++i) t.at[i] = parseUtcDateTime(texts[i]);
    return t;
}

QString clock(const QDateTime& t) { return t.isValid() ? t.toUTC().toString("HH:mm") + "Z" : QString("--"); }
QString lbs(double v) { return weightText(qRound(v)).toUpper(); }
QString signedText(int v, const QString& unit) { return QString("%1%2 %3").arg(v > 0 ? "+" : "").arg(v).arg(unit); }
QString duration(const std::optional<int>& minutes) { return minutes ? formatDuration(*minutes) : QString("--"); }

DebriefTone delayTone(int minutes) { return minutes > Debrief::kOnTimeMinutes ? DebriefTone::Bad : DebriefTone::Good; }

DebriefSection punctuality(const Times& t, const Mission& mission, const MissionMetrics& plan, Debrief& out) {
    DebriefSection s{tl("ON TIME"), {}, {}};
    const QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    const auto taxiOut = t.minutes(OffBlock, Takeoff), flight = t.minutes(Takeoff, Landing), taxiIn = t.minutes(Landing, OnBlock);

    std::optional<int> late;
    if (etd.isValid() && t.at[OffBlock].isValid()) late = static_cast<int>(std::lround(static_cast<double>(etd.secsTo(t.at[OffBlock])) / 60.0));
    const bool comparable = late && std::abs(*late) <= Debrief::kSameFlightMinutes;
    if (comparable) out.departureDelayMin = late;
    if (comparable && !isDiverted(mission) && plan.etaUtc.isValid() && t.at[Landing].isValid()) {
        out.arrivalDelayMin = static_cast<int>(std::lround(static_cast<double>(plan.etaUtc.secsTo(t.at[Landing])) / 60.0));
    }

    const auto delayRow = [&s](const QString& item, const QDateTime& planned, const QDateTime& flown, const std::optional<int>& delay) {
        s.rows << DebriefRow{item, clock(planned), clock(flown), delay ? lateOrEarly(*delay) : QString(),
                             delay ? delayTone(*delay) : DebriefTone::Plain};
    };
    delayRow(tl("Off block"), etd, t.at[OffBlock], out.departureDelayMin);
    s.rows << DebriefRow{tl("Takeoff"), {}, clock(t.at[Takeoff]), taxiOut ? tl("TAXI OUT %1 MIN").arg(*taxiOut) : QString()};
    delayRow(tl("Landing"), plan.etaUtc, t.at[Landing], out.arrivalDelayMin);
    s.rows << DebriefRow{tl("On block"), {}, clock(t.at[OnBlock]), taxiIn ? tl("TAXI IN %1 MIN").arg(*taxiIn) : QString()};
    s.rows << DebriefRow{tl("Flight time"), duration(plan.estimatedMinutes > 0 ? std::optional(plan.estimatedMinutes) : std::nullopt),
                         duration(flight), flight && plan.estimatedMinutes > 0 ? signedText(*flight - plan.estimatedMinutes, "MIN") : QString()};
    s.rows << DebriefRow{tl("Block time"), {}, duration(t.minutes(OffBlock, OnBlock)), {}};

    QStringList notes;
    if (late && !comparable) {
        notes << tl("Flown at another time than planned, so not counted as late or early.");
    } else if (out.arrivalDelayMin && taxiOut && flight) {
        // The rest of the sum after the other two, so that it always adds up.
        const int inFlight = *out.arrivalDelayMin - *late - *taxiOut;
        notes << tl("The landing time comes from: departure %1, taxi out %2, flight %3 min against the plan. The ETA has no taxi time.")
                     .arg(signedText(*late, {}).trimmed(), signedText(*taxiOut, {}).trimmed(), signedText(inFlight, {}).trimmed());
    }
    if (t.simulatorClock) notes << tl("Times of X-Plane's clock.");
    s.note = notes.join(' ');
    return s;
}

DebriefSection fuelSection(const Times& t, const Mission& mission, const MissionMetrics& plan, const FlightLog& log) {
    DebriefSection s{tl("FUEL"), {}, {}};
    const FuelPlan& f = plan.fuel;
    const PostFlightRecord& r = mission.postFlight;
    const auto row = [&](const QString& item, std::optional<int> planned, std::optional<int> flown, bool lessIsGood) {
        DebriefRow out{item, planned ? lbs(*planned) : QString(), flown ? lbs(*flown) : QString("--"), {}};
        if (planned && flown) {
            const int d = *flown - *planned;
            out.difference = signedWeight(d).toUpper();
            const int notable = std::max(50, std::abs(*planned) / 10);
            if (std::abs(d) >= notable) out.tone = (d < 0) == lessIsGood ? DebriefTone::Good : DebriefTone::Bad;
        }
        s.rows << out;
    };
    const auto planned = [&f](int v) { return f.available ? std::optional(v) : std::nullopt; };
    const auto fuelAt = [](const FlightMoment& m) { return m.known() && m.fuelLbs > 0.0 ? std::optional(qRound(m.fuelLbs)) : std::nullopt; };
    const auto used = [](std::optional<int> from, std::optional<int> to) {
        return from && to && *from >= *to ? std::optional(*from - *to) : std::nullopt;
    };
    const auto off = r.fuelOutLbs > 0 ? std::optional(r.fuelOutLbs) : std::nullopt;
    const auto takeoff = fuelAt(log.takeoff), landing = log.landingEstimated ? std::nullopt : fuelAt(log.landing);
    row(tl("At off block"), planned(f.totalRequiredLbs), off, false);
    if (s.rows.last().tone == DebriefTone::Good) s.rows.last().tone = DebriefTone::Plain; // more than needed is weight to carry
    if (takeoff) row(tl("Taxi out"), planned(f.taxiFuelLbs), used(off, takeoff), true);
    if (landing) row(tl("Takeoff to landing"), planned(f.tripFuelLbs), used(takeoff, landing), true);
    if (landing) row(tl("Left at landing"), planned(f.totalRequiredLbs - f.taxiFuelLbs - f.tripFuelLbs), landing, false);
    row(tl("Left on block"), {}, r.fuelInLbs > 0 ? std::optional(r.fuelInLbs) : std::nullopt, false);
    row(tl("Used in all"), planned(f.taxiFuelLbs + f.tripFuelLbs), off ? std::optional(fuelUsedLbs(r)) : std::nullopt, true);

    const auto left = landing ? landing : (r.fuelInLbs > 0 ? std::optional(r.fuelInLbs) : std::nullopt);
    if (f.available && f.reserveFuelLbs > 0 && left) {
        const int over = *left - f.reserveFuelLbs;
        s.rows << DebriefRow{tl("Final reserve"), lbs(f.reserveFuelLbs), over >= 0 ? tl("KEPT") : tl("USED"), signedWeight(over).toUpper(),
                             over >= 0 ? DebriefTone::Good : DebriefTone::Bad};
    }
    const auto trip = used(takeoff, landing);
    const auto minutes = t.minutes(Takeoff, Landing);
    if (trip && minutes && *minutes > 0) {
        const auto plannedFlow = f.available && plan.estimatedMinutes > 0 ? std::optional(f.tripFuelLbs * 60 / plan.estimatedMinutes) : std::nullopt;
        s.rows << DebriefRow{tl("Average flow"), plannedFlow ? flowText(*plannedFlow).toUpper() : QString(),
                             flowText(*trip * 60 / *minutes).toUpper(), {}};
    }
    return s;
}

// The runways that point where the aircraft did. X-Plane does not name the runway, and parallel ones look alike.
QString runwayUsed(const Airport* airport, double heading, const QString& planned) {
    constexpr double kSameDirectionDeg = 15.0;
    QStringList found;
    double nearest = kSameDirectionDeg;
    const QList<RunwayEnd> ends = airport ? runwayEnds(*airport) : QList<RunwayEnd>{};
    for (const RunwayEnd& e : ends) nearest = std::min(nearest, std::abs(geo::angleDiffDeg(e.headingTrue, heading)));
    for (const RunwayEnd& e : ends) {
        const double off = std::abs(geo::angleDiffDeg(e.headingTrue, heading));
        if (off < kSameDirectionDeg && off <= nearest + 3.0) found << e.ident;
    }
    if (found.contains(planned)) return planned;
    return found.isEmpty() ? tl("HEADING %1").arg(qRound(heading) % 360, 3, 10, QChar('0')) : found.join(tl(" or "));
}

void addRunwayRow(DebriefSection& s, const Airport* airport, const FlightMoment& m, const RunwayPlan& plan) {
    const QString planned = plan.end ? plan.end->ident : QString();
    const QString used = runwayUsed(airport, m.headingTrueDeg, planned);
    s.rows << DebriefRow{tl("Runway"), planned, used, !planned.isEmpty() && used != planned ? tl("OTHER THAN PLANNED") : QString()};
}

QString windText(const FlightMoment& m) {
    const WindComponents w = windComponents(m.headingTrueDeg, qRound(m.windDirDeg), qRound(m.windKts));
    return tl("%1 %2 / XW %3%4").arg(w.isTailwind() ? tl("TW") : tl("HW")).arg(std::abs(w.headwindKts)).arg(w.crosswindKts)
        .arg(w.crosswindKts == 0 ? QString() : w.fromRight ? tl("R", "side") : tl("L", "side"));
}

DebriefRow weightRow(const FlightMoment& m, const WbCondition& planned) {
    const int limit = planned.limitLbs, weight = qRound(m.weightLbs);
    const bool over = limit > 0 && weight > limit;
    return {tl("Weight"), planned.weightLbs > 0 ? lbs(planned.weightLbs) : QString(), lbs(weight),
            over ? tl("%1 OVER THE LIMIT").arg(weightText(weight - limit).toUpper()) : planned.weightLbs > 0 ? signedWeight(weight - planned.weightLbs).toUpper() : QString(),
            over ? DebriefTone::Bad : DebriefTone::Plain};
}

DebriefRow speedRow(const QString& item, int plannedKias, double flownKias, int slowKts, int fastKts) {
    DebriefRow r{item, plannedKias > 0 ? QString("%1 KT").arg(plannedKias) : QString(), QString("%1 KT").arg(qRound(flownKias)), {}};
    if (plannedKias > 0) {
        const int d = qRound(flownKias) - plannedKias;
        r.difference = signedText(d, "KT");
        r.tone = d < -slowKts || d > fastKts ? DebriefTone::Bad : DebriefTone::Good;
    }
    return r;
}

DebriefSection takeoffSection(const FlightLog& log, const MissionMetrics& plan, const Airport* airport) {
    DebriefSection s{tl("TAKEOFF"), {}, {}};
    const FlightMoment& m = log.takeoff;
    addRunwayRow(s, airport, m, plan.depRunway);
    if (m.weightLbs > 0.0) s.rows << weightRow(m, plan.wb.takeoff);
    s.rows << speedRow(tl("Lift-off speed (VR)"), plan.takeoff && plan.takeoff->valid ? plan.takeoff->vrKias : 0, m.iasKts, 3, 20);
    s.rows << DebriefRow{tl("Wind"), plan.depRunway.wind ? formatWindComponents(plan.depRunway) : QString(), windText(m), {}};
    return s;
}

DebriefSection landingSection(const FlightLog& log, const MissionMetrics& plan, const Airport* airport, bool diverted) {
    const RunwayPlan planned = diverted ? RunwayPlan{} : plan.arrRunway;
    DebriefSection s{tl("LANDING"), {}, {}};
    const FlightMoment& m = log.landing;
    const TouchdownReading& td = log.touchdown;
    const bool heavy = plan.wb.landing.limitLbs > 0 && m.weightLbs > plan.wb.landing.limitLbs;
    if (td.contacts > 0) {
        const QString verdict = describeLanding(td.rateFpm, heavy);
        s.rows << DebriefRow{tl("Landing rate"), {}, QString("%1 FPM").arg(qRound(td.rateFpm)), verdict,
                             verdict == tl("HARD", "landing") ? DebriefTone::Bad : verdict == tl("FIRM", "landing") ? DebriefTone::Plain : DebriefTone::Good};
        s.rows << DebriefRow{tl("G at touchdown"), {}, QString("%1 G").arg(td.peakG, 0, 'f', 2), {}};
        s.rows << DebriefRow{tl("Bounces"), {}, td.contacts > 1 ? QString::number(td.contacts - 1) : tl("NONE"), {},
                             td.contacts > 1 ? DebriefTone::Bad : DebriefTone::Good};
    }
    const int vref = plan.landing && plan.landing->hasFigures() ? plan.landing->vrefKias : 0;
    if (log.iasAt50FtKts > 0.0) s.rows << speedRow(tl("Speed at 50 ft (VREF)"), vref, log.iasAt50FtKts, 5, 15);
    s.rows << DebriefRow{tl("Touchdown speed"), {}, QString("%1 KT").arg(qRound(m.iasKts)), tl("GROUND %1 KT").arg(qRound(m.groundSpeedKts))};
    addRunwayRow(s, airport, m, planned);
    s.rows << DebriefRow{tl("Wind"), planned.wind ? formatWindComponents(planned) : QString(), windText(m), {}};
    s.rows << DebriefRow{tl("Pitch / bank"), {}, QString("%1 / %2 DEG").arg(m.pitchDeg, 0, 'f', 1).arg(std::abs(m.rollDeg), 0, 'f', 1), {}};
    if (m.weightLbs > 0.0) s.rows << weightRow(m, plan.wb.landing);
    return s;
}

double trackNm(const QList<TrackPoint>& track, qint64 fromSec, qint64 toSec) {
    double nm = 0.0;
    for (qsizetype i = 1; i < track.size(); ++i) {
        if (track[i - 1].epochSec < fromSec || track[i].epochSec > toSec) continue;
        nm += geo::greatCircleNm(track[i - 1].latitude, track[i - 1].longitude, track[i].latitude, track[i].longitude);
    }
    return nm;
}

std::optional<double> fuelOnTrack(const QList<TrackPoint>& track, qint64 sec) {
    const auto next = std::lower_bound(track.cbegin(), track.cend(), sec, [](const TrackPoint& p, qint64 t) { return p.epochSec < t; });
    if (track.isEmpty()) return std::nullopt;
    const TrackPoint& b = next == track.cend() ? track.last() : *next;
    const TrackPoint& a = next == track.cbegin() ? b : *(next - 1);
    if (a.fuelLbs < 0.0 || b.fuelLbs < 0.0) return std::nullopt;
    const double span = static_cast<double>(b.epochSec - a.epochSec);
    const double f = span > 0.0 ? std::clamp(static_cast<double>(sec - a.epochSec) / span, 0.0, 1.0) : 1.0;
    return a.fuelLbs + (b.fuelLbs - a.fuelLbs) * f;
}

DebriefPhase makePhase(const QString& name, const QList<TrackPoint>& track, qint64 fromSec, qint64 toSec) {
    DebriefPhase p{name, fromSec, toSec, trackNm(track, fromSec, toSec), {}};
    const auto a = fuelOnTrack(track, fromSec), b = fuelOnTrack(track, toSec);
    if (a && b && *a >= *b) p.fuelLbs = qRound(*a - *b);
    return p;
}

std::optional<int> averageHeadwind(const QList<TrackPoint>& track, qint64 fromSec, qint64 toSec) {
    double sum = 0.0, seconds = 0.0;
    for (qsizetype i = 1; i < track.size(); ++i) {
        const TrackPoint &a = track[i - 1], &b = track[i];
        if (a.epochSec < fromSec || b.epochSec > toSec) continue;
        const double dt = static_cast<double>(b.epochSec - a.epochSec);
        const double course = geo::initialBearingDeg(a.latitude, a.longitude, b.latitude, b.longitude);
        sum += b.windSpeedKts * std::cos(geo::toRad(b.windDirDeg - course)) * dt;
        seconds += dt;
    }
    return seconds > 0.0 ? std::optional(static_cast<int>(std::lround(sum / seconds))) : std::nullopt;
}

DebriefSection flightSection(const QList<TrackPoint>& track, const QList<DebriefPhase>& phases, const MissionMetrics& plan, const FlightLog& log) {
    DebriefSection s{tl("FLIGHT"), {}, {}};
    const int flownNm = qRound(trackNm(track, track.first().epochSec, track.last().epochSec));
    s.rows << DebriefRow{"Distance", plan.distanceNm > 0 ? QString("%1 NM").arg(plan.distanceNm) : QString(), QString("%1 NM").arg(flownNm),
                         plan.distanceNm > 0 ? signedText(flownNm - plan.distanceNm, "NM") : QString()};
    double topFt = 0.0, topKts = 0.0;
    for (const TrackPoint& p : track) {
        topFt = std::max(topFt, p.altitudeMslFt);
        topKts = std::max(topKts, p.groundSpeedKts);
    }
    const int top = qRound(topFt / 100.0) * 100;
    s.rows << DebriefRow{tl("Highest altitude"), plan.cruiseAltitudeFt > 0 ? QString("%1 FT").arg(plan.cruiseAltitudeFt) : QString(),
                         QString("%1 FT").arg(top), plan.cruiseAltitudeFt > 0 && std::abs(top - plan.cruiseAltitudeFt) >= 300
                             ? signedText(top - plan.cruiseAltitudeFt, "FT") : QString()};
    s.rows << DebriefRow{tl("Highest ground speed"), {}, QString("%1 KT").arg(qRound(topKts)), {}};
    const auto cruise = std::find_if(phases.cbegin(), phases.cend(), [](const DebriefPhase& p) { return p.name == tl("CRUISE"); });
    if (cruise != phases.cend()) {
        const auto wind = [](int headwind) { return QString("%1 %2 KT").arg(headwind < 0 ? tl("TAILWIND") : tl("HEADWIND")).arg(std::abs(headwind)); };
        if (const auto flown = averageHeadwind(track, cruise->fromSec, cruise->toSec)) {
            s.rows << DebriefRow{tl("Wind in cruise"), plan.cruiseWind ? wind(plan.cruiseWind->headwindKts) : QString(), wind(*flown), {}};
        }
    }
    if (log.known()) {
        s.rows << DebriefRow{tl("Turbulence felt"), {}, describeBumps(log.maxBumpG).toUpper(), {}};
        s.rows << DebriefRow{tl("Ice on the aircraft"), {}, log.maxIcing >= 0.01 ? QString("%1 %").arg(qRound(log.maxIcing * 100.0)) : tl("NONE"), {}};
    }
    return s;
}

} // namespace

QString lateOrEarly(int minutes) {
    if (minutes == 0) return tl("ON TIME");
    return QString("%1 %2").arg(formatAgeMinutes(std::abs(minutes)), minutes > 0 ? tl("LATE") : tl("EARLY"));
}

QString describeLanding(double rateFpm, bool overLandingWeight) {
    constexpr double kSmooth = 180.0;
    if (rateFpm > (overLandingWeight ? kFirmLandingFpm : kHardLandingFpm)) return tl("HARD", "landing");
    return rateFpm > kFirmLandingFpm ? "FIRM" : rateFpm > kSmooth ? tl("NORMAL") : tl("SMOOTH");
}

QList<DebriefPhase> flightPhases(const QList<TrackPoint>& track, qint64 takeoffSec, qint64 landingSec) {
    QList<TrackPoint> air;
    for (const TrackPoint& p : track) {
        if (p.epochSec >= takeoffSec && p.epochSec <= landingSec) air << p;
    }
    if (air.size() < 3) return {};
    const auto highest = std::max_element(air.cbegin(), air.cend(), [](const TrackPoint& a, const TrackPoint& b) { return a.altitudeMslFt < b.altitudeMslFt; });
    const double fieldFt = std::min(air.first().altitudeMslFt, air.last().altitudeMslFt);
    const double highFt = fieldFt + (highest->altitudeMslFt - fieldFt) * 0.7;

    // Level stretches in the upper part of the flight; the cruise is from the first to the last one, with its step climbs.
    constexpr double kLevelFt = 300.0;
    constexpr qint64 kLevelSec = 180;
    qint64 topOfClimb = 0, topOfDescent = 0;
    for (qsizetype i = 0; i < air.size();) {
        qsizetype j = i;
        double low = air[i].altitudeMslFt, high = low;
        while (j + 1 < air.size()) {
            low = std::min(low, air[j + 1].altitudeMslFt);
            high = std::max(high, air[j + 1].altitudeMslFt);
            if (high - low > kLevelFt) break;
            ++j;
        }
        if (air[i].altitudeMslFt >= highFt && air[j].epochSec - air[i].epochSec >= kLevelSec) {
            if (topOfClimb == 0) topOfClimb = air[i].epochSec;
            topOfDescent = air[j].epochSec;
            i = j;
        }
        ++i;
    }
    if (topOfClimb == 0) topOfClimb = topOfDescent = highest->epochSec;
    QList<DebriefPhase> out{makePhase(tl("CLIMB"), track, takeoffSec, topOfClimb)};
    if (topOfDescent > topOfClimb) out << makePhase(tl("CRUISE"), track, topOfClimb, topOfDescent);
    out << makePhase(tl("DESCENT"), track, topOfDescent, landingSec);
    return out;
}

namespace {
QString stars(double points) { return QString::number(std::round(points / 2.0) / 10.0, 'f', 1); } // 20 points each
} // namespace

QString starsText(double points) { return stars(points) + tl(" of 5"); }

std::optional<PassengerRating> ratePassengers(const Mission& mission, const FlightLog& log, std::optional<int> arrivalDelayMin, bool diverted) {
    if (mission.passengers.isEmpty() || log.touchdown.contacts <= 0 || log.landingEstimated) return std::nullopt;
    PassengerRating r;
    r.points = 90; // nothing to complain about
    const auto remark = [&r](const QString& what, const QString& how, int points) {
        r.remarks << PassengerRating::Remark{what, how, points};
        r.points += points;
    };
    if (diverted) remark(tl("Destination"), tl("ANOTHER AIRPORT"), -40);
    else if (arrivalDelayMin) {
        const int late = *arrivalDelayMin;
        if (late > Debrief::kOnTimeMinutes) remark(tl("Arrival"), lateOrEarly(late), -std::min(40, 5 + (late - Debrief::kOnTimeMinutes) / 2));
        else remark(tl("Arrival"), late > 0 ? lateOrEarly(late) : tl("PUNCTUAL"), late > 5 ? 0 : 5);
    }
    const double fpm = log.touchdown.rateFpm;
    const QString landing = describeLanding(fpm);
    remark(tl("Landing"), landing, fpm > kHardLandingFpm ? -35 : fpm > kFirmLandingFpm ? -15 : landing == tl("SMOOTH") ? 5 : 0);
    if (const int bounces = log.touchdown.contacts - 1; bounces > 0) remark(tl("Bounces"), QString::number(bounces), -std::min(15, 5 * bounces));
    if (log.maxBumpG >= 0.5) remark("Turbulence", describeBumps(log.maxBumpG).toUpper(), log.maxBumpG >= 1.0 ? -20 : -8);
    r.points = std::clamp(r.points, 0, 100);
    return r;
}

Debrief buildDebrief(const Mission& mission, const MissionMetrics& plan, const Airport* departure, const Airport* arrival,
                     const QList<TrackPoint>& track, const FlightLog& log, const QString& plannedArrivalIcao) {
    Debrief d;
    const bool diverted = !plannedArrivalIcao.isEmpty();
    if (!mission.postFlight.recorded) return d;
    d.available = true;
    d.measured = log.known();
    if (plan.fuel.available) d.reserveLbs = plan.fuel.reserveFuelLbs;
    const Times t = flightTimes(mission, log);

    // The track has the PC's clock
    const auto sec = [](const FlightMoment& m, const QString& recorded) {
        const QDateTime r = parseUtcDateTime(recorded);
        return m.known() ? m.epochSec : r.isValid() ? r.toSecsSinceEpoch() : 0;
    };
    const PostFlightRecord& r = mission.postFlight;
    const qint64 off = sec(log.offBlock, r.offBlockUtc), up = sec(log.takeoff, r.takeoffUtc);
    const qint64 down = sec(log.landing, r.landingUtc), on = sec(log.onBlock, r.onBlockUtc);
    if (track.size() >= 2 && up > 0 && down > up) {
        d.phases = flightPhases(track, up, down);
        if (!d.phases.isEmpty()) {
            const auto simMinutes = t.minutes(Takeoff, Landing);
            if (t.simulatorClock && simMinutes && std::abs(*simMinutes - static_cast<int>((down - up) / 60)) > 2) {
                d.phaseNote = tl("The phases are timed by the PC's clock: a pause or faster simulation makes them differ from the flight time.");
            }
            if (off > 0 && off < up) d.phases.prepend(makePhase(tl("TAXI OUT"), track, off, up));
            if (on > down) d.phases.append(makePhase(tl("TAXI IN"), track, down, on));
        }
    }

    d.sections << punctuality(t, mission, plan, d);
    d.sections << fuelSection(t, mission, plan, log);
    if (log.landing.known() && !log.landingEstimated) d.sections << landingSection(log, plan, arrival, diverted);
    if (log.takeoff.known()) d.sections << takeoffSection(log, plan, departure);
    if (track.size() >= 2) d.sections << flightSection(track, d.phases, plan, log);

    d.passengers = ratePassengers(mission, log, d.arrivalDelayMin, diverted);
    if (d.passengers) {
        DebriefSection s{tl("PASSENGERS"), {}, {}};
        const int points = d.passengers->points;
        s.rows << DebriefRow{tl("Rating"), {}, starsText(points).toUpper(), {}, points >= 80 ? DebriefTone::Good : points < 60 ? DebriefTone::Bad : DebriefTone::Plain};
        for (const PassengerRating::Remark& x : d.passengers->remarks) {
            s.rows << DebriefRow{x.what, {}, x.how, x.points == 0 ? QString() : (x.points > 0 ? "+" : "") + stars(x.points),
                                 x.points < 0 ? DebriefTone::Bad : x.points > 0 ? DebriefTone::Good : DebriefTone::Plain};
        }
        d.sections << s;
    }

    QStringList head{QString("%1  %2 -> %3").arg(mission.missionCode, departure ? departure->icao : "----", arrival ? arrival->icao : "----")};
    if (diverted) {
        head << tl("DIVERTED FROM ") + plannedArrivalIcao;
        d.sections.first().note = (tl("Diverted: the plan is the one to %1. ").arg(plannedArrivalIcao) + d.sections.first().note).trimmed();
    }
    if (d.departureDelayMin) head << tl("DEPARTED ") + lateOrEarly(*d.departureDelayMin);
    if (d.arrivalDelayMin) head << tl("LANDED ") + lateOrEarly(*d.arrivalDelayMin);
    if (const auto block = t.minutes(OffBlock, OnBlock)) head << tl("BLOCK ") + formatDuration(*block);
    head << tl("FUEL USED %1").arg(weightText(fuelUsedLbs(r)).toUpper());
    if (log.touchdown.contacts > 0 && !log.landingEstimated) {
        d.landingFpm = qRound(log.touchdown.rateFpm);
        const bool heavy = plan.wb.landing.limitLbs > 0 && log.landing.weightLbs > plan.wb.landing.limitLbs;
        head << tl("LANDING %1 FPM, %2").arg(qRound(log.touchdown.rateFpm)).arg(describeLanding(log.touchdown.rateFpm, heavy));
    }
    d.headline = head.join("  |  ");
    return d;
}

QString debriefText(const Debrief& d) {
    QStringList lines{tl("FLIGHT DEBRIEF"), d.headline};
    const auto cells = [](const QString& a, const QString& b, const QString& c, const QString& e) {
        QString line = a.leftJustified(24) + b.leftJustified(18) + c.leftJustified(22) + e;
        while (line.endsWith(' ')) line.chop(1);
        return line;
    };
    for (const DebriefSection& s : d.sections) {
        lines << "" << cells(s.title, tl("PLANNED"), tl("FLOWN"), "");
        for (const DebriefRow& r : s.rows) lines << cells(r.item, r.planned.isEmpty() ? "--" : r.planned, r.flown, r.difference);
        if (!s.note.isEmpty()) lines << s.note;
    }
    if (!d.phases.isEmpty()) {
        lines << "" << cells("PHASE", tl("TIME"), "DISTANCE", tl("FUEL"));
        for (const DebriefPhase& p : d.phases) {
            lines << cells(p.name, formatDuration(p.minutes()), QString("%1 NM").arg(p.nm, 0, 'f', p.nm < 10.0 ? 1 : 0), p.fuelLbs ? lbs(*p.fuelLbs) : "--");
        }
        if (!d.phaseNote.isEmpty()) lines << d.phaseNote;
    }
    return lines.join('\n') + '\n';
}

} // namespace apron
