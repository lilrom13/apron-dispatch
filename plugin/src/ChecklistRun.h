#pragma once

#include <set>
#include <string>
#include <vector>

// What is ticked in a checklist and where its reading stands. Free of the X-Plane SDK, so that it can be tested.

namespace apron_plugin {

struct CockpitChecklist {
    bool emergency = false;
    std::string title;
    std::vector<std::string> items;   // "Parking brake"
    std::vector<std::string> answers; // "SET", may be empty; as many as items
};

/**
 * One list is open at a time. While it is read out, an item is said and nothing more happens until check() or skip().
 * Every step returns what to say now, empty when the list is not being read out.
 */
class ChecklistRun {
public:
    void open(const CockpitChecklist& list);
    void close();
    void forgetTicks() { m_ticked.clear(); }

    // Takes the newest copy of the open list. An item loses its tick when its text or its figure changes.
    void update(const std::vector<CockpitChecklist>& lists);

    bool isOpen() const { return m_open; }
    bool isReading() const { return m_reading; }
    const CockpitChecklist& list() const { return m_list; }
    size_t cursor() const { return m_cursor; } // items.size() when past the last one
    bool isTicked(size_t item) const;
    size_t tickedCount() const;

    std::string start();  // reads out from the first item that is not ticked
    void stopReading() { m_reading = false; }
    std::string check();  // ticks the item and goes on
    std::string skip();   // goes on and leaves it open
    std::string repeat(); // says the item again, also when the list was not being read out
    std::string back();
    void toggle(size_t item); // a click on its line

private:
    std::string key(size_t item) const;
    std::string spoken(size_t item) const;
    std::string advance();
    size_t firstOpen(size_t from) const;

    CockpitChecklist m_list;
    std::set<std::string> m_ticked;
    size_t m_cursor = 0;
    bool m_open = false;
    bool m_reading = false;
};

} // namespace apron_plugin
