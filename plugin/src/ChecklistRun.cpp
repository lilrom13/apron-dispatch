#include "ChecklistRun.h"

namespace apron_plugin {

void ChecklistRun::open(const CockpitChecklist& list) {
    m_list = list;
    m_open = true;
    m_reading = false;
    m_cursor = firstOpen(0);
}

void ChecklistRun::close() {
    m_open = false;
    m_reading = false;
}

void ChecklistRun::update(const std::vector<CockpitChecklist>& lists) {
    if (!m_open) return;
    for (const CockpitChecklist& each : lists) {
        if (each.emergency != m_list.emergency || each.title != m_list.title) continue;
        if (each.items != m_list.items || each.answers != m_list.answers) {
            m_list = each;
            m_reading = false; // what was read out may no longer be what it says
            m_cursor = firstOpen(0);
        }
        return;
    }
    close();
}

std::string ChecklistRun::key(size_t item) const {
    return std::string(m_list.emergency ? "!" : "") + m_list.title + '\n' + std::to_string(item) + '\n' + m_list.items[item] + '\n' +
           m_list.answers[item];
}

bool ChecklistRun::isTicked(size_t item) const {
    return item < m_list.items.size() && m_ticked.count(key(item)) != 0;
}

size_t ChecklistRun::tickedCount() const {
    size_t n = 0;
    for (size_t i = 0; i < m_list.items.size(); ++i) n += isTicked(i) ? 1 : 0;
    return n;
}

size_t ChecklistRun::firstOpen(size_t from) const {
    while (from < m_list.items.size() && isTicked(from)) ++from;
    return from;
}

std::string ChecklistRun::spoken(size_t item) const {
    const std::string& answer = m_list.answers[item];
    return answer.empty() ? m_list.items[item] : m_list.items[item] + ", " + answer;
}

std::string ChecklistRun::start() {
    if (!m_open) return {};
    m_cursor = firstOpen(0);
    if (m_cursor >= m_list.items.size()) return m_list.title + " is complete";
    m_reading = true;
    return m_list.title + ". " + spoken(m_cursor);
}

std::string ChecklistRun::advance() {
    m_cursor = firstOpen(m_cursor + 1);
    if (m_cursor < m_list.items.size()) return m_reading ? spoken(m_cursor) : std::string();
    const bool wasReading = m_reading;
    m_reading = false;
    if (!wasReading) return {};
    const size_t left = m_list.items.size() - tickedCount();
    if (left == 0) return m_list.title + " complete";
    return "End of " + m_list.title + ", " + std::to_string(left) + (left == 1 ? " item open" : " items open");
}

std::string ChecklistRun::check() {
    if (!m_open || m_cursor >= m_list.items.size()) return {};
    m_ticked.insert(key(m_cursor));
    return advance();
}

std::string ChecklistRun::skip() {
    if (!m_open || m_cursor >= m_list.items.size()) return {};
    return advance();
}

std::string ChecklistRun::repeat() {
    if (!m_open || m_cursor >= m_list.items.size()) return {};
    return spoken(m_cursor);
}

std::string ChecklistRun::back() {
    if (!m_open || m_cursor == 0) return {};
    --m_cursor;
    return m_reading ? spoken(m_cursor) : std::string();
}

void ChecklistRun::toggle(size_t item) {
    if (!m_open || item >= m_list.items.size()) return;
    if (!m_ticked.erase(key(item))) m_ticked.insert(key(item));
    if (!m_reading) m_cursor = firstOpen(0);
}

} // namespace apron_plugin
