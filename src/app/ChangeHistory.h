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
    int group = 0; // changes made together have the same number and are undone together
    QString groupText;
};

// The changes of this session, for Undo and Redo.
class ChangeHistory {
public:
    void add(Change change) {
        change.group = m_group;
        change.groupText = m_groupText;
        m_done << std::move(change);
        if (m_done.size() > kMax) m_done.removeFirst();
        m_undone.clear();
    }
    void clear() {
        m_done.clear();
        m_undone.clear();
    }
    QString undoText() const { return textOf(m_done); }
    QString redoText() const { return textOf(m_undone); }

    // Everything added while it lives is one step.
    class Together {
    public:
        Together(ChangeHistory& history, const QString& text) : m_history(history) {
            history.m_group = ++history.m_lastGroup;
            history.m_groupText = text;
        }
        ~Together() {
            m_history.m_group = 0;
            m_history.m_groupText.clear();
        }
        Together(const Together&) = delete;
        Together& operator=(const Together&) = delete;

    private:
        ChangeHistory& m_history;
    };
    // The next change to take belongs to the same step.
    bool continues(int group, bool undo) const {
        const QList<Change>& from = undo ? m_done : m_undone;
        return group > 0 && !from.isEmpty() && from.last().group == group;
    }

    // The last change leaves its list; keep() puts it in the other one when it could be reversed.
    std::optional<Change> take(bool undo) {
        QList<Change>& from = undo ? m_done : m_undone;
        if (from.isEmpty()) return std::nullopt;
        return from.takeLast();
    }
    void keep(Change change, bool undone) { (undone ? m_undone : m_done) << std::move(change); }

private:
    static QString textOf(const QList<Change>& list) {
        if (list.isEmpty()) return {};
        return list.last().groupText.isEmpty() ? list.last().text : list.last().groupText;
    }

    static constexpr int kMax = 200;
    int m_group = 0;
    int m_lastGroup = 0;
    QString m_groupText;
    QList<Change> m_done;
    QList<Change> m_undone;
};

} // namespace apron
