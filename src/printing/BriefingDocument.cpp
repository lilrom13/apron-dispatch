#include "BriefingDocument.h"
#include "Colours.h"
#include "LoadingGraph.h"
#include "RunwayDiagram.h"
#include "domain/AirportRadio.h"
#include "domain/AirportNotices.h"
#include "domain/Daylight.h"
#include "domain/TechnicalLog.h"
#include "domain/AviationCalc.h"
#include "domain/NavLog.h"
#include "domain/RouteWeather.h"
#include "domain/Language.h"

#include <QAbstractTextDocumentLayout>
#include <QBrush>
#include <QColor>
#include <QDateTime>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QPageLayout>
#include <QPageRanges>
#include <QPagedPaintDevice>
#include <QScreen>
#include <algorithm>
#include <cmath>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextLength>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QTextLayout>
#include <QTextTable>
#include <QTextTableCell>
#include <QTextTableFormat>
#include <QUrl>

namespace apron {

namespace {

QTextCharFormat monoFmt(qreal ptSize, bool bold = false, const QColor& fg = Qt::black) {
    QTextCharFormat f;
    QFont font("Courier New");
    font.setPointSizeF(ptSize);
    font.setWeight(bold ? QFont::Bold : QFont::Normal);
    font.setStyleStrategy(QFont::PreferAntialias);
    f.setFont(font);
    f.setFontPointSize(ptSize);
    f.setForeground(QBrush(fg));
    return f;
}

QTextCharFormat signatureInkFmt(qreal ptSize, const QColor& fg = QColor("#102a68")) {
    QTextCharFormat f;
    QFont font("Segoe Script");
    font.setPointSizeF(ptSize);
    font.setItalic(true);
    font.setBold(true);
    font.setStyleStrategy(QFont::PreferAntialias);
    f.setFont(font);
    f.setFontPointSize(ptSize);
    f.setForeground(QBrush(fg));
    return f;
}

QTextTableFormat gridTableFormat(const QList<qreal>& colPercents, bool borderless = false) {
    QTextTableFormat tf;
    tf.setWidth(QTextLength(QTextLength::PercentageLength, 100.0));
    tf.setBorderCollapse(true);
    tf.setBorder(borderless ? 0.0 : 0.9);
    tf.setBorderBrush(QBrush(QColor("#222222")));
    tf.setCellPadding(5.0);
    tf.setCellSpacing(0.0);
    tf.setTopMargin(5.0);
    tf.setBottomMargin(7.0);
    if (!colPercents.isEmpty()) {
        QList<QTextLength> widths;
        for (qreal p : colPercents) {
            widths.append(QTextLength(QTextLength::PercentageLength, p));
        }
        tf.setColumnWidthConstraints(widths);
    }
    return tf;
}

void writeCell(
    QTextTable* table,
    int row,
    int col,
    const QString& text,
    const QTextCharFormat& fmt,
    Qt::Alignment align = Qt::AlignLeft,
    const QColor& bg = QColor()
) {
    QTextTableCell cell = table->cellAt(row, col);
    if (bg.isValid()) {
        QTextTableCellFormat cf;
        cf.setBackground(QBrush(bg));
        cell.setFormat(cf);
    }
    QTextCursor c = cell.firstCursorPosition();
    QTextBlockFormat bf;
    bf.setAlignment(align);
    bf.setLineHeight(120.0, QTextBlockFormat::ProportionalHeight);
    c.setBlockFormat(bf);
    c.insertText(text, fmt);
}

// Writes the dispatch form, one function per section of the page.
class BriefingWriter {
public:
    BriefingWriter(QTextDocument* doc, const Mission& mission, const MissionInputs& inputs, const MissionMetrics& metrics)
        : mission(mission), inputs(inputs), m(metrics), cur(doc) {}

    void write() {
        banner();
        alerts();
        routing();
        runwaysAndWeather();
        aircraftAndCrew();
        passengers();
        payload();
        fuel();
        weightAndBalance();
        takeoff();
        landing();
        flightProfile();
        remarks();
        postFlight();
        signOff();
    }

private:
    void insertSectionBar(QTextCursor& at, const QString& title);
    void banner();
    void alerts();
    void routing();
    void runwaysAndWeather();
    void aircraftAndCrew();
    void passengers();
    void payload();
    void fuel();
    void weightAndBalance();
    void takeoff();
    void landing();
    void flightProfile();
    void remarks();
    void postFlight();
    void signOff();

    const Mission& mission;
    const MissionInputs& inputs;
    const MissionMetrics& m;
    QTextCursor cur;

    const Airport* dep = inputs.dep;
    const Airport* arr = inputs.arr;
    const Airport* alt = inputs.alt;
    const std::optional<Aircraft> resolvedAc = effectiveAircraft(inputs.ac, inputs.tables);
    const Aircraft* ac = resolvedAc ? &*resolvedAc : nullptr;
    const QString issued = QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm") + "Z";

    const QColor hdrBg = QColor("#efefef");
    const QColor airlineColour{inputs.airlineColour}; // not valid when none is chosen
    const QTextCharFormat fNormal = monoFmt(10.0, false);
    const QTextCharFormat fBold = monoFmt(10.0, true);
    const QTextCharFormat fLabel = monoFmt(9.5, true);
    const QTextCharFormat fTitle = monoFmt(15.0, true);
    const QTextCharFormat fIcao = monoFmt(16.5, true);
};

void BriefingWriter::insertSectionBar(QTextCursor& at, const QString& title) {
    QTextTableFormat tf = gridTableFormat({100.0}, false);
    tf.setTopMargin(8.0);
    tf.setBottomMargin(2.0);
    tf.setCellPadding(4.0);
    tf.setProperty(kSectionHeading, true);
    QTextTable* tbl = at.insertTable(1, 1, tf);
    const QColor bar = airlineColour.isValid() ? airlineColour : QColor("#e2e2e2");
    writeCell(tbl, 0, 0, title, monoFmt(10.5, true, readableOn(bar)), Qt::AlignLeft, bar);
    at.movePosition(QTextCursor::End);
}

void BriefingWriter::banner() {
    // Top Banner
    QTextTableFormat tf = gridTableFormat({58.0, 42.0}, false);
    tf.setBorder(1.2);
    tf.setTopMargin(0.0);
    QTextTable* tbl = cur.insertTable(1, 2, tf);

    QTextCursor lc = tbl->cellAt(0, 0).firstCursorPosition();
    const QImage logo = QImage::fromData(QByteArray::fromBase64(inputs.airlineLogo.toLatin1()), "PNG");
    if (!logo.isNull()) {
        constexpr QSize kLogo(200, 40);
        const QSize size = logo.size().scaled(kLogo, Qt::KeepAspectRatio);
        const QString name = "logo.png";
        cur.document()->addResource(QTextDocument::ImageResource, QUrl(name), logo);
        QTextImageFormat f;
        f.setName(name);
        f.setWidth(size.width());
        f.setHeight(size.height());
        lc.insertImage(f);
        lc.insertText("\n");
    }
    QTextCharFormat fName = fTitle;
    if (airlineColour.isValid() && contrast(airlineColour, Qt::white) >= kReadableContrast) fName.setForeground(airlineColour);
    lc.insertText(inputs.airlineName.toUpper() + "\n", fName);
    lc.insertText(tl("FLIGHT DISPATCH RELEASE & MISSION BRIEFING"), fBold);
    if (!mission.title.isEmpty()) {
        lc.insertText(tl("\nREF: ") + mission.title.toUpper(), fNormal);
    }

    QTextCursor rc = tbl->cellAt(0, 1).firstCursorPosition();
    QTextBlockFormat rbf;
    rbf.setAlignment(Qt::AlignRight);
    rc.setBlockFormat(rbf);
    rc.insertText(mission.missionCode + "\n", fTitle);
    rc.insertText(tl("STATUS: %1 | TYPE: %2\n")
                      .arg(statusText(mission.status).toUpper(), tl(mission.flightType).toUpper()),
                  fBold);
    rc.insertText(tl("ISSUED: ") + issued, fNormal);
    cur.movePosition(QTextCursor::End);
}

void BriefingWriter::alerts() {
    // Operational Alerts
    if (!m.alerts.isEmpty()) {
        insertSectionBar(cur, tl("*** DISPATCH ADVISORIES & LIMITATION CHECKS ***"));
        QTextTable* alertTbl = cur.insertTable(m.alerts.size(), 1, gridTableFormat({100.0}, false));
        for (int i = 0; i < m.alerts.size(); ++i) {
            const auto& a = m.alerts[i];
            const QColor bg = a.level == AlertLevel::Danger ? QColor("#ffe4e4")
                            : a.level == AlertLevel::Warning ? QColor("#ffffcc")
                                                             : QColor("#e8f1fb");
            const QColor fg = a.level == AlertLevel::Danger ? QColor("#900000")
                            : a.level == AlertLevel::Warning ? QColor("#5a4500")
                                                             : QColor("#0a246a");
            const QString lvl = a.level == AlertLevel::Danger ? "DANGER"
                              : a.level == AlertLevel::Warning ? tl("WARNING") : "INFO";
            writeCell(alertTbl, i, 0,
                      tl("[%1] %2: %3").arg(lvl, a.title, a.detail),
                      monoFmt(9.5, true, fg), Qt::AlignLeft, bg);
        }
        cur.movePosition(QTextCursor::End);
    }
}

void BriefingWriter::routing() {
    // 1. Flight Routing & Schedule
    insertSectionBar(
        cur,
        tl("1. FLIGHT ROUTING & SCHEDULE  (%1: %2 NM / %3 KM | TRACK: %4°T)")
            .arg(m.distanceFromRoute ? tl("ROUTE DIST") : tl("GC DIST"))
            .arg(m.distanceNm)
            .arg(m.distanceKm)
            .arg(m.initialBearing, 3, 10, QChar('0')));
    QTextTable* rt = cur.insertTable(1, 3, gridTableFormat({35.0, 30.0, 35.0}, false));

    auto fillApt = [&](int col, const QString& heading, const Airport* apt, const QString& standName, const QDateTime& when) {
        QTextCursor c = rt->cellAt(0, col).firstCursorPosition();
        c.insertText(heading + "\n", fLabel);
        if (!apt) {
            c.insertText("----\n", fIcao);
            c.insertText(tl("UNASSIGNED"), fNormal);
            return;
        }
        c.insertText(apt->icao + (apt->iata.isEmpty() ? "" : "/" + apt->iata) + "\n", fIcao);
        c.insertText(apt->name + "\n", fBold);
        c.insertText(apt->city + ", " + apt->country + "\n", fNormal);
        QString extra;
        if (!standName.isEmpty()) {
            extra = tl("\nSTAND: ") + standName;
            if (const ParkingSpot* sp = apt->findParkingSpot(standName)) {
                extra += tl(" (%1, HDG %2T)")
                             .arg(sp->type.isEmpty() ? tl("ramp") : sp->type)
                             .arg(static_cast<int>(std::lround(sp->headingTrueDeg)), 3, 10, QChar('0'));
            }
        }
        c.insertText(tl("POS: %1 %2\nELEV: %3 FT | RWY: %4%5")
                         .arg(formatCoordinate(apt->latitude, true),
                              formatCoordinate(apt->longitude, false),
                              apt->elevationFt.has_value() ? QString::number(*apt->elevationFt) : "---",
                              longestRunwayFt(*apt).has_value() ? QString::number(*longestRunwayFt(*apt)) + " FT" : "---",
                              extra),
                     monoFmt(9.2));
        if (const LocalTimes local = localTimes(*apt, when); !local.sun.isEmpty()) {
            if (!local.time.isEmpty()) c.insertText(tl("\nLOCAL ") + local.time + (local.night ? tl("  NIGHT") : ""), monoFmt(9.2, true));
            c.insertText("\n" + local.sun + (local.night && local.time.isEmpty() ? tl("  NIGHT") : ""), monoFmt(9.2));
        }
        if (!apt->openingHours.trimmed().isEmpty()) c.insertText(tl("\nOPEN ") + apt->openingHours.trimmed().toUpper() + tl(" LOCAL"), monoFmt(9.2));
    };

    fillApt(0, tl("DEPARTURE"), dep, mission.departureParking, parseUtcDateTime(mission.departureDateTimeUtc));

    QTextCursor mc = rt->cellAt(0, 1).firstCursorPosition();
    QTextBlockFormat cbf;
    cbf.setAlignment(Qt::AlignHCenter);
    mc.setBlockFormat(cbf);
    mc.insertText(tl("SCHEDULE (UTC / ZULU)\n\n"), fLabel);
    mc.insertText(tl("ETD: ") + formatUtcDateTime(mission.departureDateTimeUtc) + "\n", fBold);
    mc.insertText(tl("ETE: ") + formatDuration(m.estimatedMinutes) + "\n", fBold);
    mc.insertText(tl("ETA: ") + formatUtcTimeOnly(m.etaUtc) + "\n\n", fBold);
    mc.insertText(tl("DIST: %1 NM (%2 KM)\nTRK: %3° TRUE")
                      .arg(m.distanceNm)
                      .arg(m.distanceKm)
                      .arg(m.initialBearing, 3, 10, QChar('0')),
                  monoFmt(9.2));

    fillApt(2, tl("ARRIVAL"), arr, mission.arrivalParking, m.etaUtc);
    cur.movePosition(QTextCursor::End);

    if (alt) {
        QTextTable* altTbl = cur.insertTable(1, 2, gridTableFormat({20.0, 80.0}, false));
        writeCell(altTbl, 0, 0, tl("IFR ALTERNATE"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(altTbl, 0, 1,
                  tl("%1%2 - %3 (%4, %5)  |  DIVERSION: %6 NM (%7 KM) / ETE %8  |  ELEV %9 FT | RWY %10")
                      .arg(alt->icao,
                           alt->iata.isEmpty() ? "" : "/" + alt->iata,
                           alt->name, alt->city, alt->country)
                      .arg(m.alternateDistanceNm)
                      .arg(m.alternateDistanceKm)
                      .arg(formatDuration(m.alternateMinutes))
                      .arg(alt->elevationFt.has_value() ? QString::number(*alt->elevationFt) : "---")
                      .arg(longestRunwayFt(*alt).has_value() ? QString::number(*longestRunwayFt(*alt)) + " FT" : "---"),
                  fNormal);
        cur.movePosition(QTextCursor::End);
    }

    if (const QList<AirportRadio> radio = radioOf(inputs, m); !radio.isEmpty()) {
        QTextTable* tbl = cur.insertTable(static_cast<int>(radio.size()), 2, gridTableFormat({20.0, 80.0}, false));
        for (int row = 0; row < radio.size(); ++row) {
            const AirportRadio& r = radio[row];
            writeCell(tbl, row, 0, QString("RADIO %1 (%2)").arg(r.icao, r.role), fLabel, Qt::AlignLeft, hdrBg);
            QStringList parts;
            if (!r.line.isEmpty()) parts << r.line;
            if (!r.landingAid.isEmpty()) parts << QString("RWY %1: %2").arg(r.runway, r.landingAid);
            writeCell(tbl, row, 1, parts.join("\n"), monoFmt(9.2));
        }
        cur.movePosition(QTextCursor::End);
    }

    if (const QList<AirportNotices> notices = noticesOf(inputs, mission); !notices.isEmpty()) {
        QTextTable* tbl = cur.insertTable(static_cast<int>(notices.size()), 2, gridTableFormat({20.0, 80.0}, false));
        for (int row = 0; row < notices.size(); ++row) {
            writeCell(tbl, row, 0, tl("NOTICES %1 (%2)").arg(notices[row].icao, notices[row].place), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(tbl, row, 1, noticeLines(notices[row]).join("\n"), fNormal);
        }
        cur.movePosition(QTextCursor::End);
    }

    if (!inputs.trip.isEmpty()) {
        QTextTable* trip = cur.insertTable(1, 2, gridTableFormat({20.0, 80.0}, false));
        writeCell(trip, 0, 0, tl("TRIP\n") + tripPlace(inputs.trip, mission.id), fLabel, Qt::AlignLeft, hdrBg);
        QStringList lines{tripSummary(inputs.trip)};
        for (const TripLeg& leg : inputs.trip) {
            lines << QString("%1 %2-%3  %4 - %5  %6%7").arg(textLocale().toString(leg.from, "dd MMM").toUpper(), leg.departureIcao, leg.arrivalIcao,
                                                            formatUtcTimeOnly(leg.from), formatUtcTimeOnly(leg.to), leg.missionCode,
                                                            leg.missionId == mission.id ? "  <<" : "");
        }
        writeCell(trip, 0, 1, lines.join("\n"), monoFmt(9.2));
        cur.movePosition(QTextCursor::End);
    }

    // Proposed route and nav log
    if (routeFitsAirports(mission.proposedRoute, inputs.dep, inputs.arr)) {
        const auto& pr = mission.proposedRoute;
        const QString crzTxt = pr.cruisingAltFt >= 10000
            ? QString("FL%1 (%2 FT)").arg(pr.cruisingAltFt / 100).arg(pr.cruisingAltFt)
            : (pr.cruisingAltFt > 0 ? QString("%1 FT").arg(pr.cruisingAltFt) : tl("TBD"));
        const QString fileTag = !pr.origin.isEmpty() ? pr.origin.toUpper()
            : pr.sourceFilePath.isEmpty() ? QString("LITTLE NAVMAP") : QFileInfo(pr.sourceFilePath).fileName();

        insertSectionBar(
            cur,
            tl("PROPOSED ROUTE (%1 | %2 | %3 | %4 NM)")
                .arg(fileTag, pr.flightRules, crzTxt)
                .arg(pr.routeDistanceNm));

        QTextTable* rmeta = cur.insertTable(2, 4, gridTableFormat({16.0, 34.0, 16.0, 34.0}, false));
        writeCell(rmeta, 0, 0, tl("ATS ROUTE"), fLabel, Qt::AlignLeft, hdrBg);
        rmeta->mergeCells(0, 1, 1, 3);
        writeCell(rmeta, 0, 1, pr.routeString.isEmpty() ? "---" : pr.routeString, fBold);

        writeCell(rmeta, 1, 0, tl("DEP / SID"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(rmeta, 1, 1,
                  tl("RWY %1 | SID %2")
                      .arg(pr.departureRunway.isEmpty() ? "---" : pr.departureRunway,
                           pr.sid.isEmpty() ? "---" : pr.sid),
                  fNormal);
        writeCell(rmeta, 1, 2, "STAR / APPR", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(rmeta, 1, 3,
                  QString("STAR %1 | %2")
                      .arg(pr.star.isEmpty() ? "---" : pr.star,
                           pr.approach.isEmpty()
                               ? (pr.destinationRunway.isEmpty() ? "---" : "RWY " + pr.destinationRunway)
                               : pr.approach),
                  fNormal);
        cur.movePosition(QTextCursor::End);

        if (!pr.waypoints.isEmpty()) {
            const QList<NavLogRow> log = buildNavLog(mission, inputs, m);
            QTextTable* nav = cur.insertTable(log.size() + 1, 10, gridTableFormat({12.0, 11.0, 7.0, 8.0, 8.0, 10.0, 10.0, 10.0, 10.0, 14.0}, false));
            nav->setFormat([&] {
                QTextTableFormat f = nav->format();
                f.setHeaderRowCount(1); // again on the next page
                f.setCellPadding(3.5);
                return f;
            }());
            const QStringList titles{tl("IDENT"), tl("VIA"), tl("TRK"), tl("LEG NM"), "TOT NM", tl("LEVEL"), "ETO", tl("FUEL ") + weightUnitName().toUpper(), "MIN " + weightUnitName().toUpper(), tl("ACTUAL")};
            for (int c = 0; c < titles.size(); ++c) writeCell(nav, 0, c, titles[c], monoFmt(8.8, true), Qt::AlignLeft, hdrBg);
            const auto fSmall = monoFmt(9.0);
            for (int i = 0; i < log.size(); ++i) {
                const NavLogRow& r = log[i];
                const bool fuelKnown = r.fuelLbs > 0 || r.minimumFuelLbs > 0;
                const QStringList cells{r.ident,
                                        i == 0 ? "---" : r.airway.isEmpty() ? "DCT" : r.airway,
                                        i == 0 ? "---" : QString("%1").arg(r.trackTrue, 3, 10, QChar('0')),
                                        i == 0 ? "---" : QString::number(qRound(r.legNm)),
                                        QString::number(qRound(r.totalNm)),
                                        formatLevel(r.altitudeFt),
                                        r.etoUtc.isValid() ? formatUtcTimeOnly(r.etoUtc) : "+" + formatDuration(r.minutes),
                                        fuelKnown ? QString::number(shownWeight(r.fuelLbs)) : "---",
                                        fuelKnown ? QString::number(shownWeight(r.minimumFuelLbs)) : "---",
                                        QString()};
                for (int c = 0; c < cells.size(); ++c) writeCell(nav, i + 1, c, cells[c], c == 0 ? monoFmt(9.2, true) : fSmall);
            }
            cur.movePosition(QTextCursor::End);
            cur.insertBlock();
            cur.insertText(tl("ETO = ETD + FLIGHT TIME, WITHOUT TAXI. TRACKS ARE TRUE. MIN = REST OF THE TRIP, ALTERNATE AND RESERVE."), monoFmt(8.0));
            cur.movePosition(QTextCursor::End);
        }
    }
}

void BriefingWriter::runwaysAndWeather() {
    // Runways, wind and weather
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const QString wxTitle = mission.weather.stations.isEmpty()
        ? tl("RUNWAYS & WEATHER  (WEATHER NOT FETCHED)")
        : tl("RUNWAYS & WEATHER  |  WX %1%2")
              .arg(weatherFetchStamp(mission.weather, nowUtc),
                   isWeatherStale(mission.weather, nowUtc) ? tl(" -- STALE") : "");
    insertSectionBar(cur, wxTitle);

    QTextTable* rw = cur.insertTable(3, 4, gridTableFormat({8.0, 30.0, 32.0, 30.0}, false));
    writeCell(rw, 0, 0, "", fLabel, Qt::AlignLeft, hdrBg);
    writeCell(rw, 0, 1, tl("RUNWAY (SOURCE)"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(rw, 0, 2, tl("LENGTH / SURFACE"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(rw, 0, 3, tl("WIND COMPONENTS"), fLabel, Qt::AlignLeft, hdrBg);
    auto fillRwy = [&](int row, const QString& tag, const RunwayPlan& rp) {
        writeCell(rw, row, 0, tag, fBold, Qt::AlignLeft, hdrBg);
        writeCell(rw, row, 1, rp.label(), fBold);
        QString len = "---";
        if (rp.end) {
            len = QString("%1 FT%2 / %3%4")
                      .arg(rp.availableFt)
                      .arg(row == 2 && rp.end->landingDistanceFt != rp.end->lengthFt ? " LDA" : "")
                      .arg(rp.end->surface.isEmpty() ? QString("---") : rp.end->surface.toUpper())
                      .arg(rp.end->headingEstimated ? tl(" (HDG EST.)") : "");
        } else if (rp.availableFt > 0) {
            len = tl("%1 FT (LONGEST)").arg(rp.availableFt);
        }
        writeCell(rw, row, 2, len, fNormal);
        writeCell(rw, row, 3, formatWindComponents(rp), fNormal);
    };
    fillRwy(1, "DEP", m.depRunway);
    fillRwy(2, "ARR", m.arrRunway);
    cur.movePosition(QTextCursor::End);

    constexpr QSize kDiagram(640, 92);
    const QImage diagram = runwayDiagramStrip(inputs, m, mission.weather, kDiagram, 3.0); // sharp on paper
    if (!diagram.isNull()) {
        const QString name = "runways.png";
        cur.document()->addResource(QTextDocument::ImageResource, QUrl(name), diagram);
        QTextImageFormat f;
        f.setName(name);
        f.setWidth(kDiagram.width());
        f.setHeight(kDiagram.height());
        cur.insertImage(f);
    }

    if (!mission.weather.stations.isEmpty()) {
        const int stations = mission.weather.stations.size();
        QTextTable* wx = cur.insertTable(stations + (m.cruiseWind ? 1 : 0), 2, gridTableFormat({14.0, 86.0}, false));
        for (int i = 0; i < mission.weather.stations.size(); ++i) {
            const StationWeather& st = mission.weather.stations[i];
            const QColor catBg = st.flightCategory == "LIFR" ? QColor("#f6d8f6")
                               : st.flightCategory == "IFR" ? QColor("#ffe4e4")
                               : st.flightCategory == "MVFR" ? QColor("#e4ecff")
                                                             : QColor("#e8f6e8");
            const QString obs = metarObservedLabel(st);
            writeCell(wx, i, 0,
                      QString("%1\n%2%3").arg(st.icao, st.flightCategory.isEmpty() ? "---" : st.flightCategory,
                                               obs.isEmpty() ? QString() : "\nOBS " + obs),
                      fBold, Qt::AlignLeft, catBg);
            QTextCursor c = wx->cellAt(i, 1).firstCursorPosition();
            c.insertText("METAR ", fLabel);
            c.insertText(st.metarRaw.isEmpty() ? tl("NOT AVAILABLE") : st.metarRaw, monoFmt(9.2));
            c.insertText("\nTAF   ", fLabel);
            c.insertText(st.tafRaw.isEmpty() ? tl("NOT AVAILABLE") : st.tafRaw, monoFmt(9.0));
            for (const QString& line : m.forecastLines(st.icao)) c.insertText("\n" + line, monoFmt(9.2, true));
        }
        if (m.cruiseWind) {
            const RouteForecast& route = mission.weather.route;
            writeCell(wx, stations, 0, tl("ROUTE\nFOR ") + route.validUtc.mid(11), fBold, Qt::AlignLeft, hdrBg);
            QStringList text{routeWindText(route, m.cruiseAltitudeFt).toUpper() +
                             (mission.estimatedFlightMinutes ? "" : tl(", counted in the time and the fuel"))};
            for (const RouteHazard& h : m.routeHazards) text << hazardText(h);
            writeCell(wx, stations, 1, text.join("\n"), monoFmt(9.2));
        }
        cur.movePosition(QTextCursor::End);
    }
}

void BriefingWriter::aircraftAndCrew() {
    // 2. Aircraft, Crew & Handling
    insertSectionBar(cur, tl("2. AIRCRAFT, FLIGHT CREW & HANDLING"));
    const QString depFbo = !mission.departureFbo.isEmpty()
        ? mission.departureFbo
        : (dep && !dep->fboName.isEmpty() ? dep->fboName : tl("TBD"));
    const QString arrFbo = !mission.arrivalFbo.isEmpty()
        ? mission.arrivalFbo
        : (arr && !arr->fboName.isEmpty() ? arr->fboName : tl("TBD"));

    QTextTable* tbl = cur.insertTable(4, 4, gridTableFormat({18.0, 32.0, 18.0, 32.0}, false));
    writeCell(tbl, 0, 0, tl("AIRCRAFT"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 0, 1, ac ? QString("%1 - %2 (%3)").arg(ac->tailNumber, ac->model, tl(ac->category)) : tl("UNASSIGNED"), fBold);
    writeCell(tbl, 0, 2, tl("DEP FBO"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 0, 3, depFbo, fNormal);

    writeCell(tbl, 1, 0, tl("PERFORMANCE"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 1, 1, ac ? tl("%1 KTAS | RNG %2 NM | MIN RWY %3 FT")
                                  .arg(ac->cruiseSpeedKts).arg(ac->maxRangeNm).arg(ac->minRunwayFt)
                            : "---", fNormal);
    writeCell(tbl, 1, 2, tl("ARR FBO"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 1, 3, arrFbo, fNormal);

    writeCell(tbl, 2, 0, tl("PIC / CAPT"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 2, 1, crewNameWithLicence(mission.captainName, inputs.picLicence, tl("TBD")), fNormal);
    writeCell(tbl, 2, 2, tl("CATERING"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 2, 3, mission.cateringNotes.isEmpty() ? tl("Standard cabin service") : mission.cateringNotes, fNormal);

    writeCell(tbl, 3, 0, tl("SIC / F/O"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 3, 1, crewNameWithLicence(mission.firstOfficerName, inputs.sicLicence, tl("N/A (Single-Pilot)")), fNormal);
    writeCell(tbl, 3, 2, tl("GROUND TRANS"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 3, 3, mission.groundTransportNotes.isEmpty() ? tl("None specified") : mission.groundTransportNotes, fNormal);
    cur.movePosition(QTextCursor::End);
    const QList<Defect> defects = ac ? unfixedDefects(*ac) : QList<Defect>{};
    if (defects.isEmpty()) return;
    QStringList lines;
    for (const Defect& d : defects) lines << defectText(d, parseUtcDateTime(mission.departureDateTimeUtc).date());
    QTextTable* log = cur.insertTable(1, 2, gridTableFormat({18.0, 82.0}, false));
    writeCell(log, 0, 0, tl("TECHNICAL LOG"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(log, 0, 1, lines.join("\n"), fNormal);
    cur.movePosition(QTextCursor::End);
}

void BriefingWriter::passengers() {
    // 3. Passenger Manifest
    insertSectionBar(
        cur,
        tl("3. PASSENGER MANIFEST  (TOTAL: %1 PAX%2)")
            .arg(m.paxCount)
            .arg(ac ? QString(" / MAX %1").arg(ac->maxPassengers) : ""));
    if (mission.passengers.isEmpty()) {
        QTextTable* tbl = cur.insertTable(1, 1, gridTableFormat({100.0}, false));
        writeCell(tbl, 0, 0, tl("NIL PAX -- FERRY / POSITIONING / CARGO-ONLY FLIGHT."), fNormal);
    } else {
        QTextTable* tbl = cur.insertTable(
            mission.passengers.size() + 1, 7, gridTableFormat({6.0, 23.0, 10.0, 15.0, 10.0, 12.0, 24.0}, false));
        writeCell(tbl, 0, 0, tl("NO."), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 1, tl("FULL NAME"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 2, tl("ROLE"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 3, tl("DOC / PASSPORT"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 4, tl("WEIGHT"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 5, tl("BAGGAGE"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(tbl, 0, 6, tl("REMARKS"), fLabel, Qt::AlignLeft, hdrBg);

        for (int i = 0; i < mission.passengers.size(); ++i) {
            const auto& p = mission.passengers[i];
            const QString bagTxt = loadText(p.baggageKg) + (p.hasCarryOn ? " (CO)" : "");
            writeCell(tbl, i + 1, 0, QString("%1").arg(i + 1, 2, 10, QChar('0')), fNormal);
            writeCell(tbl, i + 1, 1, p.fullName, fBold);
            writeCell(tbl, i + 1, 2, tl(p.role).toUpper(), fNormal);
            writeCell(tbl, i + 1, 3, p.documentRef.isEmpty() ? "---" : p.documentRef, fNormal);
            writeCell(tbl, i + 1, 4, loadText(p.weightKg), fNormal);
            writeCell(tbl, i + 1, 5, bagTxt, fNormal);
            writeCell(tbl, i + 1, 6, p.notes.isEmpty() ? "---" : p.notes, fNormal);
        }
    }
    cur.movePosition(QTextCursor::End);
    if (!mission.passengerNotes.isEmpty()) {
        cur.insertBlock();
        cur.insertText(tl("PAX / BOARDING NOTES: "), fBold);
        cur.insertText(mission.passengerNotes, fNormal);
    }
}

void BriefingWriter::payload() {
    // 4. Payload & Weight Summary
    insertSectionBar(
        cur,
        tl("4. PAYLOAD & WEIGHT SUMMARY  (PAYLOAD: %1)")
            .arg(mission.payload.hasPayload ? tl("ACTIVE") : tl("NONE")));
    QTextTable* tbl = cur.insertTable(3, 4, gridTableFormat({21.0, 36.0, 20.0, 23.0}, false));
    writeCell(tbl, 0, 0, tl("CARGO DESC"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 0, 1, mission.payload.hasPayload
                             ? (mission.payload.description.isEmpty() ? tl("DEDICATED CARGO") : mission.payload.description)
                             : tl("NONE"), fBold);
    writeCell(tbl, 0, 2, tl("CARGO WEIGHT"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 0, 3, loadInBothUnits(m.cargoWeightKg).toUpper(), fNormal);

    writeCell(tbl, 1, 0, tl("SPECIAL HANDLING"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 1, 1, mission.payload.hasPayload && !mission.payload.specialHandling.isEmpty()
                             ? mission.payload.specialHandling : "---", fNormal);
    writeCell(tbl, 1, 2, tl("BAGGAGE WEIGHT"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 1, 3, loadInBothUnits(m.baggageWeightKg).toUpper(), fNormal);

    writeCell(tbl, 2, 0, tl("EST. PAX WEIGHT"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 2, 1, tl("%1 (%2 PAX, MANIFEST WEIGHTS)").arg(loadText(m.estimatedPaxWeightKg).toUpper()).arg(m.paxCount), fNormal);
    writeCell(tbl, 2, 2, tl("TOTAL EST. LOAD"), fLabel, Qt::AlignLeft, hdrBg);
    writeCell(tbl, 2, 3, loadText(m.totalLoadKg).toUpper() +
                             (ac ? QString(" / %1 MAX").arg(loadText(ac->maxPayloadKg).toUpper()) : QString()), fBold);
    cur.movePosition(QTextCursor::End);
}

void BriefingWriter::fuel() {
    // 4B. Fuel Loading & Weight Plan
    if (m.fuel.available) {
        insertSectionBar(
            cur,
            tl("FUEL LOADING PLAN (%1 | %2)")
                .arg(m.fuel.sourceLabel.toUpper())
                .arg(inputs.tables && inputs.tables->avgas() ? "AVGAS" : "JET-A1"));
        const QString uplift = describeUplift(m.fuel).toUpper();
        const int fRows = (m.fuel.estimatedTowLbs > 0 ? 4 : 3) + (alt ? 1 : 0) + (m.fuel.routing.minutes > 0 ? 1 : 0) + (m.fuel.extraFuelLbs > 0 ? 1 : 0) +
                          (uplift.isEmpty() ? 0 : 1);
        QTextTable* ftbl = cur.insertTable(fRows, 4, gridTableFormat({21.0, 29.0, 21.0, 29.0}, false));
        int rowIdx = 0;
        writeCell(ftbl, rowIdx, 0, tl("TAXI FUEL"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 1, weightInBothUnits(m.fuel.taxiFuelLbs).toUpper(), fNormal);
        writeCell(ftbl, rowIdx, 2, tl("TRIP FUEL"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 3, weightInBothUnits(m.fuel.tripFuelLbs).toUpper(), fBold);
        ++rowIdx;

        writeCell(ftbl, rowIdx, 0, tl("CONTINGENCY (%1%)").arg(m.fuel.contingencyPercent, 0, 'f', 0), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 1, weightInBothUnits(m.fuel.contingencyFuelLbs).toUpper(), fNormal);
        writeCell(ftbl, rowIdx, 2, tl("RESERVE FUEL"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 3, weightInBothUnits(m.fuel.reserveFuelLbs).toUpper(), fNormal);
        ++rowIdx;

        if (const QString routing = describeRouting(m.fuel.routing); !routing.isEmpty()) {
            writeCell(ftbl, rowIdx, 0, tl("TRIP INCLUDES"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 1, routing, fNormal);
            ftbl->mergeCells(rowIdx, 1, 1, 3);
            ++rowIdx;
        }

        if (alt) {
            writeCell(ftbl, rowIdx, 0, tl("ALTERNATE FUEL"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 1, weightInBothUnits(m.fuel.alternateFuelLbs).toUpper(), fBold);
            writeCell(ftbl, rowIdx, 2, tl("ALT DIVERSION"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 3, QString("%1 -> %2 (%3 NM / %4)")
                                           .arg(arr ? arr->icao : "ARR", alt->icao)
                                           .arg(m.alternateDistanceNm)
                                           .arg(formatDuration(m.alternateMinutes)), fNormal);
            ++rowIdx;
        }

        if (m.fuel.extraFuelLbs > 0) {
            writeCell(ftbl, rowIdx, 0, tl("EXTRA FUEL"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 1, weightInBothUnits(m.fuel.extraFuelLbs).toUpper(), fNormal);
            ftbl->mergeCells(rowIdx, 1, 1, 3);
            ++rowIdx;
        }

        writeCell(ftbl, rowIdx, 0, tl("FUEL TO LOAD"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 1, QString("%1, ~%2").arg(weightInBothUnits(m.fuel.totalRequiredLbs).toUpper()).arg(volumeText(m.fuel.totalRequiredGal).toUpper()), fBold);
        writeCell(ftbl, rowIdx, 2, tl("USABLE / MARGIN"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ftbl, rowIdx, 3, tl("%1 (MARGIN %2)").arg(weightText(m.fuel.usableFuelLbs).toUpper(), signedWeight(m.fuel.marginLbs).toUpper()),
                  m.fuel.marginLbs < 0 ? monoFmt(10.0, true, QColor("#900000")) : fBold);
        ++rowIdx;

        if (!uplift.isEmpty()) {
            writeCell(ftbl, rowIdx, 0, tl("REFUEL"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 1, uplift, fNormal);
            ftbl->mergeCells(rowIdx, 1, 1, 3);
            ++rowIdx;
        }

        if (m.fuel.estimatedTowLbs > 0) {
            const bool overMtow = (m.fuel.mtowLbs > 0 && m.fuel.estimatedTowLbs > m.fuel.mtowLbs);
            writeCell(ftbl, rowIdx, 0, tl("EST. TAKEOFF WT"), fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 1, weightInBothUnits(m.fuel.estimatedTowLbs).toUpper(),
                      overMtow ? monoFmt(10.0, true, QColor("#900000")) : fBold);
            writeCell(ftbl, rowIdx, 2, "BOW / MTOW", fLabel, Qt::AlignLeft, hdrBg);
            writeCell(ftbl, rowIdx, 3, QString("BOW %1 | MTOW %2").arg(shownWeight(m.fuel.estimatedBowLbs)).arg(weightText(m.fuel.mtowLbs).toUpper()), fNormal);
        }
        cur.movePosition(QTextCursor::End);
    }
}

void BriefingWriter::weightAndBalance() {
    // 4D. Weight & Balance
    if (m.wb.available) {
        insertSectionBar(cur, tl("WEIGHT & BALANCE (%1)").arg(m.wb.cgComputed ? tl("WEIGHTS + CG") : tl("WEIGHTS ONLY - CG NOT COMPUTED")));
        QTextTable* wt = cur.insertTable(5, 5, gridTableFormat({20.0, 18.0, 18.0, 18.0, 26.0}, false));
        writeCell(wt, 0, 0, tl("CONDITION"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(wt, 0, 1, tl("WEIGHT"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(wt, 0, 2, tl("LIMIT"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(wt, 0, 3, tl("MARGIN"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(wt, 0, 4, tl("CG (IN AFT DATUM) / LIMITS"), fLabel, Qt::AlignLeft, hdrBg);
        const QList<const WbCondition*> conds = {&m.wb.zeroFuel, &m.wb.ramp, &m.wb.takeoff, &m.wb.landing};
        for (int i = 0; i < conds.size(); ++i) {
            const WbCondition& c = *conds[i];
            const bool bad = c.overWeight();
            const bool cgBad = c.cgOutOfLimits();
            writeCell(wt, i + 1, 0, c.label, fBold, Qt::AlignLeft, hdrBg);
            writeCell(wt, i + 1, 1, weightText(c.weightLbs).toUpper(), bad ? monoFmt(10.0, true, QColor("#900000")) : fBold);
            writeCell(wt, i + 1, 2, c.limitLbs > 0 ? weightText(c.limitLbs).toUpper() : QString("---"), fNormal);
            writeCell(wt, i + 1, 3, c.limitLbs > 0 ? signedWeight(c.marginLbs()).toUpper() : QString("---"),
                      bad ? monoFmt(10.0, true, QColor("#900000")) : fNormal);
            QString cg = "---";
            if (c.cgArmIn) {
                cg = QString("%1").arg(*c.cgArmIn, 0, 'f', 1);
                if (c.fwdLimitIn && c.aftLimitIn) {
                    cg += QString(" (%1 - %2)").arg(*c.fwdLimitIn, 0, 'f', 1).arg(*c.aftLimitIn, 0, 'f', 1);
                }
                if (cgBad) cg += tl(" OUT");
            }
            writeCell(wt, i + 1, 4, cg, cgBad ? monoFmt(10.0, true, QColor("#900000")) : fNormal);
        }
        cur.movePosition(QTextCursor::End);
        if (!m.wb.loads.isEmpty()) {
            QStringList parts;
            for (const auto& l : m.wb.loads) {
                parts << QString("%1 %2%3").arg(l.name).arg(weightText(l.lbs).toUpper()).arg(l.overloaded() ? QString(" (MAX %1!)").arg(shownWeight(l.maxLbs)) : QString());
            }
            cur.insertBlock();
            cur.insertText(tl("LOAD DISTRIBUTION: "), fBold);
            cur.insertText(parts.join("  |  "), fNormal);
        }
        constexpr QSize kGraph(480, 210);
        const QImage graph = m.wb.cgComputed ? loadingGraph(m.wb, kGraph, 3.0) : QImage();
        if (!graph.isNull()) {
            const QString name = "loading.png";
            cur.document()->addResource(QTextDocument::ImageResource, QUrl(name), graph);
            QTextImageFormat f;
            f.setName(name);
            f.setWidth(kGraph.width());
            f.setHeight(kGraph.height());
            cur.insertBlock();
            cur.insertImage(f);
        }
    }
}

void BriefingWriter::takeoff() {
    // 4C. Takeoff data and flight profile (only for aircraft with performance tables)
    if (m.takeoff.has_value() && m.takeoff->valid) {
        const auto& to = *m.takeoff;
        const auto orDash = [](const QString& text, bool known) { return known ? text : QString("---"); };
        const QString returnSpeeds = orDash(QString("%1 / %2 KIAS").arg(to.returnVappKias).arg(to.returnVrefKias),
                                            to.returnVrefKias > 0);
        insertSectionBar(
            cur,
            tl("TAKEOFF SPEEDS & FIELD LENGTH (%1 | FLAPS %2%3 | PA %4 FT | OAT %5 C %6 | TOW %7)").arg(to.tablesName.toUpper(), to.flaps.toUpper(), to.antiIce ? tl(" | ANTI-ICE ON") : "").arg(to.inputPressureAltFt).arg(to.inputOatC).arg(m.takeoffConditions.sourceLabel()).arg(weightText(to.inputWeightLbs).toUpper()));
        QTextTable* ttbl = cur.insertTable(2, 6, gridTableFormat({14.0, 14.0, 14.0, 14.0, 22.0, 22.0}, false));
        writeCell(ttbl, 0, 0, "V1 (KIAS)", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ttbl, 0, 1, "VR (KIAS)", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ttbl, 0, 2, "V2 (KIAS)", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ttbl, 0, 3, "VENR (KIAS)", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ttbl, 0, 4, tl("T/O FIELD LENGTH"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ttbl, 0, 5, tl("RETURN VAPP / VREF"), fLabel, Qt::AlignLeft, hdrBg);

        if (to.exceedsLimit) {
            const auto errFmt = monoFmt(10.0, true, QColor("#900000"));
            for (int c = 0; c < 4; ++c) writeCell(ttbl, 1, c, "---", errFmt);
            writeCell(ttbl, 1, 4, to.outOfChart ? tl("OUTSIDE CHART") : tl("EXCEEDS LIMIT"), errFmt);
            writeCell(ttbl, 1, 5, returnSpeeds, fNormal);
        } else {
            const bool shortRwy = (to.runwayAvailableFt > 0 && to.runwayMarginFt < 0);
            writeCell(ttbl, 1, 0, QString::number(to.v1Kias), monoFmt(10.5, true, QColor("#0a246a")));
            writeCell(ttbl, 1, 1, QString::number(to.vrKias), monoFmt(10.5, true, QColor("#0a246a")));
            writeCell(ttbl, 1, 2, QString::number(to.v2Kias), monoFmt(10.5, true, QColor("#0a246a")));
            writeCell(ttbl, 1, 3, orDash(QString::number(to.enrouteClimbKias), to.enrouteClimbKias > 0), fBold);
            writeCell(ttbl, 1, 4,
                      QString("%1 FT%2")
                          .arg(to.fieldLengthFt)
                          .arg(to.runwayAvailableFt > 0
                                   ? tl(" (MGN %1%2)").arg(to.runwayMarginFt >= 0 ? "+" : "").arg(to.runwayMarginFt)
                                   : ""),
                      shortRwy ? monoFmt(10.0, true, QColor("#900000")) : fBold);
            writeCell(ttbl, 1, 5, returnSpeeds, fNormal);
        }
        cur.movePosition(QTextCursor::End);
        if (!to.limitReason.isEmpty()) {
            cur.insertBlock();
            cur.insertText(tl("LIMIT: "), monoFmt(9.5, true, QColor("#900000")));
            cur.insertText(to.limitReason, monoFmt(9.5, false, QColor("#900000")));
        }
        if (m.takeoffConditions.qnhHpa) {
            cur.insertBlock();
            cur.insertText(tl("CONDITIONS: ELEV %1 FT | QNH %2 HPA | PA %3 FT | OAT %4 C (%5)")
                               .arg(m.takeoffConditions.elevationFt)
                               .arg(*m.takeoffConditions.qnhHpa, 0, 'f', 0)
                               .arg(m.takeoffConditions.pressureAltFt)
                               .arg(m.takeoffConditions.oatC)
                               .arg(m.takeoffConditions.sourceLabel()),
                           monoFmt(9.2));
        }
        QStringList more;
        const QString state = runwayStateLabel(to.runway, m.depSurface);
        if (!state.isEmpty() && to.notCounted.isEmpty()) more << tl("RUNWAY: ") + state;
        if (!to.notCounted.isEmpty()) more << tl("NOT COUNTED: ") + to.notCounted.join(", ").toUpper();
        if (!m.takeoffLimits.isEmpty()) {
            const WeightLimit& lowest = m.takeoffLimits.first();
            more << QString("MAX TOW %1 (%2)").arg(weightText(lowest.lbs).toUpper()).arg(lowest.reason);
        }
        if (m.climbOutPercent) more << tl("ONE ENGINE: CLIMB-OUT %1 %").arg(*m.climbOutPercent, 0, 'f', 1);
        if (m.oneEngineCeilingFt > 0) more << tl("CEILING %1 FT").arg(m.oneEngineCeilingFt);
        if (!more.isEmpty()) {
            cur.insertBlock();
            cur.insertText(more.join(" | "), monoFmt(9.2));
        }
    }
}

void BriefingWriter::landing() {
    if (!m.landing || !m.landing->valid) return;
    const LandingResult& ld = *m.landing;
    insertSectionBar(cur, tl("LANDING SPEEDS & DISTANCE (%1 | FLAPS %2 | PA %3 FT | OAT %4 C %5 | LDW %6)").arg(ld.tablesName.toUpper(), ld.flaps.toUpper()).arg(ld.inputPressureAltFt).arg(ld.inputOatC).arg(m.landingConditions.sourceLabel()).arg(weightText(ld.inputWeightLbs).toUpper()));
    QTextTable* tbl = cur.insertTable(2, 5, gridTableFormat({14.0, 14.0, 22.0, 28.0, 22.0}, false));
    const QStringList titles{"VAPP (KIAS)", "VREF (KIAS)", tl("LANDING DISTANCE"), tl("RUNWAY NEEDED TO PLAN"), tl("MAX LANDING WT")};
    for (int c = 0; c < titles.size(); ++c) writeCell(tbl, 0, c, titles[c], fLabel, Qt::AlignLeft, hdrBg);
    const auto red = monoFmt(10.0, true, QColor("#900000"));
    const bool ok = ld.hasFigures();
    writeCell(tbl, 1, 0, ok ? QString::number(ld.vappKias) : QString("---"), ok ? monoFmt(10.5, true, QColor("#0a246a")) : red);
    writeCell(tbl, 1, 1, ok ? QString::number(ld.vrefKias) : QString("---"), ok ? monoFmt(10.5, true, QColor("#0a246a")) : red);
    writeCell(tbl, 1, 2, ok ? QString("%1 FT").arg(ld.distanceFt) : tl("NO FIGURE"), !ok || ld.tooLong() ? red : fBold);
    writeCell(tbl, 1, 3,
              ok ? QString("%1 FT%2").arg(ld.planningDistanceFt)
                       .arg(ld.runwayAvailableFt > 0 ? tl(" OF %1 FT").arg(ld.runwayAvailableFt) : "")
                 : QString("---"),
              !ok || ld.overPlanning() ? red : fBold);
    writeCell(tbl, 1, 4, ld.weightLimitLbs ? weightText(*ld.weightLimitLbs).toUpper() : QString("---"),
              ld.weightLimitLbs && ld.inputWeightLbs > *ld.weightLimitLbs ? red : fNormal);
    cur.movePosition(QTextCursor::End);
    if (!ld.limitReason.isEmpty()) {
        cur.insertBlock();
        cur.insertText(tl("LIMIT: "), monoFmt(9.5, true, QColor("#900000")));
        cur.insertText(ld.limitReason, monoFmt(9.5, false, QColor("#900000")));
    }
    QStringList more;
    const QString state = runwayStateLabel(ld.runway, m.arrSurface);
    if (!state.isEmpty() && ld.notCounted.isEmpty()) more << tl("RUNWAY: ") + state;
    if (!ld.notCounted.isEmpty()) more << tl("NOT COUNTED: ") + ld.notCounted.join(", ").toUpper();
    if (m.missedApproachPercent) more << tl("GO-AROUND WITH ONE ENGINE %1 %").arg(*m.missedApproachPercent, 0, 'f', 1);
    if (!more.isEmpty()) {
        cur.insertBlock();
        cur.insertText(more.join(" | "), monoFmt(9.2));
    }
}

void BriefingWriter::flightProfile() {
    if (m.flightProfile.has_value() && m.flightProfile->valid) {
        const auto& p = *m.flightProfile;
        insertSectionBar(
            cur,
            tl("PERFORMANCE PROFILE (%1 | FL%2 | EST TOW %3 | ISA 0 C%4)").arg(p.tablesName.toUpper()).arg(p.cruiseAltitudeFt / 100).arg(weightText(p.takeoffWeightLbs).toUpper()).arg(p.antiIce ? tl(" | ANTI-ICE ON") : ""));
        QTextTable* ctbl = cur.insertTable(4, 5, gridTableFormat({18.0, 14.0, 14.0, 14.0, 40.0}, false));
        writeCell(ctbl, 0, 0, "PHASE", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ctbl, 0, 1, tl("TIME"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ctbl, 0, 2, "DIST", fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ctbl, 0, 3, tl("FUEL"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(ctbl, 0, 4, tl("SCHEDULE / POWER"), fLabel, Qt::AlignLeft, hdrBg);

        writeCell(ctbl, 1, 0, tl("CLIMB"), fBold);
        writeCell(ctbl, 1, 1, QString("%1 min").arg(p.climbMin), fNormal);
        writeCell(ctbl, 1, 2, QString("%1 NM").arg(p.climbNm), fNormal);
        writeCell(ctbl, 1, 3, weightText(p.climbFuelLbs).toUpper(), fNormal);
        writeCell(ctbl, 1, 4, QString("%1TOC %2 FPM").arg(p.climbSchedule.isEmpty() ? QString() : p.climbSchedule + " | ").arg(p.climbTopFpm), fNormal);

        writeCell(ctbl, 2, 0, tl("CRUISE FL%1").arg(p.cruiseAltitudeFt / 100), fBold);
        writeCell(ctbl, 2, 1, QString("%1 min").arg(p.cruiseMin), fNormal);
        writeCell(ctbl, 2, 2, QString("%1 NM").arg(p.cruiseNm), fNormal);
        writeCell(ctbl, 2, 3, weightText(p.cruiseFuelLbs).toUpper(), fNormal);
        writeCell(ctbl, 2, 4, QString("%1 KTAS | M%2 | %3 KIAS | %4% N1 | %5").arg(p.cruiseKtas).arg(p.cruiseMach, 0, 'f', 2).arg(p.cruiseKias).arg(p.cruiseN1, 0, 'f', 1).arg(flowText(p.cruiseFuelFlowLph).toUpper()), fNormal);

        writeCell(ctbl, 3, 0, tl("DESCENT"), fBold);
        writeCell(ctbl, 3, 1, QString("%1 min").arg(p.descentMin, 0, 'f', 1), fNormal);
        writeCell(ctbl, 3, 2, QString("%1 NM").arg(p.descentNm), fNormal);
        writeCell(ctbl, 3, 3, weightText(p.descentFuelLbs).toUpper(), fNormal);
        writeCell(ctbl, 3, 4, tl("%1 @ %2 KIAS | HOLD 5K: %3").arg(p.descentMode.toUpper()).arg(p.descentStartKias).arg(flowText(p.holdingLph).toUpper()), fNormal);
        cur.movePosition(QTextCursor::End);
    }
}

void BriefingWriter::remarks() {
    // 5. Operational & Airfield Remarks
    insertSectionBar(cur, tl("5. OPERATIONAL & AIRFIELD REMARKS"));
    QTextTable* tbl = cur.insertTable(1, 1, gridTableFormat({100.0}, false));
    QTextCursor c = tbl->cellAt(0, 0).firstCursorPosition();
    c.insertText(tl("DISPATCH NOTES: "), fBold);
    c.insertText(mission.operationalNotes.isEmpty() ? tl("NIL SPECIAL REMARKS.") : mission.operationalNotes, fNormal);
    if (dep && !dep->notes.isEmpty()) {
        c.insertText("\n" + dep->icao + tl(" NOTE: "), fBold);
        c.insertText(dep->notes, fNormal);
    }
    if (arr && !arr->notes.isEmpty()) {
        c.insertText("\n" + arr->icao + tl(" NOTE: "), fBold);
        c.insertText(arr->notes, fNormal);
    }
    cur.movePosition(QTextCursor::End);
}

void BriefingWriter::postFlight() {
    // Post-flight actuals
    if (mission.postFlight.recorded) {
        const PostFlightRecord& pf = mission.postFlight;
        const auto block = blockMinutes(pf);
        const auto air = airborneMinutes(pf);
        insertSectionBar(cur, tl("POST-FLIGHT (ACTUALS)") + (inputs.landedIcao.isEmpty() ? QString() : tl(" - DIVERTED TO ") + inputs.landedIcao));
        QTextTable* pt = cur.insertTable(3, 4, gridTableFormat({18.0, 32.0, 18.0, 32.0}, false));
        writeCell(pt, 0, 0, tl("OFF / ON BLOCK"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 0, 1, QString("%1 / %2").arg(formatUtcDateTime(pf.offBlockUtc), formatUtcDateTime(pf.onBlockUtc)), fNormal);
        writeCell(pt, 0, 2, tl("BLOCK / FLIGHT"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 0, 3, QString("%1 / %2").arg(block ? formatDuration(*block) : QString("--"),
                                                  air ? formatDuration(*air) : QString("--")), fBold);
        writeCell(pt, 1, 0, tl("FUEL OUT / IN"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 1, 1, QString("%1 / %2").arg(shownWeight(pf.fuelOutLbs)).arg(weightText(pf.fuelInLbs).toUpper()), fNormal);
        writeCell(pt, 1, 2, tl("FUEL USED"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 1, 3, QString("%1%2").arg(weightText(fuelUsedLbs(pf)).toUpper()).arg(m.fuel.available ? tl(" (PLAN TAXI+TRIP %1)").arg(shownWeight(m.fuel.taxiFuelLbs + m.fuel.tripFuelLbs)) : QString()), fBold);
        writeCell(pt, 2, 0, tl("CREW / LDG"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 2, 1, tl("PIC %1%2 | %3 LDG").arg(pf.actualPic, pf.actualSic.isEmpty() ? QString() : tl(" / SIC ") + pf.actualSic)
                                .arg(pf.landings), fNormal);
        writeCell(pt, 2, 2, tl("REMARKS"), fLabel, Qt::AlignLeft, hdrBg);
        writeCell(pt, 2, 3, pf.remarks.isEmpty() ? tl("NIL") : pf.remarks, fNormal);
        cur.movePosition(QTextCursor::End);
    }
}

void BriefingWriter::signOff() {
    // Sign-off block (populates handwritten-style ink signatures & dispatch stamp once Briefed)
    const SignOffBlock so = signOffBlock(mission, issued);
    const bool isSigned = so.isSigned;

    QTextTableFormat tf = gridTableFormat({33.3, 33.3, 33.4}, true);
    tf.setTopMargin(16.0);
    QTextTable* sig = cur.insertTable(1, 3, tf);

    if (isSigned) {
        const QString disp = so.dispatcher;
        const QString lic = so.license;
        const QString pic = so.pic;
        const QString stamp = so.stampUtc;
        const QString rel = so.releaseCode;

        auto fillSignedCell = [&](int col, const QString& sigLine, const QTextCharFormat& sigFmt,
                                  const QString& subLine, const QString& caption) {
            QTextCursor c = sig->cellAt(0, col).firstCursorPosition();
            QTextBlockFormat bf;
            bf.setLineHeight(115.0, QTextBlockFormat::ProportionalHeight);
            c.setBlockFormat(bf);
            c.insertText(sigLine + "\n", sigFmt);
            c.insertText("____________________________\n", monoFmt(8.5, false, QColor("#333333")));
            c.insertText(caption + "\n", monoFmt(8.5, true));
            c.insertText(subLine, monoFmt(8.0, false, QColor("#224466")));
        };

        fillSignedCell(0, disp, signatureInkFmt(12.5, QColor("#102a68")),
                       tl("LIC: %1 [E-SIGNED]").arg(lic),
                       tl("DISPATCHER SIGNATURE / LIC"));

        fillSignedCell(1, pic, signatureInkFmt(12.5, QColor("#14223a")),
                       tl("PIC BRIEFING ACCEPTED"),
                       tl("PILOT-IN-COMMAND (PIC)"));

        fillSignedCell(2, stamp, monoFmt(10.5, true, QColor("#005c1c")),
                       tl("AUTH: %1 [RELEASED]").arg(rel),
                       tl("VERIFIED DATE / TIME (UTC)"));
    } else {
        writeCell(sig, 0, 0, tl("\n____________________________\nDISPATCHER SIGNATURE / LIC"), monoFmt(9.0));
        writeCell(sig, 0, 1, tl("\n____________________________\nPILOT-IN-COMMAND (PIC)"), monoFmt(9.0));
        writeCell(sig, 0, 2, tl("\n____________________________\nVERIFIED DATE / TIME (UTC)"), monoFmt(9.0));
    }
    if (inputs.tables) {
        cur.movePosition(QTextCursor::End);
        cur.insertText(tl("AIRCRAFT FILE: ") + shownAircraftFile(inputs.tables->identity()), monoFmt(8.0, false, QColor("#333333")));
    }
}

} // namespace

std::unique_ptr<QTextDocument> createBriefingDocument(const Mission& mission, const MissionInputs& inputs,
                                                      const MissionMetrics& metrics, bool rawTeletypeMode) {
    auto doc = std::make_unique<QTextDocument>();
    doc->setDocumentMargin(24.0);
    if (rawTeletypeMode) {
        QTextCursor cur(doc.get());
        QTextBlockFormat bf;
        bf.setLineHeight(125.0, QTextBlockFormat::ProportionalHeight);
        cur.setBlockFormat(bf);
        cur.insertText(buildPlainTextBriefing(mission, inputs, metrics), monoFmt(10.5));
        return doc;
    }
    BriefingWriter(doc.get(), mission, inputs, metrics).write();
    return doc;
}

void paginateBriefing(QTextDocument& document, const QSizeF& pageSize) {
    document.setPageSize(pageSize);
    if (pageSize.height() <= 0) return;
    const QAbstractTextDocumentLayout* layout = document.documentLayout();
    const auto topOf = [&](const QTextBlock& block) { // of its first line, which can be on the page after the block's own start
        const QTextLayout* text = block.layout();
        const double firstLine = text && text->lineCount() > 0 ? text->lineAt(0).y() : 0.0;
        return layout->blockBoundingRect(block).top() + firstLine;
    };
    const auto pageOf = [&](const QTextBlock& block) { return static_cast<int>(topOf(block) / pageSize.height()); };
    const auto lastPageOfRow = [&](const QTextTable* table, int row) {
        int page = 0;
        for (int c = 0; c < table->columns(); ++c) {
            const QTextTableCell cell = table->cellAt(row, c);
            if (cell.row() == row) page = std::max(page, pageOf(cell.firstCursorPosition().block()));
        }
        return page;
    };
    // Where the section goes on after its heading: the first line of text, or the first rows of its table
    const auto pageAfter = [&](const QTextFrame* heading) {
        QTextBlock b = document.findBlock(heading->lastPosition() + 1);
        while (b.next().isValid() && b.text().isEmpty() && document.frameAt(b.position()) == document.rootFrame()) b = b.next();
        const auto* table = qobject_cast<QTextTable*>(document.frameAt(b.position()));
        if (!table) return pageOf(b);
        int page = 0;
        for (int r = 0; r < std::min(table->rows(), table->format().headerRowCount() + 1); ++r) page = std::max(page, lastPageOfRow(table, r));
        return page;
    };
    // A heading that would stand alone at the end of a page starts the next one. True when it was moved.
    const auto moveHeading = [&](QTextTable* heading) {
        QTextTableFormat f = heading->format();
        if (f.pageBreakPolicy() == QTextFormat::PageBreak_AlwaysBefore) return false; // its section needs a whole page
        if (pageOf(heading->firstCursorPosition().block()) == pageAfter(heading)) return false;
        f.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        heading->setFormat(f);
        return true;
    };
    // At the end of a page a cell in a taller font goes to the next page alone. The layout moves the whole row when no cell has
    // room, so the cells that stayed get the same height, by their padding. Paddings are in dots of the screen.
    const QScreen* screen = QGuiApplication::primaryScreen();
    const double screenDpi = screen ? screen->logicalDotsPerInchY() : 96.0;
    const double scale = layout->paintDevice() ? layout->paintDevice()->logicalDpiY() / screenDpi : 1.0;
    const auto keepRowTogether = [&](QTextTable* table, int row) {
        const int page = lastPageOfRow(table, row);
        const auto lineHeight = [](const QTextBlock& b) { return b.layout() && b.layout()->lineCount() > 0 ? b.layout()->lineAt(0).height() : 0.0; };
        QList<std::pair<int, double>> stayed; // column, height of its first line
        double tallest = 0.0;
        for (int c = 0; c < table->columns(); ++c) {
            const QTextTableCell cell = table->cellAt(row, c);
            if (cell.row() != row || cell.column() != c) continue; // merged
            const QTextBlock block = cell.firstCursorPosition().block();
            if (pageOf(block) == page) tallest = std::max(tallest, lineHeight(block));
            else stayed.append({c, lineHeight(block)});
        }
        for (const auto& [column, height] : stayed) {
            QTextTableCell cell = table->cellAt(row, column);
            QTextTableCellFormat f = cell.format().toTableCellFormat();
            if (f.hasProperty(QTextFormat::TableCellTopPadding)) return false; // done before
            f.setTopPadding(table->format().cellPadding() + (std::max(0.0, tallest - height) + 1.0) / scale);
            cell.setFormat(f);
        }
        return !stayed.isEmpty();
    };
    const auto moveFirst = [&] {
        for (QTextFrame* frame : document.rootFrame()->childFrames()) {
            auto* table = qobject_cast<QTextTable*>(frame);
            if (!table) continue;
            if (table->format().boolProperty(kSectionHeading)) {
                if (moveHeading(table)) return true;
                continue;
            }
            for (int r = 0; r < table->rows(); ++r) {
                if (keepRowTogether(table, r)) return true;
            }
        }
        return false;
    };
    // Each move changes the pages after it, so this is repeated until nothing moves any more
    int left = 300;
    do {
        layout->documentSize(); // everything laid out
    } while (moveFirst() && --left > 0);
}

bool printBriefing(const QTextDocument& document, const QString& missionCode, QPagedPaintDevice& printer) {
    printer.setPageMargins(QMarginsF(12.0, 12.0, 12.0, 12.0), QPageLayout::Millimeter);
    QPainter p(&printer);
    if (!p.isActive()) return false;
    // Laid out for the printer itself, so the letters are spaced for paper and not for the screen.
    const std::unique_ptr<QTextDocument> doc(document.clone());
    doc->documentLayout()->setPaintDevice(&printer);
    doc->setDocumentMargin(0.0);
    const QRectF paper(QPointF(0, 0), printer.pageLayout().paintRectPixels(printer.logicalDpiX()).size());
    p.setFont(monoFmt(8.0).font());
    const double footer = p.fontMetrics().height() * 1.6;
    const QSizeF page(paper.width(), paper.height() - footer);
    paginateBriefing(*doc, page);

    const int pages = doc->pageCount();
    const QPageRanges wanted = printer.pageRanges(); // empty: every page
    bool first = true;
    for (int n = 1; n <= pages; ++n) {
        if (!wanted.isEmpty() && !wanted.contains(n)) continue;
        if (!first) printer.newPage();
        first = false;
        p.save();
        p.translate(0, -(n - 1) * page.height());
        const QRectF view(0, (n - 1) * page.height(), page.width(), page.height());
        p.setClipRect(view);
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = view;
        context.palette.setColor(QPalette::Text, Qt::black);
        doc->documentLayout()->draw(&p, context);
        p.restore();
        p.drawText(paper, Qt::AlignBottom | Qt::AlignLeft, missionCode);
        p.drawText(paper, Qt::AlignBottom | Qt::AlignRight, tl("PAGE %1 OF %2").arg(n).arg(pages));
    }
    return p.end();
}

} // namespace apron
