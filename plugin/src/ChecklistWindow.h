#pragma once

#include "ChecklistRun.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace apron_plugin {

// The checklist window in the cockpit and the commands that a pilot can bind to keys, buttons or a hat.
class ChecklistWindow {
public:
    // lists: those of the mission, owned by the caller. say: speaks with the voice of the system.
    ChecklistWindow(const std::vector<CockpitChecklist>& lists, std::function<void(const std::string&)> say);
    ~ChecklistWindow();
    ChecklistWindow(const ChecklistWindow&) = delete;
    ChecklistWindow& operator=(const ChecklistWindow&) = delete;

    void toggle();
    void listsChanged();
    void missionChanged(); // another flight starts with nothing ticked

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace apron_plugin
