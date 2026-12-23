#include "QuickFind.h"

#include <QStringList>
#include <algorithm>

namespace apron {

QString findKey(const QString& text) {
    QString out;
    for (const QChar c : text.normalized(QString::NormalizationForm_KD)) {
        if (!c.isMark()) out += c.toLower();
    }
    return out;
}

QList<FindItem> quickFind(const QList<FindItem>& items, const QString& query, int most) {
    const QString wanted = findKey(query).simplified();
    if (wanted.isEmpty()) return items.first(std::min<qsizetype>(most, items.size()));
    const QStringList words = wanted.split(' ');
    const auto startsWord = [](const QString& text, const QString& word) {
        for (qsizetype i = text.indexOf(word); i >= 0; i = text.indexOf(word, i + 1)) {
            if (i == 0 || !text[i - 1].isLetterOrNumber()) return true;
        }
        return false;
    };
    QList<std::pair<int, const FindItem*>> found;
    for (const FindItem& item : items) {
        const QString title = findKey(item.title), all = title + ' ' + findKey(item.detail + ' ' + item.kind);
        int rank = title == wanted ? 0 : title.startsWith(wanted) ? 1 : 2;
        for (const QString& word : words) {
            if (!all.contains(word)) rank = -1;
            if (rank < 0) break;
            if (rank >= 2) rank = std::max(rank, startsWord(title, word) ? 2 : startsWord(all, word) ? 3 : 4);
        }
        if (rank >= 0) found.append({rank, &item});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QList<FindItem> out;
    for (const auto& [rank, item] : found.first(std::min<qsizetype>(most, found.size()))) out << *item;
    return out;
}

} // namespace apron
