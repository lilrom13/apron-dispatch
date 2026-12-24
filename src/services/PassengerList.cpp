#include "PassengerList.h"
#include "RunwayDatabase.h"
#include "domain/Units.h"
#include "domain/Language.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>

namespace apron {

namespace {

constexpr int kMaxPassengers = 500;
constexpr qsizetype kMaxBytes = 1024 * 1024;

enum Field { Name, FirstName, LastName, RoleName, Document, Baggage, Weight, Notes, Unknown };

Field fieldOf(const QString& header) {
    const QString h = header.trimmed().toLower().remove('"');
    if (h.startsWith("first") || h == "given name" || h == "forename" || h.startsWith("pr\u00e9nom") || h.startsWith("prenom")) return FirstName;
    if (h.startsWith("last") || h == "surname" || h == "family name" || h == "nom de famille") return LastName;
    if (h == "name" || h == "full name" || h == "fullname" || h == "passenger" || h == "passenger name" || h == "nom" || h == "nom complet" || h == "passager") return Name;
    if (h == "role" || h == "type" || h == "r\u00f4le") return RoleName;
    if (h.startsWith("doc") || h.startsWith("passport") || h.startsWith("passeport") || h == "id") return Document;
    if (h.startsWith("bag") || h.startsWith("luggage")) return Baggage;
    if (h.startsWith("weight") || h.startsWith("body") || h.startsWith("poids") || h.startsWith("masse")) return Weight;
    if (h.startsWith("note") || h.startsWith("remark") || h.startsWith("comment")) return Notes;
    return Unknown;
}

// The one that splits the first line into the most columns.
QChar separatorOf(const QString& line) {
    QChar best = ',';
    qsizetype most = 0;
    for (const QChar c : {QChar(','), QChar(';'), QChar('\t')}) {
        const qsizetype columns = splitCsvLine(line, c).size();
        if (columns > most) {
            most = columns;
            best = c;
        }
    }
    return best;
}

// "84", "84 kg", "185 lb"; a number alone is in the unit the heading names, else in the one of the program
double kilograms(QString text, const QString& heading, int lowest, int highest, double otherwise) {
    static const QRegularExpression pounds("\\s*(lbs?|pounds?)\\.?$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression metric("\\s*(kgs?|kilos?)\\.?$", QRegularExpression::CaseInsensitiveOption);
    text = text.trimmed().replace(',', '.');
    static const QRegularExpression headingPounds("\\b(lbs?|pounds?)\\b", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression headingMetric("\\b(kgs?|kilos?|kilograms?)\\b", QRegularExpression::CaseInsensitiveOption);
    bool saysPounds = text.contains(pounds), saysKg = text.contains(metric);
    if (!saysPounds && !saysKg) {
        saysPounds = heading.contains(headingPounds);
        saysKg = heading.contains(headingMetric);
    }
    bool ok = false;
    const double v = text.remove(pounds).remove(metric).toDouble(&ok);
    const double kg = saysPounds || (!saysKg && loadUnit() == LoadUnit::Pounds) ? lbsToExactKg(qRound(v)) : qRound(v);
    return ok && kg >= lowest && kg <= highest ? kg : otherwise;
}

// Spreadsheets save as UTF-8 or in the Windows character set.
QString decode(const QByteArray& bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8(bytes);
    return utf8.hasError() ? QString::fromLatin1(bytes) : text;
}

} // namespace

QList<Passenger> knownPassengers(const QList<Mission>& missions) {
    QHash<QString, QPair<QString, Passenger>> newest; // by lower-case name: departure time and details
    for (const Mission& m : missions) {
        for (const Passenger& p : m.passengers) {
            const QString key = p.fullName.trimmed().toLower();
            if (key.isEmpty()) continue;
            auto& entry = newest[key];
            if (entry.second.fullName.isEmpty() || m.departureDateTimeUtc > entry.first) entry = {m.departureDateTimeUtc, p};
        }
    }
    QList<Passenger> out;
    for (const auto& entry : std::as_const(newest)) {
        out << entry.second;
        out.last().id.clear();
    }
    std::sort(out.begin(), out.end(), [](const Passenger& a, const Passenger& b) { return a.fullName.localeAwareCompare(b.fullName) < 0; });
    return out;
}

QList<Passenger> parsePassengerCsv(const QByteArray& csv, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error) *error = why;
        return QList<Passenger>{};
    };
    if (csv.size() > kMaxBytes) return fail(tl("The file is too large for a passenger list."));
    QStringList lines = decode(csv).split('\n');
    for (QString& line : lines) line = line.trimmed();
    lines.removeAll(QString());
    if (lines.isEmpty()) return fail(tl("The file is empty."));

    const QChar separator = separatorOf(lines.first());
    QList<Field> columns;
    QStringList headings = splitCsvLine(lines.first(), separator);
    for (const QString& heading : std::as_const(headings)) columns << fieldOf(heading);
    if (columns.contains(Name) || columns.contains(LastName)) lines.removeFirst();
    else {
        columns = {Name, RoleName, Document, Baggage, Weight, Notes};
        headings.clear();
    }

    QList<Passenger> out;
    const QStringList roles = passengerRoleList();
    for (const QString& line : std::as_const(lines)) {
        const QStringList values = splitCsvLine(line, separator);
        const auto value = [&](Field f) { return values.value(columns.indexOf(f)).trimmed(); };
        Passenger p;
        p.fullName = columns.contains(Name) ? value(Name) : QString("%1 %2").arg(value(FirstName), value(LastName)).trimmed();
        if (p.fullName.isEmpty()) continue;
        const auto role = std::find_if(roles.begin(), roles.end(), [&](const QString& r) {
            return r.compare(value(RoleName), Qt::CaseInsensitive) == 0 || tl(r).compare(value(RoleName), Qt::CaseInsensitive) == 0;
        });
        p.role = role != roles.end() ? *role : QString("Guest");
        p.documentRef = value(Document);
        p.baggageKg = kilograms(value(Baggage), headings.value(columns.indexOf(Baggage)), 0, 150, p.baggageKg);
        p.hasCarryOn = p.baggageKg > 0;
        p.weightKg = kilograms(value(Weight), headings.value(columns.indexOf(Weight)), 1, 250, p.weightKg);
        p.notes = value(Notes);
        if (out.size() >= kMaxPassengers) return fail(tl("The file has more than %1 passengers.").arg(kMaxPassengers));
        out << p;
    }
    if (out.isEmpty()) return fail(tl("No passenger was found in the file."));
    return out;
}

} // namespace apron
