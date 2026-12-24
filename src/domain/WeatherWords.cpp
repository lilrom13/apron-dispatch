#include "WeatherWords.h"
#include "Language.h"

#include <QHash>
#include <QLocale>
#include <QRegularExpression>

namespace apron {

namespace {

using Match = QRegularExpressionMatch;

QString withComma(int number) { return textLocale().toString(number); }

QString joined(const QStringList& parts) { // "rain, snow and mist"
    if (parts.size() < 2) return parts.join(QString());
    return parts.mid(0, parts.size() - 1).join(", ") + tl(" and ") + parts.last();
}

QString windWords(const Match& m) {
    const QString unit = m.captured(4) == "MPS" ? "m/s" : m.captured(4) == "KMH" ? "km/h" : tl("knots");
    const int speed = m.captured(2).toInt(), gust = m.captured(3).toInt();
    if (speed == 0 && gust == 0) return tl("calm wind");
    QString text;
    if (m.captured(1) == "VRB") {
        text = tl("variable wind");
    } else {
        static const char* const from[] = {"north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
        const int degrees = m.captured(1).toInt();
        text = tl("wind from the %1 (%2°)").arg(tl(from[(degrees + 22) / 45 % 8])).arg(degrees);
    }
    text += QString(", %1 %2").arg(speed).arg(unit);
    if (gust > 0) text += tl(" with gusts of %1").arg(gust);
    return text;
}

QString metres(int m) {
    if (m >= 9999) return tl("10 km or more");
    if (m == 0) return tl("less than 50 metres");
    return m >= 5000 ? QString("%1 km").arg(m / 1000) : withComma(m) + tl(" metres");
}

// "-RA", "+TSRAGR", "VCSH", "BR"
QString phenomenonWords(const QString& code) {
    static const QHash<QString, QString> things{
        {"DZ", tl("drizzle")}, {"RA", tl("rain")}, {"SN", tl("snow")}, {"SG", tl("snow grains")}, {"IC", tl("ice crystals")}, {"PL", tl("ice pellets")},
        {"GR", tl("hail")}, {"GS", tl("small hail")}, {"UP", tl("precipitation")}, {"BR", tl("mist")}, {"FG", tl("fog")}, {"FU", tl("smoke")},
        {"VA", tl("volcanic ash")}, {"DU", tl("dust")}, {"SA", tl("sand")}, {"HZ", tl("haze")}, {"PO", tl("dust whirls")}, {"SQ", tl("squalls")},
        {"FC", tl("a funnel cloud")}, {"SS", tl("a sandstorm")}, {"DS", tl("a dust storm")}};
    static const QRegularExpression form("^(\\+|-|VC|RE)?(MI|PR|BC|DR|BL|SH|TS|FZ)?((?:DZ|RA|SN|SG|IC|PL|GR|GS|UP|BR|FG|FU|VA|DU|SA|HZ|PO|SQ|FC|SS|DS)*)$");
    const Match m = form.match(code);
    if (code.isEmpty() || !m.hasMatch() || (m.captured(2).isEmpty() && m.captured(3).isEmpty())) return {};
    const QString how = m.captured(1), kind = m.captured(2), what = m.captured(3);
    QStringList names;
    for (int i = 0; i + 1 < what.size(); i += 2) names << things.value(what.mid(i, 2));
    QString text = joined(names);
    static const QHash<QString, QString> kinds{
        {"TS", tl("thunderstorm with %1")}, {"SH", tl("showers of %1")}, {"FZ", tl("freezing %1")}, {"MI", tl("shallow %1")},
        {"BC", tl("patches of %1")}, {"PR", tl("%1 over a part of the airport")}, {"BL", tl("blowing %1")}, {"DR", tl("low drifting %1")}};
    static const QHash<QString, QString> strengths{
        {"+", tl("heavy %1")}, {"-", tl("light %1")}, {"VC", tl("%1 nearby")}, {"RE", tl("a moment ago %1")}};
    if (text.isEmpty() && kind == "TS") text = tl("thunderstorm");
    else if (text.isEmpty() && kind == "SH") text = tl("showers");
    else if (!kind.isEmpty()) text = kinds.value(kind).arg(text);
    if (!how.isEmpty()) text = strengths.value(how).arg(text);
    return text;
}

QString cloudWords(const Match& m) {
    static const QHash<QString, QString> amounts{{"FEW", tl("few clouds")}, {"SCT", tl("scattered clouds")}, {"BKN", tl("broken clouds")}, {"OVC", tl("overcast")}, {"VV", tl("sky not visible, vertical visibility")}};
    QString text = amounts.value(m.captured(1));
    if (const QString height = m.captured(2); height.contains('/')) text += m.captured(1) == "VV" ? tl(" unknown") : QString();
    else text += tl("%1 %2 feet").arg(m.captured(1) == "VV" ? "" : tl(" at"), withComma(height.toInt() * 100));
    if (m.captured(3) == "CB") text += tl(" (thunderclouds)");
    if (m.captured(3) == "TCU") text += tl(" (towering clouds)");
    return text;
}

int temperature(QString t) { return t.startsWith('M') ? -t.mid(1).toInt() : t.toInt(); }

QString clock(const QString& hhmm) { return hhmm.left(2) + ":" + hhmm.mid(2, 2) + "Z"; }
QString dayName(const QString& dd) { // "the 21st"
    const int day = dd.toInt(), last = day % 10;
    if (language() == Language::French) return day == 1 ? QStringLiteral("le 1er") : QString("le %1").arg(day);
    const bool teen = day / 10 == 1;
    return QString("the %1%2").arg(day).arg(teen || last == 0 || last > 3 ? "th" : last == 1 ? "st" : last == 2 ? "nd" : "rd");
}
QString spanWords(const QString& from, const QString& to) { // both ddhh
    const bool sameDay = from.left(2) == to.left(2);
    return tl("%1:00Z%2 to %3:00Z on %4").arg(from.mid(2), sameDay ? QString() : tl(" on ", "day") + dayName(from.left(2)), to.mid(2), dayName(to.left(2)));
}

class Reader {
public:
    QStringList read(const QString& raw) {
        QString text = raw.toUpper().simplified();
        while (text.endsWith('=')) text.chop(1);
        const QStringList tokens = text.split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < tokens.size(); ++i) {
            const QString& t = tokens[i];
            const QString next = i + 1 < tokens.size() ? tokens[i + 1] : QString();
            if (t == "RMK") break;
            if (startsGroup(t, next, i)) continue;
            // A mile and a half is in two words
            static const QRegularExpression whole("^\\d{1,2}$"), fraction("^\\d/\\d{1,2}SM$");
            if (whole.match(t).hasMatch() && fraction.match(next).hasMatch()) {
                m_parts << tl("visibility %1 %2 miles").arg(t, next.chopped(2));
                ++i;
                continue;
            }
            readToken(t);
        }
        endGroup();
        return m_lines;
    }

private:
    bool startsGroup(const QString& t, const QString& next, int& i) {
        static const QRegularExpression period("^(\\d{4})/(\\d{4})$"), from("^FM(\\d{2})(\\d{2})(\\d{2})$"), chance("^PROB(\\d{2})$");
        const auto spanOf = [&](const QString& token) {
            const Match m = period.match(token);
            return m.hasMatch() ? ", " + spanWords(m.captured(1), m.captured(2)) : QString();
        };
        if (const Match m = from.match(t); m.hasMatch()) {
            startGroup(tl("From %1:%2Z on %3").arg(m.captured(2), m.captured(3), dayName(m.captured(1))));
            return true;
        }
        if (const Match m = chance.match(t); m.hasMatch()) {
            m_chance = m.captured(1) + tl(" % chance");
            if (next == "TEMPO") return true;
            startGroup(m_chance + spanOf(next));
            m_chance.clear();
            if (period.match(next).hasMatch()) ++i;
            return true;
        }
        if (t == "TEMPO" || t == "BECMG") {
            const QString kind = t == "TEMPO" ? tl("At times") : tl("Changing");
            startGroup((m_chance.isEmpty() ? kind : m_chance + tl(", at times")) + spanOf(next));
            m_chance.clear();
            if (period.match(next).hasMatch()) ++i;
            return true;
        }
        if (const Match m = period.match(t); m.hasMatch()) {
            startGroup(tl("Forecast from ") + spanWords(m.captured(1), m.captured(2)));
            return true;
        }
        return false;
    }

    void startGroup(const QString& title) {
        endGroup();
        m_title = title;
    }

    void endGroup() {
        if (!m_parts.isEmpty()) {
            QString text = m_parts.join(tl("; "));
            text[0] = text[0].toUpper();
            m_lines << (m_title.isEmpty() ? QString() : m_title + tl(": ")) + text + ".";
        }
        m_parts.clear();
        m_title.clear();
    }

    void readToken(const QString& t) {
        static const QRegularExpression wind("^(\\d{3}|VRB)(\\d{2,3})(?:G(\\d{2,3}))?(KT|MPS|KMH)$"), between("^(\\d{3})V(\\d{3})$"),
            inMetres("^(\\d{4})(?:NDV)?$"), towards("^(\\d{4})(N|NE|E|SE|S|SW|W|NW)$"), miles("^(P|M)?(\\d{1,2}(?:/\\d{1,2})?)SM$"),
            runway("^R(\\d{2}[LCR]?)/([PM])?(\\d{4})(?:V[PM]?(\\d{4}))?(FT)?[/UDN]*$"), cloud("^(FEW|SCT|BKN|OVC|VV)(\\d{3}|///)(CB|TCU|///)?$"),
            air("^(M?\\d{2})/(M?\\d{2})?$"), hpa("^Q(\\d{4})$"), inches("^A(\\d{4})$"), warmest("^T(X|N)(M?\\d{2})/(\\d{2})(\\d{2})Z$"), trendTime("^(FM|TL|AT)(\\d{4})$");
        Match m;
        const auto is = [&](const QRegularExpression& form) {
            m = form.match(t);
            return m.hasMatch();
        };
        if (is(wind)) m_parts << windWords(m);
        else if (is(between)) m_parts << tl("its direction between %1° and %2°").arg(m.captured(1).toInt()).arg(m.captured(2).toInt());
        else if (t == "CAVOK") m_parts << tl("visibility 10 km or more, no clouds below 5,000 feet and no significant weather");
        else if (is(inMetres)) m_parts << tl("visibility ") + metres(m.captured(1).toInt());
        else if (is(towards)) m_parts << tl("%1 towards the %2").arg(metres(m.captured(1).toInt()), directionName(m.captured(2)));
        else if (is(miles)) {
            const QString one = m.captured(2) == "1" || m.captured(2).contains('/') ? tl("mile") : tl("miles");
            m_parts << tl("visibility %1%2 %3").arg(m.captured(1) == "P" ? tl("more than ") : m.captured(1) == "M" ? tl("less than ") : "", m.captured(2), one);
        } else if (is(runway)) {
            const QString unit = m.captured(5).isEmpty() ? tl("metres") : tl("feet");
            QString range = QString("%1%2").arg(m.captured(2) == "P" ? tl("more than ") : m.captured(2) == "M" ? tl("less than ") : "", withComma(m.captured(3).toInt()));
            if (!m.captured(4).isEmpty()) range += tl(" to ") + withComma(m.captured(4).toInt());
            m_parts << tl("on runway %1 a visual range of %2 %3").arg(m.captured(1), range, unit);
        } else if (is(cloud)) m_parts << cloudWords(m);
        else if (t == "SKC" || t == "CLR" || t == "NCD") m_parts << tl("no clouds");
        else if (t == "NSC") m_parts << tl("no significant clouds");
        else if (t == "NSW") m_parts << tl("no significant weather any more");
        else if (t == "NOSIG") m_parts << tl("no important change in the next two hours");
        else if (is(air)) {
            QString text = QString("%1 °C").arg(temperature(m.captured(1)));
            if (!m.captured(2).isEmpty()) text += tl(", dew point %1 °C").arg(temperature(m.captured(2)));
            m_parts << text;
        } else if (is(hpa)) m_parts << QString("QNH %1 hPa").arg(m.captured(1).toInt());
        else if (is(inches)) m_parts << tl("altimeter %1.%2 inches").arg(m.captured(1).left(2), m.captured(1).mid(2));
        else if (is(warmest)) m_parts << tl("%1 of %2 °C at %3:00Z").arg(m.captured(1) == "X" ? tl("a high") : tl("a low")).arg(temperature(m.captured(2))).arg(m.captured(4));
        else if (is(trendTime)) m_title += QString(" %1 %2").arg(m.captured(1) == "FM" ? tl("from") : m.captured(1) == "TL" ? tl("until") : tl("at"), clock(m.captured(2)));
        else if (const QString weather = phenomenonWords(t); !weather.isEmpty()) m_parts << weather;
    }

    static QString directionName(const QString& code) {
        static const QHash<QString, QString> names{{"N", tl("north")}, {"NE", tl("northeast")}, {"E", tl("east")}, {"SE", tl("southeast")}, {"S", tl("south")}, {"SW", tl("southwest")}, {"W", tl("west")}, {"NW", tl("northwest")}};
        return names.value(code);
    }

    QString m_title, m_chance;
    QStringList m_parts, m_lines;
};

} // namespace

QStringList weatherInWords(const QString& raw) { return Reader().read(raw); }

} // namespace apron
