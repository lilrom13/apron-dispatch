#include "TripSheet.h"
#include "Colours.h"
#include "domain/Daylight.h"
#include "domain/Language.h"

#include <QImage>
#include <QLocale>
#include <QTextCursor>
#include <QTextImageFormat>
#include <QTextTable>
#include <QUrl>
#include <cstdlib>

namespace apron {

namespace {

QTextCharFormat textFormat(double size, bool bold = false, const QColor& colour = Qt::black) {
    QTextCharFormat f;
    f.setFontFamilies({"Segoe UI", "Arial", "sans-serif"});
    f.setFontPointSize(size);
    f.setFontWeight(bold ? QFont::Bold : QFont::Normal);
    f.setForeground(colour);
    return f;
}

const QColor kQuiet("#555555");

QTextTableFormat tableFormat(const QList<double>& widths) {
    QTextTableFormat f;
    f.setWidth(QTextLength(QTextLength::PercentageLength, 100.0));
    f.setBorder(0.0);
    f.setCellPadding(8.0);
    f.setCellSpacing(0.0);
    QList<QTextLength> columns;
    for (double w : widths) columns << QTextLength(QTextLength::PercentageLength, w);
    f.setColumnWidthConstraints(columns);
    return f;
}

struct LocalMoment {
    QDateTime when;
    QString note; // what the time is, when it is not surely the local one
    int offsetSec = 0;
    bool known = false;
};

LocalMoment localMoment(const Airport* airport, const QDateTime& utc) {
    LocalMoment out;
    if (!utc.isValid()) return out;
    const auto zone = airport ? localZone(*airport) : std::nullopt;
    if (!zone) return {utc.toUTC(), "UTC", 0, false};
    return {utc.toTimeZone(zone->zone), zone->guessed ? tl("local time, to be confirmed") : tl("local time"), zone->zone.offsetFromUtc(utc), true};
}

QString townOf(const Airport& a) { return a.city.trimmed().isEmpty() ? a.name : a.city.trimmed(); }

QString hoursText(int seconds) {
    const int minutes = std::abs(seconds) / 60;
    if (minutes % 60) return QString("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
    return tl("%1 hour%2").arg(minutes / 60).arg(minutes == 60 ? "" : "s");
}

void writeHeader(QTextCursor& cur, const TripSheetLeg& first, const QColor& colour) {
    QTextTable* table = cur.insertTable(1, 2, tableFormat({60, 40}));
    QTextCursor left = table->cellAt(0, 0).firstCursorPosition();
    const QImage logo = QImage::fromData(QByteArray::fromBase64(first.inputs.airlineLogo.toLatin1()), "PNG");
    if (!logo.isNull()) {
        const QSize size = logo.size().scaled(QSize(220, 48), Qt::KeepAspectRatio);
        cur.document()->addResource(QTextDocument::ImageResource, QUrl("logo.png"), logo);
        QTextImageFormat f;
        f.setName("logo.png");
        f.setWidth(size.width());
        f.setHeight(size.height());
        left.insertImage(f);
        left.insertText("\n");
    }
    const bool readable = colour.isValid() && contrast(colour, Qt::white) >= kReadableContrast;
    left.insertText(first.inputs.airlineName, textFormat(17, true, readable ? colour : QColor(Qt::black)));
    QTextCursor right = table->cellAt(0, 1).firstCursorPosition();
    QTextBlockFormat block;
    block.setAlignment(Qt::AlignRight);
    right.setBlockFormat(block);
    right.insertText(tl("Your trip"), textFormat(17));
    if (!first.mission.title.trimmed().isEmpty()) right.insertText("\n" + first.mission.title.trimmed(), textFormat(10, false, kQuiet));
    cur.movePosition(QTextCursor::End);
}

void writeEnd(QTextTable* table, int column, const QString& title, const Airport* airport, const LocalMoment& at, const QString& handler, const QDate& startDate) {
    QTextCursor c = table->cellAt(1, column).firstCursorPosition();
    QTextBlockFormat lines;
    lines.setLineHeight(130.0, QTextBlockFormat::ProportionalHeight);
    c.setBlockFormat(lines);
    c.insertText(title + "\n", textFormat(9, true, kQuiet));
    if (at.when.isValid()) {
        c.insertText(at.when.toString("HH:mm"), textFormat(22, true));
        c.insertText("  " + at.note, textFormat(9, false, kQuiet));
        if (at.when.date() != startDate) c.insertText("\n" + textLocale().toString(at.when.date(), "dddd d MMMM"), textFormat(10, true));
    } else {
        c.insertText(tl("To be confirmed"), textFormat(14, true));
    }
    if (!airport) return;
    c.insertText("\n" + airport->name, textFormat(11, true));
    const QString place = airport->city.trimmed().isEmpty() ? airport->country : airport->country.isEmpty() ? airport->city : airport->city + ", " + airport->country;
    c.insertText(QString("\n%1%2%3").arg(place, place.isEmpty() ? "" : "  -  ", airport->iata.isEmpty() ? airport->icao : airport->iata + " / " + airport->icao), textFormat(9.5, false, kQuiet));
    if (!handler.trimmed().isEmpty()) c.insertText(tl("\nTerminal: ") + handler.trimmed(), textFormat(10.5));
}

void writeLeg(QTextCursor& cur, const TripSheetLeg& leg, int number, int count, const QColor& colour) {
    const Mission& m = leg.mission;
    const Airport *dep = leg.inputs.dep, *arr = leg.inputs.arr;
    const LocalMoment from = localMoment(dep, parseUtcDateTime(m.departureDateTimeUtc)), to = localMoment(arr, leg.metrics.etaUtc);

    QTextTableFormat f = tableFormat({50, 50});
    f.setTopMargin(18.0);
    QTextTable* table = cur.insertTable(2, 2, f);
    table->mergeCells(0, 0, 1, 2);
    QTextTableCellFormat bar;
    const QColor background = colour.isValid() ? colour : QColor("#e2e2e2");
    bar.setBackground(background);
    QTextTableCell heading = table->cellAt(0, 0);
    heading.setFormat(bar);
    QStringList title;
    if (count > 1) title << tl("Flight %1 of %2").arg(number).arg(count);
    title << (from.when.isValid() ? textLocale().toString(from.when.date(), "dddd d MMMM yyyy") : tl("Date to be confirmed"));
    title << tl("%1 to %2").arg(dep ? townOf(*dep) : "?", arr ? townOf(*arr) : "?");
    heading.firstCursorPosition().insertText(title.join("   |   "), textFormat(11, true, readableOn(background)));
    writeEnd(table, 0, tl("DEPARTURE"), dep, from, m.departureFbo.trimmed().isEmpty() && dep ? dep->fboName : m.departureFbo, from.when.date());
    writeEnd(table, 1, tl("ARRIVAL"), arr, to, m.arrivalFbo.trimmed().isEmpty() && arr ? arr->fboName : m.arrivalFbo, from.when.date());
    cur.movePosition(QTextCursor::End);

    QList<std::pair<QString, QString>> rows;
    rows << std::pair(tl("Flight time"), tl("About ") + hoursText(leg.metrics.estimatedMinutes * 60));
    if (from.known && to.known && from.offsetSec != to.offsetSec && dep && arr) {
        rows << std::pair(tl("Time change"), tl("%1 is %2 %3 %4").arg(townOf(*arr), hoursText(to.offsetSec - from.offsetSec),
                                                                                 to.offsetSec > from.offsetSec ? tl("ahead of") : tl("behind"), townOf(*dep)));
    }
    if (const Aircraft* ac = leg.inputs.ac) rows << std::pair(tl("Aircraft"), ac->model + ", " + ac->tailNumber);
    QStringList crew;
    for (const QString& name : {m.captainName.trimmed(), m.firstOfficerName.trimmed()}) if (!name.isEmpty()) crew << name;
    if (!crew.isEmpty()) rows << std::pair(tl("Crew"), crew.join(", "));
    QStringList names;
    for (const Passenger& p : m.passengers) if (!p.fullName.trimmed().isEmpty()) names << p.fullName.trimmed();
    if (!names.isEmpty()) rows << std::pair(tl("Passengers"), names.join(", "));
    if (!m.cateringNotes.trimmed().isEmpty()) rows << std::pair(tl("On board"), m.cateringNotes.trimmed());
    if (!m.groundTransportNotes.trimmed().isEmpty()) rows << std::pair(tl("Ground transport"), m.groundTransportNotes.trimmed());
    QTextTableFormat below = tableFormat({22, 78});
    below.setTopMargin(10.0);
    below.setBottomMargin(16.0);
    QTextTable* details = cur.insertTable(rows.size(), 2, below);
    for (int i = 0; i < rows.size(); ++i) {
        details->cellAt(i, 0).firstCursorPosition().insertText(rows[i].first, textFormat(10, false, kQuiet));
        details->cellAt(i, 1).firstCursorPosition().insertText(rows[i].second, textFormat(10.5));
    }
    cur.movePosition(QTextCursor::End);
}

} // namespace

std::unique_ptr<QTextDocument> createTripSheet(const QList<TripSheetLeg>& legs) {
    auto doc = std::make_unique<QTextDocument>();
    doc->setDocumentMargin(24.0);
    if (legs.isEmpty()) return doc;
    const QColor colour(legs.first().inputs.airlineColour);
    QTextCursor cur(doc.get());
    writeHeader(cur, legs.first(), colour);
    for (int i = 0; i < legs.size(); ++i) writeLeg(cur, legs[i], i + 1, legs.size(), colour);
    cur.insertBlock();
    cur.insertText(tl("The times can change with the weather and the traffic. Please bring your travel documents."), textFormat(9, false, kQuiet));
    return doc;
}

} // namespace apron
