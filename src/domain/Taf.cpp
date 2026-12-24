#include "Taf.h"
#include "Visibility.h"
#include "Language.h"

#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>
#include <cmath>

namespace apron {
namespace {

// The day of a month nearest to the reference: a forecast of the 1st read on the 31st is for tomorrow.
QDateTime nearestDay(int day, int hour, int minute, const QDateTime& reference) {
    QDateTime best;
    for (const int months : {-1, 0, 1}) {
        const QDate first = QDate(reference.date().year(), reference.date().month(), 1).addMonths(months);
        const QDate date(first.year(), first.month(), day);
        if (!date.isValid() || hour > 24 || minute > 59) continue;
        const QDateTime t = QDateTime(date, QTime(0, 0), QTimeZone::utc()).addSecs((hour * 60 + minute) * 60);
        if (!best.isValid() || std::abs(reference.secsTo(t)) < std::abs(reference.secsTo(best))) best = t;
    }
    return best;
}

// Reads one word of the weather; false when it is something else (temperatures, pressure, remarks).
bool readWeather(const QString& word, TafConditions& c) {
    static const QRegularExpression wind(R"(^(VRB|\d{3})P?(\d{2,3})(?:GP?(\d{2,3}))?(KT|MPS)$)");
    static const QRegularExpression cloud(R"(^(FEW|SCT|BKN|OVC|VV)(\d{3}|///)(CB|TCU)?$)");
    static const QRegularExpression visibility(R"(^(\d{4}|[PM]?\d+(/\d+)?SM|\d+ \d+/\d+SM)$)");
    static const QRegularExpression phenomena(
        R"(^(\+|-|VC)?(MI|BC|PR|DR|BL|SH|TS|FZ)?(DZ|RA|SN|SG|IC|PL|GR|GS|UP|BR|FG|FU|VA|DU|SA|HZ|PO|SQ|FC|SS|DS){0,3}$)");
    if (const auto m = wind.match(word); m.hasMatch()) {
        const double toKts = m.captured(4) == "MPS" ? 1.943844 : 1.0;
        const auto kts = [&](int group) { return static_cast<int>(std::lround(m.captured(group).toInt() * toKts)); };
        c.windVariable = m.captured(1) == "VRB";
        c.windDirDegTrue = c.windVariable ? std::nullopt : std::optional<int>(m.captured(1).toInt() % 360);
        c.windKts = kts(2);
        c.gustKts = m.captured(3).isEmpty() ? std::nullopt : std::optional<int>(kts(3));
        return true;
    }
    if (word == "CAVOK") {
        c.visibilitySm = visibilitySm(word);
        c.visibilityText = word;
        c.ceilingFt.reset();
        c.cloudsGiven = c.weatherGiven = true;
        c.weather.clear();
        c.thunderstorm = false;
        return true;
    }
    if (visibility.match(word).hasMatch()) {
        c.visibilitySm = visibilitySm(word);
        c.visibilityText = word;
        return true;
    }
    if (word == "NSC" || word == "SKC" || word == "NCD" || word == "CLR") {
        c.cloudsGiven = true;
        return true;
    }
    if (const auto m = cloud.match(word); m.hasMatch()) {
        c.cloudsGiven = true;
        if (m.captured(3) == "CB") c.thunderstorm = true;
        const bool ceiling = m.captured(1) == "BKN" || m.captured(1) == "OVC" || m.captured(1) == "VV";
        if (ceiling && m.captured(2) != "///") c.ceilingFt = std::min(c.ceilingFt.value_or(99999), m.captured(2).toInt() * 100);
        return true;
    }
    if (word == "NSW") {
        c.weatherGiven = true;
        return true;
    }
    if (word.size() >= 2 && phenomena.match(word).hasMatch()) {
        c.weatherGiven = true;
        c.weather << word;
        if (word.contains("TS")) c.thunderstorm = true;
        return true;
    }
    return false;
}

// What the group mentions replaces what was there.
TafConditions changed(TafConditions c, const TafConditions& by) {
    if (by.windKts) {
        c.windDirDegTrue = by.windDirDegTrue;
        c.windKts = by.windKts;
        c.gustKts = by.gustKts;
        c.windVariable = by.windVariable;
    }
    if (by.visibilitySm) {
        c.visibilitySm = by.visibilitySm;
        c.visibilityText = by.visibilityText;
    }
    if (by.cloudsGiven) c.ceilingFt = by.ceilingFt;
    if (by.weatherGiven) c.weather = by.weather;
    if (by.weatherGiven || by.cloudsGiven) c.thunderstorm = by.thunderstorm;
    c.cloudsGiven |= by.cloudsGiven;
    c.weatherGiven |= by.weatherGiven;
    return c;
}

int badness(const TafConditions& c) {
    const qsizetype at = QStringList{"", "VFR", "MVFR", "IFR", "LIFR"}.indexOf(c.category());
    return static_cast<int>(at) * 2 + (c.thunderstorm ? 1 : 0);
}

QString conditionsText(const TafConditions& c) {
    QStringList out;
    if (!c.category().isEmpty()) out << c.category();
    if (c.windKts) {
        out << (c.windVariable ? QString("VRB") : c.windDirDegTrue ? QString("%1/").arg(*c.windDirDegTrue, 3, 10, QChar('0')) : QString("///")) +
                   QString("%1%2KT").arg(*c.windKts, 2, 10, QChar('0')).arg(c.gustKts ? QString("G%1").arg(*c.gustKts) : QString());
    }
    if (!c.visibilityText.isEmpty()) out << (c.visibilityText.size() == 4 && c.visibilityText != "9999" && !c.visibilityText.contains('S') ? c.visibilityText + " M" : c.visibilityText);
    if (c.ceilingFt) out << tl("CEILING %1 FT").arg(*c.ceilingFt);
    if (!c.weather.isEmpty()) out << c.weather.join(' ');
    if (c.thunderstorm && c.weather.filter("TS").isEmpty()) out << "CB";
    return out.join(", ");
}

} // namespace

QString TafConditions::category() const { return deriveFlightCategory(ceilingFt, visibilitySm); }

Taf parseTaf(const QString& raw, const QDateTime& reference) {
    static const QRegularExpression icao("^[A-Z][A-Z0-9]{3}$");
    static const QRegularExpression period(R"(^(\d{2})(\d{2})/(\d{2})(\d{2})$)");
    static const QRegularExpression fromTime(R"(^FM(\d{2})(\d{2})(\d{2})$)");
    static const QRegularExpression whole("^\\d{1,2}$");
    Taf taf;
    if (!reference.isValid()) return taf;
    QStringList words = raw.toUpper().remove('=').simplified().split(' ', Qt::SkipEmptyParts);
    // "1 1/2SM" is one word
    for (qsizetype i = 0; i + 1 < words.size(); ++i) {
        if (whole.match(words[i]).hasMatch() && words[i + 1].contains('/') && words[i + 1].endsWith("SM")) {
            words[i] += " " + words[i + 1];
            words.removeAt(i + 1);
        }
    }
    const auto readPeriod = [&](const QString& word, QDateTime& from, QDateTime& to) {
        const auto m = period.match(word);
        if (!m.hasMatch()) return false;
        from = nearestDay(m.captured(1).toInt(), m.captured(2).toInt(), 0, reference);
        if (from.isValid()) to = nearestDay(m.captured(3).toInt(), m.captured(4).toInt(), 0, from);
        return from.isValid() && to.isValid() && from < to;
    };

    qsizetype i = 0;
    for (; i < words.size() && !period.match(words[i]).hasMatch(); ++i) {
        if (taf.icao.isEmpty() && words[i] != "TAF" && icao.match(words[i]).hasMatch()) taf.icao = words[i];
    }
    if (i >= words.size() || !readPeriod(words[i], taf.from, taf.to)) return {};
    QList<TafGroup> groups{{TafGroup::Base, 0, taf.from, taf.to, {}}};
    for (++i; i < words.size(); ++i) {
        const QString& word = words[i];
        if (word == "CNL" || word == "NIL") return {};
        if (word == "RMK") break;
        if (const auto m = fromTime.match(word); m.hasMatch()) {
            const QDateTime at = nearestDay(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt(), taf.from);
            if (!at.isValid()) return {};
            groups.append(TafGroup{TafGroup::From, 0, at, taf.to, {}});
            continue;
        }
        if (word == "BECMG" || word == "TEMPO" || word == "PROB30" || word == "PROB40") {
            TafGroup g{word == "BECMG" ? TafGroup::Becoming : TafGroup::Temporary, 0, {}, {}, {}};
            if (word.startsWith("PROB")) {
                g.probability = word.mid(4).toInt();
                if (i + 1 < words.size() && words[i + 1] == "TEMPO") ++i;
            }
            if (i + 1 >= words.size() || !readPeriod(words[i + 1], g.from, g.to)) return {}; // rather nothing than a wrong time
            ++i;
            groups.append(g);
            continue;
        }
        readWeather(word, groups.last().conditions);
    }
    taf.groups = groups;
    return taf;
}

const TafConditions& TafOutlook::planning() const {
    return badness(possible) > badness(expected) && !possibleKind.startsWith("PROB30") ? possible : expected;
}

QString TafOutlook::planningCategory() const { return planning().category(); }

bool TafOutlook::alternateNeeded() const {
    const auto low = [](const TafConditions& c) { return c.ceilingFt.value_or(99999) < 2000 || c.visibilitySm.value_or(99.0) < 3.0; };
    return low(expected) || (low(possible) && !possibleKind.startsWith("PROB30"));
}

std::optional<TafOutlook> tafAt(const Taf& taf, const QDateTime& at) {
    if (!taf.isValid() || !at.isValid() || at < taf.from || at > taf.to) return std::nullopt;
    TafOutlook out;
    out.icao = taf.icao;
    out.at = at;
    for (const TafGroup& g : taf.groups) {
        if (g.kind == TafGroup::Base) out.expected = g.conditions;
        if (g.kind == TafGroup::From && at >= g.from) out.expected = g.conditions;
        if (g.kind != TafGroup::Becoming || at < g.from) continue;
        const TafConditions after = changed(out.expected, g.conditions);
        if (at >= g.to) {
            out.expected = after;
            continue;
        }
        // While it changes, the worse weather and the stronger wind of the two count
        const auto strength = [](const TafConditions& c) { return std::max(c.windKts.value_or(0), c.gustKts.value_or(0)); };
        TafConditions wind;
        const TafConditions& windy = strength(after) > strength(out.expected) ? after : out.expected;
        wind.windKts = windy.windKts;
        wind.windDirDegTrue = windy.windDirDegTrue;
        wind.gustKts = windy.gustKts;
        wind.windVariable = windy.windVariable;
        out.expected = changed(badness(after) > badness(out.expected) ? after : out.expected, wind);
    }
    out.possible = out.expected;
    constexpr qint64 kAroundSec = 3600;
    for (const TafGroup& g : taf.groups) {
        if (g.kind != TafGroup::Temporary || at.addSecs(kAroundSec) < g.from || at.addSecs(-kAroundSec) > g.to) continue;
        const TafConditions then = changed(out.expected, g.conditions);
        if (then == out.expected || (out.worseIsPossible() && badness(then) <= badness(out.possible))) continue;
        out.possible = then;
        out.possibleKind = g.probability > 0 ? QString("PROB%1").arg(g.probability) : QString("TEMPO");
    }
    return out;
}

QString tafOutlookText(const TafOutlook& o) {
    QString text = conditionsText(o.expected);
    if (o.worseIsPossible()) text += "; " + o.possibleKind + " " + conditionsText(o.possible);
    return text;
}

} // namespace apron
