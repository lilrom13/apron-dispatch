#include "ChecklistWindow.h"

#include <XPLMDataAccess.h>
#include <XPLMDisplay.h>
#include <XPLMGraphics.h>
#include <XPLMUtilities.h>

#if IBM
#include <windows.h>
#endif
#if APL
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <utility>

namespace apron_plugin {

namespace {

constexpr int kRowH = 22;
constexpr int kPad = 10;

struct Box {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool contains(int x, int y) const { return x >= left && x <= right && y >= bottom && y <= top; }
};

struct Color {
    float r, g, b;
};
constexpr Color kWhite{0.96f, 0.96f, 0.98f};
constexpr Color kGreen{0.42f, 0.92f, 0.52f};
constexpr Color kRed{0.98f, 0.45f, 0.40f};
constexpr Color kMuted{0.62f, 0.66f, 0.72f};

void fill(const Box& b, Color c, float alpha = 0.95f) {
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(c.r, c.g, c.b, alpha);
    glBegin(GL_QUADS); // clockwise, which X-Plane takes for the front
    glVertex2i(b.left, b.top);
    glVertex2i(b.right, b.top);
    glVertex2i(b.right, b.bottom);
    glVertex2i(b.left, b.bottom);
    glEnd();
}

void frame(const Box& b, Color c) {
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(c.r, c.g, c.b, 1.0f);
    glBegin(GL_LINE_LOOP);
    glVertex2i(b.left, b.bottom);
    glVertex2i(b.right, b.bottom);
    glVertex2i(b.right, b.top);
    glVertex2i(b.left, b.top);
    glEnd();
}

int widthOf(const std::string& text) {
    return static_cast<int>(XPLMMeasureString(xplmFont_Proportional, text.c_str(), static_cast<int>(text.size())));
}

void text(int x, int y, const std::string& s, Color c) {
    float rgb[3] = {c.r, c.g, c.b};
    XPLMDrawString(rgb, x, y, const_cast<char*>(s.c_str()), nullptr, xplmFont_Proportional);
}

std::string fit(std::string s, int width) {
    if (widthOf(s) <= width) return s;
    while (!s.empty() && widthOf(s + "..") > width) s.pop_back();
    return s + "..";
}

void button(const Box& b, const std::string& label, Color c = kWhite) {
    fill(b, {0.18f, 0.20f, 0.24f});
    frame(b, c);
    text(b.left + std::max(4, (b.right - b.left - widthOf(label)) / 2), b.bottom + (b.top - b.bottom - 10) / 2, label, c);
}

enum Command { CmdToggle, CmdCheck, CmdSkip, CmdRepeat, CmdBack, CmdCount };

} // namespace

struct ChecklistWindow::Impl {
    const std::vector<CockpitChecklist>& lists;
    std::function<void(const std::string&)> say;
    ChecklistRun run;
    XPLMWindowID window = nullptr;
    XPLMCommandRef commands[CmdCount] = {};
    bool emergency = false; // which lists the menu shows
    int scroll = 0;         // first row on show

    // Where things were drawn last
    std::vector<std::pair<Box, size_t>> rows; // line -> list index in the menu, item index in a list
    Box backButton, readButton, kindButton;

    Impl(const std::vector<CockpitChecklist>& l, std::function<void(const std::string&)> s) : lists(l), say(std::move(s)) {}

    bool visible() const { return window && XPLMGetWindowIsVisible(window) != 0; }

    void speak(const std::string& what) {
        if (!what.empty() && say) say(what);
    }

    // The line of the item that is next is kept on show
    void follow(int rowsThatFit) {
        const int cursor = static_cast<int>(run.cursor());
        const int count = static_cast<int>(run.list().items.size());
        if (cursor < count) {
            if (cursor < scroll) scroll = cursor;
            if (cursor >= scroll + rowsThatFit) scroll = cursor - rowsThatFit + 1;
        }
    }

    int rowsThatFit() const {
        int l = 0, t = 0, r = 0, b = 0;
        XPLMGetWindowGeometry(window, &l, &t, &r, &b);
        return std::max(1, (t - b - 2 * kPad - 30) / kRowH);
    }

    void draw() {
        glPushAttrib(GL_ENABLE_BIT);
        glDisable(GL_CULL_FACE);
        int l = 0, t = 0, r = 0, b = 0;
        XPLMGetWindowGeometry(window, &l, &t, &r, &b);
        fill({l, t, r, b}, {0.08f, 0.09f, 0.11f}, 0.95f);
        rows.clear();
        backButton = readButton = kindButton = {};

        const int top = t - kPad;
        int y = top - 30;
        const int fitting = rowsThatFit();
        if (!run.isOpen()) {
            text(l + kPad, top - 15, emergency ? "EMERGENCY" : "CHECKLISTS", emergency ? kRed : kWhite);
            kindButton = {r - kPad - 110, top, r - kPad, top - 22};
            button(kindButton, emergency ? "NORMAL" : "EMERGENCY", emergency ? kWhite : kRed);
            std::vector<size_t> shown;
            for (size_t i = 0; i < lists.size(); ++i) {
                if (lists[i].emergency == emergency) shown.push_back(i);
            }
            if (shown.empty()) {
                text(l + kPad, y - 15, emergency ? "No emergency checklists for this aircraft." : "No checklists. Select a mission.", kMuted);
            }
            scroll = std::clamp(scroll, 0, std::max(0, static_cast<int>(shown.size()) - fitting));
            for (int n = scroll; n < static_cast<int>(shown.size()) && n < scroll + fitting; ++n, y -= kRowH) {
                const Box row{l + kPad, y, r - kPad, y - kRowH + 3};
                button(row, fit(lists[shown[n]].title, row.right - row.left - 8), emergency ? kRed : kWhite);
                rows.push_back({row, shown[n]});
            }
        } else {
            const CockpitChecklist& list = run.list();
            backButton = {l + kPad, top, l + kPad + 60, top - 22};
            button(backButton, "LISTS");
            readButton = {r - kPad - 90, top, r - kPad, top - 22};
            button(readButton, run.isReading() ? "STOP" : "READ OUT", run.isReading() ? kGreen : kWhite);
            text(backButton.right + 10, top - 15, fit(list.title, readButton.left - backButton.right - 20), list.emergency ? kRed : kWhite);
            const int count = static_cast<int>(list.items.size());
            scroll = std::clamp(scroll, 0, std::max(0, count - fitting));
            for (int n = scroll; n < count && n < scroll + fitting; ++n, y -= kRowH) {
                const Box row{l + kPad, y, r - kPad, y - kRowH + 2};
                const bool ticked = run.isTicked(n);
                const Color color = ticked ? kGreen : kWhite;
                if (static_cast<size_t>(n) == run.cursor()) fill(row, {0.14f, 0.25f, 0.42f});

                // text ......... ANSWER [x]
                const Box box{row.right - 16, row.top - 3, row.right - 2, row.top - 17};
                if (ticked) {
                    fill(box, {0.11f, 0.54f, 0.29f});
                    text(box.left + 4, box.bottom + 3, "X", kWhite);
                }
                frame(box, color);
                const std::string answer = fit(list.answers[n], (row.right - row.left) / 2);
                const int answerX = box.left - 8 - widthOf(answer);
                const std::string name = fit(list.items[n], answerX - row.left - 24);
                const int baseline = row.bottom + 5;
                text(row.left + 4, baseline, name, color);
                text(answerX, baseline, answer, color);
                const int dotW = std::max(1, widthOf(" ."));
                std::string dots;
                for (int w = answerX - (row.left + 4 + widthOf(name)) - 8; w >= dotW; w -= dotW) dots += " .";
                text(row.left + 6 + widthOf(name), baseline, dots, kMuted);
                rows.push_back({row, static_cast<size_t>(n)});
            }
        }
        glPopAttrib();
    }

    void click(int x, int y) {
        if (run.isOpen()) {
            if (backButton.contains(x, y)) {
                run.close();
                scroll = 0;
            } else if (readButton.contains(x, y)) {
                if (run.isReading()) {
                    run.stopReading();
                } else {
                    speak(run.start());
                    follow(rowsThatFit());
                }
            } else {
                for (const auto& [box, item] : rows) {
                    if (!box.contains(x, y)) continue;
                    // while it is read out, a click on the item that is next does what the check command does
                    if (run.isReading() && item == run.cursor()) speak(run.check());
                    else run.toggle(item);
                    break;
                }
            }
            return;
        }
        if (kindButton.contains(x, y)) {
            emergency = !emergency;
            scroll = 0;
            return;
        }
        for (const auto& [box, index] : rows) {
            if (!box.contains(x, y) || index >= lists.size()) continue;
            run.open(lists[index]);
            scroll = 0;
            break;
        }
    }

    // False when the command has nothing to act on
    bool step(Command command) {
        if (!visible() || !run.isOpen()) return false;
        if (command == CmdCheck) speak(run.check());
        else if (command == CmdSkip) speak(run.skip());
        else if (command == CmdRepeat) speak(run.repeat());
        else if (command == CmdBack) speak(run.back());
        follow(rowsThatFit());
        return true;
    }

    void toggle() {
        if (!window) return;
        const bool show = !visible();
        if (show) {
            XPLMDataRef vr = XPLMFindDataRef("sim/graphics/VR/enabled");
            if (vr && XPLMGetDatai(vr) != 0) XPLMSetWindowPositioningMode(window, xplm_WindowVR, -1);
        } else {
            run.stopReading();
        }
        XPLMSetWindowIsVisible(window, show ? 1 : 0);
        if (show) XPLMBringWindowToFront(window);
    }

    static void onDraw(XPLMWindowID, void* self) { static_cast<Impl*>(self)->draw(); }
    static int onClick(XPLMWindowID, int x, int y, XPLMMouseStatus status, void* self) {
        if (status == xplm_MouseDown) static_cast<Impl*>(self)->click(x, y);
        return 1;
    }
    static int onRight(XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 1; }
    static XPLMCursorStatus onCursor(XPLMWindowID, int, int, void*) { return xplm_CursorDefault; }
    static int onWheel(XPLMWindowID, int, int, int, int clicks, void* self) {
        static_cast<Impl*>(self)->scroll -= clicks; // kept in range when drawn
        return 1;
    }
    static void onKey(XPLMWindowID, char, XPLMKeyFlags, char, void*, int) {}

    template <Command C>
    static int onCommand(XPLMCommandRef, XPLMCommandPhase phase, void* self) {
        auto* impl = static_cast<Impl*>(self);
        if (phase == xplm_CommandBegin) {
            if (C == CmdToggle) impl->toggle();
            else impl->step(C);
        }
        return 0;
    }
};

namespace {

struct CommandSpec {
    const char* name;
    const char* description;
};
constexpr CommandSpec kCommands[CmdCount] = {
    {"apron_dispatch/checklist_window", "Apron Dispatch: show or hide the checklists"},
    {"apron_dispatch/checklist_check", "Apron Dispatch: checklist, check the item and go on"},
    {"apron_dispatch/checklist_skip", "Apron Dispatch: checklist, next item without checking"},
    {"apron_dispatch/checklist_repeat", "Apron Dispatch: checklist, say the item again"},
    {"apron_dispatch/checklist_back", "Apron Dispatch: checklist, go back one item"},
};

} // namespace

ChecklistWindow::ChecklistWindow(const std::vector<CockpitChecklist>& lists, std::function<void(const std::string&)> say)
    : m_impl(std::make_unique<Impl>(lists, std::move(say))) {
    XPLMCreateWindow_t params{};
    params.structSize = sizeof(params);
    params.left = 120;
    params.top = 640;
    params.right = 540;
    params.bottom = 260;
    params.visible = 0;
    params.drawWindowFunc = Impl::onDraw;
    params.handleMouseClickFunc = Impl::onClick;
    params.handleRightClickFunc = Impl::onRight;
    params.handleMouseWheelFunc = Impl::onWheel;
    params.handleKeyFunc = Impl::onKey;
    params.handleCursorFunc = Impl::onCursor;
    params.refcon = m_impl.get();
    params.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    params.layer = xplm_WindowLayerFloatingWindows;
    m_impl->window = XPLMCreateWindowEx(&params);
    if (m_impl->window) {
        XPLMSetWindowPositioningMode(m_impl->window, xplm_WindowPositionFree, -1);
        XPLMSetWindowResizingLimits(m_impl->window, 340, 220, 700, 800);
        XPLMSetWindowTitle(m_impl->window, "Checklists");
    }

    const XPLMCommandCallback_f handlers[CmdCount] = {Impl::onCommand<CmdToggle>, Impl::onCommand<CmdCheck>, Impl::onCommand<CmdSkip>,
                                                      Impl::onCommand<CmdRepeat>, Impl::onCommand<CmdBack>};
    for (int i = 0; i < CmdCount; ++i) {
        m_impl->commands[i] = XPLMCreateCommand(kCommands[i].name, kCommands[i].description);
        XPLMRegisterCommandHandler(m_impl->commands[i], handlers[i], 0, m_impl.get());
    }
}

ChecklistWindow::~ChecklistWindow() {
    const XPLMCommandCallback_f handlers[CmdCount] = {Impl::onCommand<CmdToggle>, Impl::onCommand<CmdCheck>, Impl::onCommand<CmdSkip>,
                                                      Impl::onCommand<CmdRepeat>, Impl::onCommand<CmdBack>};
    for (int i = 0; i < CmdCount; ++i) XPLMUnregisterCommandHandler(m_impl->commands[i], handlers[i], 0, m_impl.get());
    if (m_impl->window) XPLMDestroyWindow(m_impl->window);
}

void ChecklistWindow::toggle() { m_impl->toggle(); }
void ChecklistWindow::listsChanged() { m_impl->run.update(m_impl->lists); }
void ChecklistWindow::missionChanged() {
    m_impl->run.close();
    m_impl->run.forgetTicks();
    m_impl->emergency = false;
    m_impl->scroll = 0;
}

} // namespace apron_plugin
