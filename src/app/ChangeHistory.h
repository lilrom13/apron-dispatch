#pragma once

#include "domain/Models.h"

#include <QList>
#include <QString>
#include <optional>
#include <variant>

namespace apron {

// One record before and after a change. No "before" means it was added, no "after" that it was deleted.
template <typename Record>
struct RecordChange {
    std::optional<Record> before;
    std::optional<Record> after;
};

struct Change {
    QString text; // "Edit VA-2612-001"
    std::variant<RecordChange<Mission>, RecordChange<Aircraft>, RecordChange<Airport>> what;
};

// The changes of this session, for Undo and Redo.
class ChangeHistory {
public:
    void add(Change change) {
        m_done << std::move(change);
        if (m_done.size() > kMax) m_done.removeFirst();
        m_undone.clear();
    }
    void clear() {
        m_done.clear();
        m_undone.clear();
    }
    QString undoText() const { return m_done.isEmpty() ? QString() : m_done.last().text; }
    QString redoText() const { return m_undone.isEmpty() ? QString() : m_undone.last().text; }

    // The last change leaves its list; keep() puts it in the other one when it could be reversed.
    std::optional<Change> take(bool undo) {
        QList<Change>& from = undo ? m_done : m_undone;
        if (from.isEmpty()) return std::nullopt;
        return from.takeLast();
    }
    void keep(Change change, bool undone) { (undone ? m_undone : m_done) << std::move(change); }

private:
    static constexpr int kMax = 50;
    QList<Change> m_done;
    QList<Change> m_undone;
};

} // namespace apron
