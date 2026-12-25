#include "ChecklistWindow.h"
#include "Chime.h"
#include "Protocol.h"
#include "TcpClient.h"
#include "Voice.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#elif defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMNavigation.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMUtilities.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef APRON_PLUGIN_VERSION
#define APRON_PLUGIN_VERSION "0.2.0"
#endif

namespace {

using namespace apron_plugin;

constexpr int kDefaultWinW = 540;
constexpr int kDefaultWinH = 315;
constexpr float kQuietAglMeters = 304.8f; // 1,000 ft AGL
constexpr int kMissionRowH = 22;

struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    bool contains(int x, int y) const { return x >= left && x <= right && y >= bottom && y <= top; }
};

enum class ViewMode {
    Missions,      // Main page: mission selection list
    MissionSetup,  // Pre-flight checks: airport, UTC time, live weather, load -> Start Mission
    ActiveMission, // Exclusive active flight page: Dep -> Arr straight timeline, mission timer, End Mission
    AudioSettings  // Alert volume slider, chime/speech toggles, and OS voice selector
};

// The mission's route on its way into the FMS
struct PlanLoad {
    enum class State { None, Asked, Failed, Loaded } state = State::None;
    std::string missionId;
    std::string name;
    std::string message;
    float sinceSec = 0.0f;
};

struct MissionRowHit {
    Rect rect;
    std::string id;
};

struct PluginContext {
    XPLMWindowID window = nullptr;
    XPLMFlightLoopID flightLoop = nullptr;
    XPLMMenuID menu = nullptr;
    int menuSlot = -1;
    int menuItemSound = -1;
    int menuItemSpeech = -1;

    XPLMCommandRef cmdToggle = nullptr;
    XPLMCommandRef cmdAck = nullptr;

    // Flight position, local placement, time, weather & VR datarefs
    XPLMDataRef drLat = nullptr;
    XPLMDataRef drLon = nullptr;
    XPLMDataRef drElevMeters = nullptr;
    XPLMDataRef drAglMeters = nullptr;
    XPLMDataRef drVsFpm = nullptr;
    XPLMDataRef drOnGround = nullptr;
    XPLMDataRef drVrEnabled = nullptr;
    XPLMDataRef drWxSource = nullptr;
    XPLMDataRef drWxChangeMode = nullptr;
    XPLMDataRef drParkingBrake = nullptr;
    XPLMDataRef drEngRunning = nullptr;
    XPLMDataRef drGroundSpeed = nullptr;
    XPLMDataRef drZuluSec = nullptr;
    XPLMDataRef drLocalSec = nullptr;
    XPLMDataRef drLocalDateDays = nullptr;
    XPLMDataRef drUseSystemTime = nullptr;
    XPLMDataRef drReplay = nullptr;

    // Aircraft weight, fuel & CG datarefs
    XPLMDataRef drEmptyKg = nullptr;
    XPLMDataRef drStationMaxKg = nullptr;
    XPLMDataRef drStationRefZ = nullptr;
    XPLMDataRef drStationsKg = nullptr;
    XPLMDataRef drFixedPayloadKg = nullptr;
    XPLMDataRef drTankRat = nullptr;
    XPLMDataRef drFuelTanksKg = nullptr;
    XPLMDataRef drFuelTotalKg = nullptr;
    XPLMDataRef drCgZFwd = nullptr;
    XPLMDataRef drCgZAft = nullptr;
    XPLMDataRef drCgOffsetZ = nullptr;

    std::unique_ptr<TcpClient> tcp;
    std::unique_ptr<CockpitChime> chime;
    std::unique_ptr<CockpitVoice> voice;
    std::unique_ptr<ChecklistWindow> checklists;
    std::string checklistsMissionId;
    Rect btnChecklists;
    PluginLinkState linkState;

    ViewMode viewMode = ViewMode::Missions;
    ViewMode returnViewMode = ViewMode::Missions;
    int missionScroll = 0;
    std::string configuredMissionId;
    std::string setupFeedback;
    bool setupFeedbackOk = true;
    PlanLoad plan;
    PreflightReadiness lastReadiness;
    MissionTimeline timeline;

    bool soundEnabled = true;
    bool speechEnabled = false;
    float alertVolume = 0.80f; // 0.0 .. 1.0
    std::string savedVoiceId;
    bool draggingVolume = false;
    bool prevLowAgl = true;
    int savedLeft = 60;
    int savedTop = 580;
    int savedRight = 60 + kDefaultWinW;
    int savedBottom = 580 - kDefaultWinH;
    std::string settingsPath;

    // Dynamic hitboxes updated during draw
    Rect btnAck;
    Rect btnPrev;
    Rect btnNext;
    Rect btnMissions;
    Rect btnSetup;
    Rect btnAudio;
    Rect btnSetTime;
    Rect btnEnableWx;
    Rect btnApplyLoad;
    Rect btnLoadPlan;
    Rect btnStartMission;
    Rect btnEndMission;
    Rect btnEndHere; // landed at another airport than planned
    Rect btnBack;
    Rect btnScrollUp;
    Rect btnScrollDown;
    Rect btnHide;

    // Audio & Voice view controls
    Rect btnToggleSound;
    Rect btnToggleSpeech;
    Rect sliderVolumeTrack;
    Rect btnTestChime;
    Rect btnVoicePrev;
    Rect btnVoiceNext;
    Rect btnTestVoice;

    bool showBtnAck = false;
    bool showBtnPager = false;
    bool showBtnMissions = false;
    bool showBtnSetup = false;
    bool showBtnAudio = false;
    bool showBtnSetTime = false;
    bool showBtnEnableWx = false;
    bool showBtnApplyLoad = false;
    bool showBtnLoadPlan = false;
    bool showBtnStartMission = false;
    bool startMissionEnabled = false;
    bool showBtnEndMission = false;
    bool showBtnEndHere = false;
    bool showBtnBack = false;
    bool showBtnScroll = false;
    std::vector<MissionRowHit> missionHits;
    bool windowPoppedOut = false;
};

PluginContext* g_ctx = nullptr;

// ---- X-Plane's Log.txt -------------------------------------------------------------------------

// Written to the file at once, so that it is there after a crash. Main thread only, and only for what the pilot
// does and what comes of it: X-Plane and all plugins share this file.
void logLine(const std::string& text) {
    std::string line = "[Apron Dispatch] " + text;
    for (char& c : line) {
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    }
    line += '\n';
    XPLMDebugString(line.c_str());
}

// ---- Settings persistence (<pluginDir>/settings.ini) ------------------------------------------

std::string computeSettingsPath() {
    char path[512] = {};
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, path, nullptr, nullptr);
    std::string p(path);
    for (int strip = 0; strip < 2; ++strip) {
        const size_t pos = p.find_last_of("/\\");
        if (pos == std::string::npos) break;
        p.resize(pos);
    }
    return p + "/settings.ini";
}

double parseIniDouble(std::string_view sv, double fallback) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) sv.remove_suffix(1);
    if (sv.empty()) return fallback;
    double value = fallback;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
    if (ec == std::errc{} && ptr != sv.data() && std::isfinite(value)) return value;
    return fallback;
#else
    std::istringstream iss{std::string(sv)};
    iss.imbue(std::locale::classic());
    if ((iss >> value) && std::isfinite(value)) return value;
    return fallback;
#endif
}

void loadSettings(PluginContext& ctx) {
    if (ctx.settingsPath.empty()) return;
    std::ifstream in(ctx.settingsPath);
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq);
        const std::string v = line.substr(eq + 1);
        if (k == "sound") ctx.soundEnabled = (v != "0");
        else if (k == "speech") ctx.speechEnabled = (v == "1");
        else if (k == "volume") ctx.alertVolume = std::clamp(static_cast<float>(parseIniDouble(v, 0.8)), 0.0f, 1.0f);
        else if (k == "voice_id") ctx.savedVoiceId = v;
        else if (k == "left") ctx.savedLeft = std::atoi(v.c_str());
        else if (k == "top") ctx.savedTop = std::atoi(v.c_str());
        else if (k == "right") ctx.savedRight = std::atoi(v.c_str());
        else if (k == "bottom") ctx.savedBottom = std::atoi(v.c_str());
    }
    if (ctx.savedRight - ctx.savedLeft < 500 || ctx.savedTop - ctx.savedBottom < 290) {
        ctx.savedLeft = 60;
        ctx.savedTop = 580;
        ctx.savedRight = 60 + kDefaultWinW;
        ctx.savedBottom = 580 - kDefaultWinH;
    }
}

void saveSettings(PluginContext& ctx) {
    if (ctx.settingsPath.empty()) return;
    if (ctx.window) {
        int l = 0, t = 0, r = 0, b = 0;
        XPLMGetWindowGeometry(ctx.window, &l, &t, &r, &b);
        if (r - l >= 340 && t - b >= 200) {
            ctx.savedLeft = l;
            ctx.savedTop = t;
            ctx.savedRight = r;
            ctx.savedBottom = b;
        }
    }
    std::ofstream out(ctx.settingsPath, std::ios::trunc);
    if (!out.is_open()) return;
    out << "sound=" << (ctx.soundEnabled ? "1" : "0") << "\n";
    out << "speech=" << (ctx.speechEnabled ? "1" : "0") << "\n";
    out << "volume=" << ctx.alertVolume << "\n";
    out << "voice_id=" << (ctx.voice ? ctx.voice->selectedId() : ctx.savedVoiceId) << "\n";
    out << "left=" << ctx.savedLeft << "\n";
    out << "top=" << ctx.savedTop << "\n";
    out << "right=" << ctx.savedRight << "\n";
    out << "bottom=" << ctx.savedBottom << "\n";
}

// ---- Drawing helpers --------------------------------------------------------------------------

// X-Plane can leave face culling on, which hides the filled shapes that go round the other way and shows the lines
struct NoCulling {
    NoCulling() {
        glPushAttrib(GL_ENABLE_BIT);
        glDisable(GL_CULL_FACE);
    }
    ~NoCulling() { glPopAttrib(); }
    NoCulling(const NoCulling&) = delete;
    NoCulling& operator=(const NoCulling&) = delete;
};

void drawRect(int l, int t, int r, int b, float red, float green, float blue, float alpha) {
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(red, green, blue, alpha);
    glBegin(GL_QUADS); // clockwise, which X-Plane takes for the front
    glVertex2i(l, t);
    glVertex2i(r, t);
    glVertex2i(r, b);
    glVertex2i(l, b);
    glEnd();
}

void drawBorder(int l, int t, int r, int b, float red, float green, float blue, float alpha) {
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(red, green, blue, alpha);
    glBegin(GL_LINE_LOOP);
    glVertex2i(l, b);
    glVertex2i(r, b);
    glVertex2i(r, t);
    glVertex2i(l, t);
    glEnd();
}

enum class ButtonStyle { Neutral, Accent, Positive };

void drawButton(const Rect& rc, const char* label, ButtonStyle style = ButtonStyle::Neutral, bool enabled = true) {
    if (!enabled) {
        drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.14f, 0.15f, 0.17f, 0.82f);
        drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.30f, 0.32f, 0.36f, 0.72f);
    } else if (style == ButtonStyle::Positive) {
        drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.10f, 0.48f, 0.22f, 0.96f);
        drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.44f, 0.92f, 0.56f, 0.96f);
    } else if (style == ButtonStyle::Accent) {
        drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.14f, 0.38f, 0.62f, 0.96f);
        drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.55f, 0.80f, 1.0f, 0.95f);
    } else {
        drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.18f, 0.20f, 0.24f, 0.92f);
        drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.45f, 0.48f, 0.54f, 0.90f);
    }
    float col[3] = {enabled ? 0.96f : 0.48f, enabled ? 0.96f : 0.50f, enabled ? 0.98f : 0.54f};
    const int tw = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, label, static_cast<int>(std::strlen(label))));
    const int tx = rc.left + std::max(4, (rc.right - rc.left - tw) / 2);
    const int ty = rc.bottom + (rc.top - rc.bottom - 10) / 2;
    XPLMDrawString(col, tx, ty, const_cast<char*>(label), nullptr, xplmFont_Proportional);
}

std::string fitText(const std::string& text, int maxWidthPx) {
    if (text.empty()) return text;
    if (XPLMMeasureString(xplmFont_Proportional, text.c_str(), static_cast<int>(text.size())) <= maxWidthPx) {
        return text;
    }
    std::string s = text;
    while (s.size() > 4) {
        s.pop_back();
        const std::string cand = s + "...";
        if (XPLMMeasureString(xplmFont_Proportional, cand.c_str(), static_cast<int>(cand.size())) <= maxWidthPx) {
            return cand;
        }
    }
    return s;
}

// ---- Simulator Read / Write Helpers -----------------------------------------------------------

bool isAircraftOnGround(const PluginContext& ctx) {
    if (ctx.drOnGround) return XPLMGetDatai(ctx.drOnGround) != 0;
    if (ctx.drAglMeters) return XPLMGetDataf(ctx.drAglMeters) < 5.0f;
    return true;
}

// In the unit that the program shows loads in
std::string loadText(const AircraftConfig& cfg, double kg) {
    return std::to_string(std::lround(cfg.loadsInPounds ? kg * 2.20462 : kg)) + (cfg.loadsInPounds ? " lb" : " kg");
}

// The same for fuel and aircraft weights
std::string weightText(const AircraftConfig& cfg, double kg) {
    return std::to_string(std::lround(cfg.weightsInKilograms ? kg : kg * 2.20462)) + (cfg.weightsInKilograms ? " kg" : " lb");
}

double crewKg(const PluginContext& ctx) {
    return ctx.drEmptyKg ? crewWeightKg(ctx.linkState.aircraftConfig.bowKg, XPLMGetDataf(ctx.drEmptyKg)) : 0.0;
}

bool isBriefingLoadMatched(const PluginContext& ctx) {
    const AircraftConfig& cfg = ctx.linkState.aircraftConfig;
    if (!cfg.available) return false;
    if (!cfg.missionId.empty() && ctx.configuredMissionId == cfg.missionId) return true;
    if (cfg.payloadKg <= 1.0 && cfg.fuelKg <= 1.0) return true;
    bool fuelOk = true;
    if (cfg.fuelKg > 1.0 && ctx.drFuelTotalKg) {
        const double actualFuelKg = static_cast<double>(XPLMGetDataf(ctx.drFuelTotalKg));
        fuelOk = std::abs(actualFuelKg - cfg.fuelKg) <= std::max(60.0, cfg.fuelKg * 0.06);
    }
    bool payloadOk = true;
    const double loadKg = cfg.payloadKg + crewKg(ctx);
    if (loadKg > 1.0 && ctx.drFixedPayloadKg) {
        double actualPayloadKg = static_cast<double>(XPLMGetDataf(ctx.drFixedPayloadKg));
        if (ctx.drStationsKg) {
            float st[16] = {};
            const int n = XPLMGetDatavf(ctx.drStationsKg, st, 0, 16);
            double sum = 0.0;
            for (int i = 0; i < n; ++i) sum += std::max(0.0f, st[i]);
            if (sum > 0.5) actualPayloadKg = sum;
        }
        payloadOk = std::abs(actualPayloadKg - loadKg) <= std::max(60.0, loadKg * 0.08);
    }
    return fuelOk && payloadOk;
}

int currentWeatherSource(const PluginContext& ctx) {
    if (!ctx.drWxSource) return -1;
    return XPLMGetDatai(ctx.drWxSource);
}

PreflightReadiness currentReadiness(const PluginContext& ctx) {
    const double lat = ctx.drLat ? XPLMGetDatad(ctx.drLat) : 0.0;
    const double lon = ctx.drLon ? XPLMGetDatad(ctx.drLon) : 0.0;
    const int localDays = ctx.drLocalDateDays ? XPLMGetDatai(ctx.drLocalDateDays) : -1;
    const double zuluSec = ctx.drZuluSec ? static_cast<double>(XPLMGetDataf(ctx.drZuluSec)) : -1.0;
    const double localSec = ctx.drLocalSec ? static_cast<double>(XPLMGetDataf(ctx.drLocalSec)) : -1.0;
    const int64_t wallSec = static_cast<int64_t>(std::time(nullptr));
    return evaluatePreflightReadiness(ctx.linkState.aircraftConfig, isAircraftOnGround(ctx),
                                      lat, lon, localDays, zuluSec, localSec, wallSec,
                                      currentWeatherSource(ctx), isBriefingLoadMatched(ctx));
}

void enableLiveWeather(PluginContext& ctx) {
    if (!ctx.drWxChangeMode) {
        ctx.setupFeedback = "X-Plane live weather dataref is unavailable.";
        ctx.setupFeedbackOk = false;
        return;
    }
    XPLMSetDatai(ctx.drWxChangeMode, 7); // 7 = Using Real Weather in X-Plane 12
    ctx.setupFeedback = "X-Plane Live Real Weather enabled.";
    ctx.setupFeedbackOk = true;
}

bool isAnyEngineRunning(const PluginContext& ctx) {
    if (!ctx.drEngRunning) return false;
    int eng[8] = {};
    const int n = XPLMGetDatavi(ctx.drEngRunning, eng, 0, 8);
    for (int i = 0; i < n; ++i) {
        if (eng[i] != 0) return true;
    }
    return false;
}

ArrivalReadiness currentArrivalReadiness(const PluginContext& ctx) {
    const double lat = ctx.drLat ? XPLMGetDatad(ctx.drLat) : 0.0;
    const double lon = ctx.drLon ? XPLMGetDatad(ctx.drLon) : 0.0;
    const double gsKts = ctx.drGroundSpeed
        ? std::max(0.0, static_cast<double>(XPLMGetDataf(ctx.drGroundSpeed)) * 1.943844492)
        : 0.0;
    const bool brakeSet = ctx.drParkingBrake ? (XPLMGetDataf(ctx.drParkingBrake) > 0.25f) : false;
    return evaluateArrivalReadiness(ctx.linkState.aircraftConfig,
                                    isAircraftOnGround(ctx), lat, lon,
                                    gsKts, isAnyEngineRunning(ctx), brakeSet);
}

void showWindow(PluginContext& ctx, bool visible) {
    if (!ctx.window) return;
    if (visible && ctx.drVrEnabled && XPLMGetDatai(ctx.drVrEnabled) != 0) {
        XPLMSetWindowPositioningMode(ctx.window, xplm_WindowVR, -1);
    }
    if ((XPLMGetWindowIsVisible(ctx.window) != 0) != visible) logLine(visible ? "Window opened" : "Window closed");
    XPLMSetWindowIsVisible(ctx.window, visible ? 1 : 0);
    if (visible) XPLMBringWindowToFront(ctx.window);
}

void setSimTimeToBriefing(PluginContext& ctx) {
    const AircraftConfig& cfg = ctx.linkState.aircraftConfig;
    if (!cfg.available || cfg.departureEpochSec <= 0) {
        ctx.setupFeedback = "No departure UTC time in briefing.";
        ctx.setupFeedbackOk = false;
        return;
    }
    // Set X-Plane clock to 15 minutes before briefed departure UTC (cleanly inside the 1-hour window).
    const int64_t targetUtc = cfg.departureEpochSec - kDefaultPreDepOffsetSec;
    const double lon = cfg.hasDeparturePos ? cfg.departureLon : (ctx.drLon ? XPLMGetDatad(ctx.drLon) : 0.0);
    int targetLocalDays = 0;
    float targetZuluSec = 0.0f;
    computeSetTimeDatarefs(targetUtc, lon, targetLocalDays, targetZuluSec);

    if (ctx.drUseSystemTime) XPLMSetDatai(ctx.drUseSystemTime, 0);
    if (ctx.drLocalDateDays) XPLMSetDatai(ctx.drLocalDateDays, targetLocalDays);
    if (ctx.drZuluSec) XPLMSetDataf(ctx.drZuluSec, targetZuluSec);

    ctx.setupFeedback = "Sim UTC set to " + formatHhMmZ(targetUtc) + " (15 min before ETD).";
    ctx.setupFeedbackOk = true;
}

void applyBriefingToAircraft(PluginContext& ctx) {
    const AircraftConfig& cfg = ctx.linkState.aircraftConfig;
    if (!cfg.available) {
        ctx.setupFeedback = "No mission briefing configuration available.";
        ctx.setupFeedbackOk = false;
        return;
    }
    if (!isAircraftOnGround(ctx)) {
        ctx.setupFeedback = "Aircraft must be on the ground to apply load & fuel.";
        ctx.setupFeedbackOk = false;
        return;
    }

    const double crew = crewKg(ctx);
    bool wroteStations = false;
    if (ctx.drStationMaxKg && ctx.drStationsKg) {
        std::vector<float> maxKg(9, 0.0f);
        std::vector<float> refZ(9, 0.0f);
        XPLMGetDatavf(ctx.drStationMaxKg, maxKg.data(), 0, 9);
        if (ctx.drStationRefZ) XPLMGetDatavf(ctx.drStationRefZ, refZ.data(), 0, 9);
        const bool hasActiveStation = std::any_of(maxKg.begin(), maxKg.end(), [](float v) { return v > kMinStationKg; });
        if (hasActiveStation) {
            std::vector<float> loads = distributePayloadToStations(cfg.payloadKg, cfg.stationsKg, maxKg, refZ, crew);
            XPLMSetDatavf(ctx.drStationsKg, loads.data(), 0, 9);
            wroteStations = true;
        }
    }
    if (!wroteStations && ctx.drFixedPayloadKg) {
        XPLMSetDataf(ctx.drFixedPayloadKg, static_cast<float>(std::max(0.0, cfg.payloadKg) + crew));
    }

    if (ctx.drFuelTanksKg && cfg.fuelKg > 0.0) {
        std::vector<float> ratios(9, 0.0f);
        if (ctx.drTankRat) XPLMGetDatavf(ctx.drTankRat, ratios.data(), 0, 9);
        std::vector<float> fuel = distributeFuelToTanks(cfg.fuelKg, ratios);
        XPLMSetDatavf(ctx.drFuelTanksKg, fuel.data(), 0, 9);
    }

    bool wroteCg = false;
    if (cfg.hasCg) {
        const float fwd = ctx.drCgZFwd ? XPLMGetDataf(ctx.drCgZFwd) : 0.0f;
        const float aft = ctx.drCgZAft ? XPLMGetDataf(ctx.drCgZAft) : 0.0f;
        const float targetZ = computeTargetCgOffsetZ(cfg, fwd, aft);
        if (ctx.drCgOffsetZ) {
            XPLMSetDataf(ctx.drCgOffsetZ, targetZ);
            wroteCg = true;
        }
    }

    ctx.configuredMissionId = cfg.missionId;
    const float actualPayloadKg = ctx.drFixedPayloadKg ? XPLMGetDataf(ctx.drFixedPayloadKg) : static_cast<float>(cfg.payloadKg + crew);
    const float actualFuelKg = ctx.drFuelTotalKg ? XPLMGetDataf(ctx.drFuelTotalKg) : static_cast<float>(cfg.fuelKg);

    char buf[160];
    const double emptyKg = ctx.drEmptyKg ? XPLMGetDataf(ctx.drEmptyKg) : 0.0;
    if (crew <= 0.0 && cfg.bowKg > 0.0 && emptyKg > 0.0 && std::abs(cfg.bowKg - emptyKg) > 30.0) {
        std::snprintf(buf, sizeof(buf), "Load applied without crew: BOW %s, but X-Plane's empty weight is %s.",
                      weightText(cfg, cfg.bowKg).c_str(), weightText(cfg, emptyKg).c_str());
        ctx.setupFeedback = buf;
        ctx.setupFeedbackOk = false;
        return;
    }
    std::snprintf(buf, sizeof(buf), "Load applied: %s with %s crew, %s fuel%s.",
                  loadText(cfg, actualPayloadKg).c_str(), loadText(cfg, crew).c_str(),
                  weightText(cfg, actualFuelKg).c_str(),
                  wroteCg ? ", CG set" : "");
    ctx.setupFeedback = buf;
    ctx.setupFeedbackOk = true;
}

int64_t currentSimUtcSec(const PluginContext& ctx) {
    const double lon = ctx.drLon ? XPLMGetDatad(ctx.drLon) : 0.0;
    const int localDays = ctx.drLocalDateDays ? XPLMGetDatai(ctx.drLocalDateDays) : -1;
    const double zuluSec = ctx.drZuluSec ? static_cast<double>(XPLMGetDataf(ctx.drZuluSec)) : -1.0;
    const double localSec = ctx.drLocalSec ? static_cast<double>(XPLMGetDataf(ctx.drLocalSec)) : -1.0;
    const int64_t wallSec = static_cast<int64_t>(std::time(nullptr));
    const int64_t refEpoch = (ctx.linkState.aircraftConfig.departureEpochSec > 0)
        ? ctx.linkState.aircraftConfig.departureEpochSec
        : wallSec;
    return simUtcEpochFromDatarefs(localDays, zuluSec, localSec, lon, refEpoch);
}

// A button of the setup page, with the line before the work: a crash in it shows which one it was
void runSetupAction(PluginContext& ctx, const char* button, void (*action)(PluginContext&)) {
    logLine(std::string(button) + " pressed");
    action(ctx);
    if (!ctx.setupFeedback.empty()) logLine(std::string(button) + ": " + ctx.setupFeedback);
}

void startSelectedMission(PluginContext& ctx) {
    logLine("START MISSION pressed");
    const AircraftConfig& cfg = ctx.linkState.aircraftConfig;
    const PreflightReadiness rd = currentReadiness(ctx);
    if (!ctx.linkState.connected || !cfg.available || !rd.canStart()) {
        ctx.setupFeedback = "Resolve all [!!] pre-flight checks before starting.";
        ctx.setupFeedbackOk = false;
        logLine("START MISSION: " + ctx.setupFeedback);
        return;
    }
    const bool acftDone = isBriefingLoadMatched(ctx);
    const std::string simIso = formatIsoUtc(rd.simUtcEpochSec);
    if (ctx.tcp && ctx.tcp->isConnected()) {
        ctx.tcp->sendLine(encodeStartMission(cfg.missionId, acftDone, cfg.departureIcao, simIso));
    }
    startMissionTimeline(ctx.timeline, cfg, XPLMGetElapsedTime(), rd.simUtcEpochSec);
    ctx.linkState.startedMissionId = cfg.missionId;
    ctx.linkState.completedMissionId.clear();
    ctx.linkState.completedMessage.clear();
    ctx.viewMode = ViewMode::ActiveMission;
    if (ctx.soundEnabled && ctx.chime) {
        ctx.chime->play(1, ctx.alertVolume);
    }
}

void endActiveMission(PluginContext& ctx, bool isAbort = false) {
    const std::string id = !ctx.timeline.missionId.empty()
        ? ctx.timeline.missionId
        : ctx.linkState.selectedMissionId;
    logLine(isAbort ? "Mission aborted" : "Mission ended with its button");
    if (!id.empty() && ctx.tcp && ctx.tcp->isConnected()) {
        if (isAbort) {
            ctx.tcp->sendLine(encodeAbortMission(id));
        } else {
            ctx.tcp->sendLine(encodeCompleteMission(id));
        }
    }
    ctx.timeline = MissionTimeline{};
    ctx.linkState.startedMissionId.clear();
    ctx.linkState.startedMessage.clear();
    ctx.linkState.completedMissionId.clear();
    ctx.linkState.completedMessage.clear();
    ctx.linkState.alerts.clear();
    ctx.linkState.currentIndex = 0;
    ctx.setupFeedback.clear();
    ctx.viewMode = ViewMode::Missions;
}

void askForFlightPlan(PluginContext& ctx) {
    ctx.setupFeedback.clear();
    ctx.plan = PlanLoad{};
    ctx.plan.missionId = ctx.linkState.aircraftConfig.missionId;
    ctx.plan.sinceSec = XPLMGetElapsedTime();
    if (!ctx.tcp || !ctx.tcp->isConnected()) {
        ctx.plan.state = PlanLoad::State::Failed;
        ctx.plan.message = "Apron Dispatch is not connected.";
        return;
    }
    ctx.plan.state = PlanLoad::State::Asked;
    ctx.tcp->sendLine(encodeRequestFlightPlan(ctx.plan.missionId));
}

void loadFlightPlan(PluginContext& ctx, const ApplyResult& res) {
    if (ctx.plan.state != PlanLoad::State::Asked || res.flightPlanMissionId != ctx.plan.missionId) return;
    ctx.plan.name = res.flightPlanName;
    ctx.plan.message = res.flightPlanMessage;
    if (res.flightPlanText.empty()) {
        ctx.plan.state = PlanLoad::State::Failed;
        logLine("Flight plan not loaded: " + ctx.plan.message);
        return;
    }
    // In X-Plane since 12.1, which is newer than this SDK
    using LoadPlan = void (*)(int device, const char* buffer, unsigned int length);
    const auto load = reinterpret_cast<LoadPlan>(XPLMFindSymbol("XPLMLoadFMSFlightPlan"));
    if (!load) {
        ctx.plan.state = PlanLoad::State::Failed;
        ctx.plan.message = "X-Plane 12.1 needed. Load " + ctx.plan.name + " in the FMS yourself.";
        logLine("Flight plan not loaded: " + ctx.plan.message);
        return;
    }
    for (const int device : {0, 1}) { // the pilot's and the co-pilot's unit
        logLine("Loading flight plan " + ctx.plan.name + " into FMS " + std::to_string(device + 1));
        load(device, res.flightPlanText.c_str(), static_cast<unsigned int>(res.flightPlanText.size()));
    }
    logLine("Flight plan handed to X-Plane");
    ctx.plan.state = PlanLoad::State::Loaded;
    ctx.plan.sinceSec = XPLMGetElapsedTime();
}

struct PlanStatus {
    PlanLoad::State state = PlanLoad::State::None;
    std::string text;
};

PlanStatus planStatus(PluginContext& ctx) {
    using State = PlanLoad::State;
    PlanLoad& plan = ctx.plan;
    if (plan.missionId != ctx.linkState.aircraftConfig.missionId) plan = PlanLoad{};
    const float waited = XPLMGetElapsedTime() - plan.sinceSec;
    if (plan.state == State::Asked && waited > 8.0f) {
        plan.state = State::Failed;
        plan.message = "No answer. Is Apron Dispatch up to date?";
        logLine("Flight plan not loaded: " + plan.message);
    }
    switch (plan.state) {
        case State::None: return {State::None, "Flight plan: not loaded"};
        case State::Asked: return {State::Asked, "Flight plan: loading..."};
        case State::Failed: return {State::Failed, "[!!] " + plan.message};
        case State::Loaded: break;
    }
    const int points = XPLMCountFMSEntries();
    if (points >= 2) return {State::Loaded, "[OK] Flight plan: " + plan.name + " in the FMS (" + std::to_string(points) + " points)"};
    if (waited < 5.0f) return {State::Asked, "Flight plan: loading..."};
    return {State::Failed, "[!!] The FMS is empty. Load " + plan.name + " there yourself."}; // an aircraft with an FMC of its own
}

void acknowledgeCurrent(PluginContext& ctx) {
    auto& alerts = ctx.linkState.alerts;
    ctx.linkState.currentIndex = currentAlert(ctx.linkState); // never one that is still held back
    if (ctx.linkState.currentIndex >= alerts.size()) return;
    CockpitAlert& cur = alerts[ctx.linkState.currentIndex];
    logLine("Alert acknowledged: " + cur.title);
    cur.acknowledged = true;
    if (ctx.tcp && ctx.tcp->isConnected()) {
        ctx.tcp->sendLine(encodeAck(cur.id, cur.revision));
    }
    alerts.erase(alerts.begin() + static_cast<std::ptrdiff_t>(ctx.linkState.currentIndex));
    if (ctx.linkState.currentIndex >= alerts.size() && !alerts.empty()) {
        ctx.linkState.currentIndex = alerts.size() - 1;
    }
}

void handleAlertTriggers(PluginContext& ctx, const ApplyResult& res) {
    if (res.missionStartedReply) {
        ctx.setupFeedback = res.missionStartedMessage;
        ctx.setupFeedbackOk = res.missionStartedOk;
        logLine((res.missionStartedOk ? "The program has started it: " : "The program did not start it: ") + res.missionStartedMessage);
        if (res.missionStartedOk) {
            if (!ctx.timeline.active && ctx.linkState.aircraftConfig.available) {
                startMissionTimeline(ctx.timeline, ctx.linkState.aircraftConfig,
                                     XPLMGetElapsedTime(), currentSimUtcSec(ctx));
            }
            ctx.viewMode = ViewMode::ActiveMission;
        } else {
            ctx.timeline = MissionTimeline{};
            ctx.viewMode = ViewMode::MissionSetup;
        }
    }
    if (res.flightPlanReply) {
        loadFlightPlan(ctx, res);
        if (!ctx.plan.message.empty()) { // the row has no room for all of it
            ctx.setupFeedback = ctx.plan.message;
            ctx.setupFeedbackOk = false;
        }
    }
    if (res.missionCompletedReply) {
        if (!ctx.timeline.active && ctx.linkState.aircraftConfig.available) {
            startMissionTimeline(ctx.timeline, ctx.linkState.aircraftConfig,
                                 XPLMGetElapsedTime(), currentSimUtcSec(ctx));
        }
        logLine("Mission completed: " + res.missionCompletedMessage);
        markTimelineCompleted(ctx.timeline, XPLMGetElapsedTime(), currentSimUtcSec(ctx),
                              res.missionCompletedMessage);
        ctx.viewMode = ViewMode::ActiveMission;
    }
    if (res.newAlertArrived && ctx.timeline.active) {
        ctx.viewMode = ViewMode::ActiveMission;
    }
    if (res.openWindow) showWindow(ctx, true);
    if (res.chimeLevel > 0 && ctx.soundEnabled && ctx.chime) {
        ctx.chime->play(res.chimeLevel, ctx.alertVolume);
    }
    if (res.speak && ctx.speechEnabled && !res.speakText.empty() && ctx.voice) {
        ctx.voice->speak(res.speakText, ctx.alertVolume);
    }
}

void triggerTestAlert(PluginContext& ctx) {
    CockpitAlert sample;
    sample.id = "test-sample";
    sample.revision = 1;
    sample.level = "caution";
    sample.word = "Storm";
    sample.title = "Thunderstorms ahead";
    sample.lines = {"Tops FL360, cover 35%, moving NE 25 kt", "Test alert from Plugins > Apron Dispatch"};
    sample.note = "Not in the briefing";
    sample.confidence = "high";
    sample.reachedEpochSec = static_cast<int64_t>(std::time(nullptr)) + 24 * 60;
    sample.sound = true;

    ctx.linkState.alerts.push_back(sample);
    ctx.linkState.currentIndex = ctx.linkState.alerts.size() - 1;
    ApplyResult r;
    r.openWindow = true;
    r.newAlertArrived = true;
    r.chimeLevel = 1;
    r.speak = true;
    r.speakText = "Weather caution. Thunderstorms ahead, in 24 minutes.";
    handleAlertTriggers(ctx, r);
}

// ---- XPLM Window Drawing ----------------------------------------------------------------------

void onDrawWindow(XPLMWindowID inWindowID, void* inRefcon) {
    auto* ctx = static_cast<PluginContext*>(inRefcon);
    if (!ctx) return;
    const NoCulling noCulling;

    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(inWindowID, &l, &t, &r, &b);
    const int pad = 12;
    int contentW = std::max(140, (r - l) - 2 * pad);

    // Dark cockpit-friendly background
    drawRect(l, t, r, b, 0.08f, 0.09f, 0.11f, 0.94f);

    // Header bar
    const int headerH = 24;
    drawRect(l, t, r, t - headerH, 0.04f, 0.14f, 0.36f, 0.96f);

    float white[3] = {0.96f, 0.96f, 0.98f};
    float muted[3] = {0.72f, 0.76f, 0.82f};
    float green[3] = {0.42f, 0.92f, 0.52f};
    float amber[3] = {0.98f, 0.72f, 0.16f};
    float red[3] = {0.98f, 0.34f, 0.30f};
    float cyan[3] = {0.58f, 0.82f, 1.00f};

    XPLMDrawString(white, l + pad, t - 16, const_cast<char*>("APRON DISPATCH"), nullptr, xplmFont_Proportional);

    const char* linkTxt = ctx->linkState.connected ? "LINKED" : "DISCONNECTED";
    float* linkCol = ctx->linkState.connected ? green : amber;
    const int lw = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, linkTxt, static_cast<int>(std::strlen(linkTxt))));
    XPLMDrawString(linkCol, r - pad - lw, t - 16, const_cast<char*>(linkTxt), nullptr, xplmFont_Proportional);

    const int checklistsRight = r - pad - lw - 10;
    ctx->btnChecklists = {checklistsRight - 92, t - 3, checklistsRight, t - 21};
    drawButton(ctx->btnChecklists, "CHECKLISTS");

    // Reset dynamic hitboxes
    ctx->showBtnAck = false;
    ctx->showBtnPager = false;
    ctx->showBtnMissions = false;
    ctx->showBtnSetup = false;
    ctx->showBtnAudio = false;
    ctx->showBtnSetTime = false;
    ctx->showBtnEnableWx = false;
    ctx->showBtnApplyLoad = false;
    ctx->showBtnLoadPlan = false;
    ctx->showBtnStartMission = false;
    ctx->startMissionEnabled = false;
    ctx->showBtnEndMission = false;
    ctx->showBtnEndHere = false;
    ctx->showBtnBack = false;
    ctx->showBtnScroll = false;
    ctx->missionHits.clear();

    const int btnTop = b + 34;
    const int btnBot = b + 10;
    const int hideLeft = r - pad - 54;
    int y = t - headerH - 10;

    // The weather watch also runs for a mission that was not started from here: every page shows its alerts.
    const std::vector<size_t> alertsOnShow = visibleAlerts(ctx->linkState);
    const auto drawAlert = [&](int top, bool withLine) {
        const CockpitAlert& a = ctx->linkState.alerts[currentAlert(ctx->linkState)];
        const bool isWarn = (a.level == "warning");
        drawRect(l + pad, top, r - pad, top - 20,
                 isWarn ? 0.68f : 0.72f, isWarn ? 0.12f : 0.46f, isWarn ? 0.12f : 0.06f, 0.95f);
        const std::string badge = fitText((isWarn ? "WX WARNING: " : "WX CAUTION: ") + a.title, contentW - 12);
        XPLMDrawString(white, l + pad + 6, top - 14, const_cast<char*>(badge.c_str()), nullptr, xplmFont_Proportional);
        if (withLine && !a.lines.empty()) {
            const std::string line = fitText(a.lines[0], contentW);
            XPLMDrawString(white, l + pad, top - 34, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);
        }
    };
    const auto drawAlertButtons = [&](int bx) { // returns where the next button goes
        ctx->btnAck = {bx, btnTop, bx + 102, btnBot};
        ctx->showBtnAck = true;
        drawButton(ctx->btnAck, "ACKNOWLEDGE", ButtonStyle::Accent);
        bx += 108;
        if (alertsOnShow.size() < 2) return bx;
        const auto pos = std::find(alertsOnShow.begin(), alertsOnShow.end(), currentAlert(ctx->linkState)) - alertsOnShow.begin();
        ctx->showBtnPager = true;
        ctx->btnPrev = {bx, btnTop, bx + 22, btnBot};
        drawButton(ctx->btnPrev, "<");
        char pageBuf[48];
        std::snprintf(pageBuf, sizeof(pageBuf), "%d/%zu", static_cast<int>(pos) + 1, alertsOnShow.size());
        XPLMDrawString(muted, bx + 26, btnBot + 7, pageBuf, nullptr, xplmFont_Proportional);
        ctx->btnNext = {bx + 54, btnTop, bx + 76, btnBot};
        drawButton(ctx->btnNext, ">");
        return bx + 82;
    };

    // ---- PAGE 1 (MAIN): MISSION SELECTION -----------------------------------------------------
    if (ctx->viewMode == ViewMode::Missions) {
        if (!alertsOnShow.empty()) {
            drawAlert(y + 4, true);
            y -= 42;
        }
        XPLMDrawString(cyan, l + pad, y - 6, const_cast<char*>("SELECT MISSION TO BEGIN"), nullptr, xplmFont_Proportional);
        y -= 20;

        if (ctx->linkState.protocolMismatch) {
            XPLMDrawString(amber, l + pad, y - 8, const_cast<char*>("Please update the Apron Dispatch plugin."), &contentW, xplmFont_Proportional);
            XPLMDrawString(muted, l + pad, y - 28, const_cast<char*>("Open File > Settings in Apron Dispatch to update."), &contentW, xplmFont_Proportional);
        } else if (!ctx->linkState.connected) {
            XPLMDrawString(white, l + pad, y - 8, const_cast<char*>("Apron Dispatch is not connected."), &contentW, xplmFont_Proportional);
            XPLMDrawString(muted, l + pad, y - 28, const_cast<char*>("Start Apron Dispatch on this computer to load your missions."), &contentW, xplmFont_Proportional);
        } else if (ctx->linkState.missions.empty()) {
            XPLMDrawString(muted, l + pad, y - 8, const_cast<char*>("No missions found in Apron Dispatch."), &contentW, xplmFont_Proportional);
        } else {
            const auto& list = ctx->linkState.missions;
            const int listBottom = btnTop + 10;
            const int availH = std::max(kMissionRowH, y - listBottom);
            const int visibleRows = std::max(1, availH / kMissionRowH);
            const int maxScroll = std::max(0, static_cast<int>(list.size()) - visibleRows);
            ctx->missionScroll = std::clamp(ctx->missionScroll, 0, maxScroll);

            const bool needScroll = maxScroll > 0;
            const int rowRight = needScroll ? (r - pad - 28) : (r - pad);
            const int rowTextW = std::max(80, rowRight - (l + pad) - 12);

            for (int row = 0; row < visibleRows && (ctx->missionScroll + row) < static_cast<int>(list.size()); ++row) {
                const MissionItem& m = list[static_cast<size_t>(ctx->missionScroll + row)];
                const int rowTop = y - row * kMissionRowH;
                const int rowBot = rowTop - (kMissionRowH - 2);
                const bool selected = (m.id == ctx->linkState.selectedMissionId);
                Rect rc{l + pad, rowTop, rowRight, rowBot};

                if (selected) {
                    drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.12f, 0.30f, 0.56f, 0.96f);
                    drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.52f, 0.78f, 1.0f, 0.95f);
                } else {
                    drawRect(rc.left, rc.top, rc.right, rc.bottom, 0.13f, 0.15f, 0.18f, 0.92f);
                    drawBorder(rc.left, rc.top, rc.right, rc.bottom, 0.28f, 0.30f, 0.34f, 0.85f);
                }

                const std::string text = fitText((selected ? "* " : "  ") + m.label, rowTextW);
                XPLMDrawString(selected ? white : muted, rc.left + 5, rc.bottom + 6,
                               const_cast<char*>(text.c_str()), nullptr, xplmFont_Proportional);
                ctx->missionHits.push_back({rc, m.id});
            }

            if (needScroll) {
                ctx->showBtnScroll = true;
                ctx->btnScrollUp = {r - pad - 22, y, r - pad, y - 24};
                ctx->btnScrollDown = {r - pad - 22, listBottom + 24, r - pad, listBottom};
                drawButton(ctx->btnScrollUp, "^", ButtonStyle::Neutral, ctx->missionScroll > 0);
                drawButton(ctx->btnScrollDown, "v", ButtonStyle::Neutral, ctx->missionScroll < maxScroll);
            }
        }

        int bx = l + pad;
        ctx->btnAudio = {bx, btnTop, bx + 68, btnBot};
        ctx->showBtnAudio = true;
        drawButton(ctx->btnAudio, "AUDIO");
        if (!alertsOnShow.empty()) drawAlertButtons(bx + 74);

        ctx->btnHide = {hideLeft, btnTop, r - pad, btnBot};
        drawButton(ctx->btnHide, "HIDE");
        return;
    }

    // ---- PAGE 2: PRE-FLIGHT REQUIREMENTS & START GATE -----------------------------------------
    if (ctx->viewMode == ViewMode::MissionSetup) {
        const AircraftConfig& cfg = ctx->linkState.aircraftConfig;
        const std::string routeTag = cfg.available
            ? ("PRE-FLIGHT  --  " + cfg.missionCode + " (" +
               (cfg.departureIcao.empty() ? "---" : cfg.departureIcao) + " -> " +
               (cfg.arrivalIcao.empty() ? "---" : cfg.arrivalIcao) + ")")
            : std::string("PRE-FLIGHT CHECKLIST");
        const std::string fittedHdr = fitText(routeTag, contentW);
        XPLMDrawString(cyan, l + pad, y - 6, const_cast<char*>(fittedHdr.c_str()), nullptr, xplmFont_Proportional);
        y -= 24;

        if (!cfg.available) {
            XPLMDrawString(muted, l + pad, y, const_cast<char*>("Waiting for mission briefing from Apron Dispatch..."), &contentW, xplmFont_Proportional);
            ctx->btnBack = {l + pad, btnTop, l + pad + 82, btnBot};
            ctx->showBtnBack = true;
            drawButton(ctx->btnBack, "MISSIONS");
            ctx->btnHide = {hideLeft, btnTop, r - pad, btnBot};
            drawButton(ctx->btnHide, "HIDE");
            return;
        }

        ctx->lastReadiness = currentReadiness(*ctx);
        const PreflightReadiness& rd = ctx->lastReadiness;
        const int actionBtnW = 114;
        const int rowTextW = std::max(120, contentW - actionBtnW - 8);

        // Row 1: Position & Parking Stand
        {
            const bool posOk = rd.airportOk && rd.parkingOk;
            char buf[160];
            if (!rd.airportKnown) {
                std::snprintf(buf, sizeof(buf), "[!!] Position: no departure coordinates in briefing");
            } else if (!rd.onGround) {
                std::snprintf(buf, sizeof(buf), "[!!] Position: airborne (%.0f NM from %s)",
                              rd.distanceToDepNm, cfg.departureIcao.c_str());
            } else if (!rd.airportOk) {
                if (rd.parkingRequired) {
                    std::snprintf(buf, sizeof(buf), "[!!] Position: %.0f NM from %s Stand %s",
                                  rd.distanceToDepNm, cfg.departureIcao.c_str(), cfg.departureParking.c_str());
                } else {
                    std::snprintf(buf, sizeof(buf), "[!!] Position: %.0f NM from %s",
                                  rd.distanceToDepNm, cfg.departureIcao.c_str());
                }
            } else if (rd.parkingRequired && !rd.parkingOk) {
                std::snprintf(buf, sizeof(buf), "[!!] Position: %.0f m from %s Stand %s (max 50 m)",
                              rd.distanceToParkingM, cfg.departureIcao.c_str(), cfg.departureParking.c_str());
            } else if (rd.parkingRequired) {
                std::snprintf(buf, sizeof(buf), "[OK] Position: At %s Stand %s (%.0f m)",
                              cfg.departureIcao.c_str(), cfg.departureParking.c_str(), rd.distanceToParkingM);
            } else {
                std::snprintf(buf, sizeof(buf), "[OK] Position: On ground at %s",
                              cfg.departureIcao.c_str());
            }
            const std::string line = fitText(buf, rowTextW);
            XPLMDrawString(posOk ? green : red, l + pad, y - 5, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);

            // No teleport: moving the aircraft from a plugin crashed or froze X-Plane, or put it into
            // aircraft parked at the stand. The pilot restarts there from X-Plane's Flight Configuration,
            // which also clears the stand.
            if (!posOk && rd.airportKnown && rd.onGround && !cfg.departureIcao.empty()) {
                const std::string hint = rd.parkingRequired ? "Restart at stand" : "Restart at " + cfg.departureIcao;
                const int hintW = XPLMMeasureString(xplmFont_Proportional, hint.c_str(), static_cast<int>(hint.size()));
                XPLMDrawString(red, r - pad - hintW, y - 5, const_cast<char*>(hint.c_str()), nullptr, xplmFont_Proportional);
            }
            y -= 28;
        }

        // Row 2: Sim UTC Time
        {
            char buf[140];
            if (!rd.timeKnown) {
                std::snprintf(buf, sizeof(buf), "[OK] Time: %s (no ETD in briefing)",
                              formatHhMmZ(rd.simUtcEpochSec).c_str());
            } else if (rd.timeOk) {
                std::snprintf(buf, sizeof(buf), "[OK] Time: %s  (ETD %s, %+d min)",
                              formatHhMmZ(rd.simUtcEpochSec).c_str(),
                              formatHhMmZ(rd.depUtcEpochSec).c_str(),
                              rd.deltaMin);
            } else {
                const int absMin = std::abs(rd.deltaMin);
                const char* dir = (rd.deltaMin < 0) ? "early (max 1h)" : "late (max 1h)";
                if (absMin >= 60) {
                    std::snprintf(buf, sizeof(buf), "[!!] Time: %s vs ETD %s (%dh%02dm %s)",
                                  formatHhMmZ(rd.simUtcEpochSec).c_str(),
                                  formatHhMmZ(rd.depUtcEpochSec).c_str(),
                                  absMin / 60, absMin % 60, dir);
                } else {
                    std::snprintf(buf, sizeof(buf), "[!!] Time: %s vs ETD %s (%dm %s)",
                                  formatHhMmZ(rd.simUtcEpochSec).c_str(),
                                  formatHhMmZ(rd.depUtcEpochSec).c_str(),
                                  absMin, dir);
                }
            }
            const std::string line = fitText(buf, rowTextW);
            XPLMDrawString(rd.timeOk ? green : red, l + pad, y - 5, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);

            if (rd.timeKnown) {
                ctx->btnSetTime = {r - pad - actionBtnW, y + 8, r - pad, y - 13};
                ctx->showBtnSetTime = true;
                const std::string lbl = "SET " + formatHhMmZ(cfg.departureEpochSec - kDefaultPreDepOffsetSec);
                drawButton(ctx->btnSetTime, lbl.c_str(), rd.timeOk ? ButtonStyle::Neutral : ButtonStyle::Accent);
            }
            y -= 28;
        }

        // Row 3: Live Real Weather check + [ ENABLE LIVE WX ]
        {
            const char* wxText = rd.weatherOk
                ? "[OK] Weather: X-Plane Live Real Weather active"
                : "[!!] Weather: Live Real Weather is OFF";
            const std::string line = fitText(wxText, rowTextW);
            XPLMDrawString(rd.weatherOk ? green : red, l + pad, y - 5, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);

            if (rd.weatherKnown && !rd.weatherOk) {
                ctx->btnEnableWx = {r - pad - actionBtnW, y + 8, r - pad, y - 13};
                ctx->showBtnEnableWx = true;
                drawButton(ctx->btnEnableWx, "ENABLE LIVE WX", ButtonStyle::Accent);
            }
            y -= 28;
        }

        // Row 4: Briefing Load / Fuel / CG check + [ APPLY LOAD ]
        {
            char buf[140];
            const double crew = crewKg(*ctx);
            if (cfg.hasCg && cfg.cgEnvelopePct >= 0.0) {
                std::snprintf(buf, sizeof(buf), "%s Load: %s + crew %s | Fuel: %s | CG: %.0f%%",
                              rd.loadOk ? "[OK]" : "[!!]", loadText(cfg, cfg.payloadKg).c_str(), loadText(cfg, crew).c_str(), weightText(cfg, cfg.fuelKg).c_str(), cfg.cgEnvelopePct);
            } else {
                std::snprintf(buf, sizeof(buf), "%s Load: %s + crew %s | Fuel: %s",
                              rd.loadOk ? "[OK]" : "[!!]", loadText(cfg, cfg.payloadKg).c_str(), loadText(cfg, crew).c_str(), weightText(cfg, cfg.fuelKg).c_str());
            }
            const std::string line = fitText(buf, rowTextW);
            XPLMDrawString(rd.loadOk ? green : red, l + pad, y - 5, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);

            ctx->btnApplyLoad = {r - pad - actionBtnW, y + 8, r - pad, y - 13};
            ctx->showBtnApplyLoad = true;
            drawButton(ctx->btnApplyLoad, rd.loadOk ? "RE-APPLY" : "APPLY LOAD",
                       rd.loadOk ? ButtonStyle::Neutral : ButtonStyle::Accent, rd.onGround);
            y -= 28;
        }

        // Row 5: The route in the FMS + [ LOAD FLIGHT PLAN ]. Not needed for the start.
        {
            const PlanStatus plan = planStatus(*ctx);
            const bool loaded = plan.state == PlanLoad::State::Loaded;
            const int planBtnW = 140;
            const std::string line = fitText(plan.text, contentW - planBtnW - 8);
            XPLMDrawString(loaded ? green : plan.state == PlanLoad::State::Failed ? amber : white, l + pad, y - 5,
                           const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);
            ctx->btnLoadPlan = {r - pad - planBtnW, y + 8, r - pad, y - 13};
            ctx->showBtnLoadPlan = true;
            drawButton(ctx->btnLoadPlan, loaded ? "LOAD AGAIN" : "LOAD FLIGHT PLAN",
                       loaded ? ButtonStyle::Neutral : ButtonStyle::Accent, ctx->linkState.connected);
            y -= 26;
            if (loaded) {
                const std::string form = fitText(flightPlanFormText(cfg), contentW);
                XPLMDrawString(white, l + pad, y - 1, const_cast<char*>(form.c_str()), nullptr, xplmFont_Proportional);
                y -= 20;
            }
        }

        // Status / feedback strip
        if (!alertsOnShow.empty()) {
            drawAlert(y + 8, false);
        } else if (!ctx->setupFeedback.empty()) {
            const std::string fb = fitText(ctx->setupFeedback, contentW);
            XPLMDrawString(ctx->setupFeedbackOk ? green : amber, l + pad, y - 4,
                           const_cast<char*>(fb.c_str()), nullptr, xplmFont_Proportional);
        } else if (rd.canStart()) {
            XPLMDrawString(green, l + pad, y - 4,
                           const_cast<char*>("All checks green -- click START MISSION to launch flight tracker."),
                           &contentW, xplmFont_Proportional);
        } else {
            XPLMDrawString(amber, l + pad, y - 4,
                           const_cast<char*>("All checks must be [OK] before starting the mission."),
                           &contentW, xplmFont_Proportional);
        }

        // Bottom bar: [ START MISSION ]  [ MISSIONS ]  [ AUDIO ]  [ HIDE ]
        int bx = l + pad;
        ctx->btnStartMission = {bx, btnTop, bx + 132, btnBot};
        ctx->showBtnStartMission = true;
        ctx->startMissionEnabled = ctx->linkState.connected && rd.canStart();
        drawButton(ctx->btnStartMission, "START MISSION", ButtonStyle::Positive, ctx->startMissionEnabled);
        bx += 138;

        ctx->btnBack = {bx, btnTop, bx + 78, btnBot};
        ctx->showBtnBack = true;
        drawButton(ctx->btnBack, "MISSIONS");
        bx += 84;

        if (!alertsOnShow.empty()) {
            drawAlertButtons(bx);
        } else if (bx + 66 < hideLeft) {
            ctx->btnAudio = {bx, btnTop, bx + 64, btnBot};
            ctx->showBtnAudio = true;
            drawButton(ctx->btnAudio, "AUDIO");
        }

        ctx->btnHide = {hideLeft, btnTop, r - pad, btnBot};
        drawButton(ctx->btnHide, "HIDE");
        return;
    }

    // ---- VIEW 3: AUDIO VOLUME SLIDER & VOICE SELECTOR -----------------------------------------
    if (ctx->viewMode == ViewMode::AudioSettings) {
        XPLMDrawString(cyan, l + pad, y - 6, const_cast<char*>("ALERT VOLUME & VOICE SETTINGS"), nullptr, xplmFont_Proportional);
        y -= 24;

        // Row 1: Alert Volume slider (draggable!) + percentage + [ TEST CHIME ]
        const int pct = static_cast<int>(std::lround(ctx->alertVolume * 100.0f));
        char volLabel[48];
        std::snprintf(volLabel, sizeof(volLabel), "Alert Volume: %d%%", pct);
        XPLMDrawString(white, l + pad, y, volLabel, nullptr, xplmFont_Proportional);
        y -= 22;

        const int testBtnW = 92;
        const int trackLeft = l + pad;
        const int trackRight = std::max(trackLeft + 100, r - pad - testBtnW - 10);
        const int trackMidY = y + 3;
        ctx->sliderVolumeTrack = {trackLeft, trackMidY + 10, trackRight, trackMidY - 10};

        // Slider groove
        drawRect(trackLeft, trackMidY + 4, trackRight, trackMidY - 4, 0.16f, 0.18f, 0.22f, 0.95f);
        drawBorder(trackLeft, trackMidY + 4, trackRight, trackMidY - 4, 0.42f, 0.46f, 0.52f, 0.90f);
        // Filled level
        const int fillX = trackLeft + static_cast<int>(std::lround(ctx->alertVolume * (trackRight - trackLeft)));
        if (fillX > trackLeft) {
            drawRect(trackLeft, trackMidY + 4, fillX, trackMidY - 4, 0.16f, 0.50f, 0.84f, 0.96f);
        }
        // Thumb knob
        drawRect(fillX - 5, trackMidY + 9, fillX + 5, trackMidY - 9, 0.94f, 0.96f, 1.00f, 0.98f);
        drawBorder(fillX - 5, trackMidY + 9, fillX + 5, trackMidY - 9, 0.12f, 0.28f, 0.52f, 1.0f);

        ctx->btnTestChime = {r - pad - testBtnW, trackMidY + 11, r - pad, trackMidY - 11};
        drawButton(ctx->btnTestChime, "TEST CHIME", ButtonStyle::Accent);
        y -= 28;

        // Row 2: Sound & Speech toggle buttons
        const int halfW = std::max(120, (contentW - 8) / 2);
        ctx->btnToggleSound = {l + pad, y + 8, l + pad + halfW, y - 14};
        ctx->btnToggleSpeech = {l + pad + halfW + 8, y + 8, r - pad, y - 14};
        drawButton(ctx->btnToggleSound, ctx->soundEnabled ? "[X] CHIME SOUND: ON" : "[ ] CHIME SOUND: OFF",
                   ctx->soundEnabled ? ButtonStyle::Positive : ButtonStyle::Neutral);
        drawButton(ctx->btnToggleSpeech, ctx->speechEnabled ? "[X] VOICE READOUT: ON" : "[ ] VOICE READOUT: OFF",
                   ctx->speechEnabled ? ButtonStyle::Positive : ButtonStyle::Neutral);
        y -= 32;

        // Row 3: Voice selector (< Voice Name >) + [ TEST VOICE ]
        const size_t vCount = ctx->voice ? ctx->voice->voices().size() : 1;
        const size_t vIdx = ctx->voice ? ctx->voice->selectedIndex() : 0;
        const std::string vName = ctx->voice ? ctx->voice->selectedName() : std::string("X-Plane default");
        char vHeader[80];
        std::snprintf(vHeader, sizeof(vHeader), "Voice (%zu of %zu):", vIdx + 1, std::max<size_t>(1, vCount));
        XPLMDrawString(white, l + pad, y, vHeader, nullptr, xplmFont_Proportional);
        y -= 24;

        const int navW = 26;
        const int boxLeft = l + pad + navW + 4;
        const int boxRight = std::max(boxLeft + 80, r - pad - testBtnW - navW - 14);
        ctx->btnVoicePrev = {l + pad, y + 11, l + pad + navW, y - 11};
        ctx->btnVoiceNext = {boxRight + 4, y + 11, boxRight + 4 + navW, y - 11};
        ctx->btnTestVoice = {r - pad - testBtnW, y + 11, r - pad, y - 11};

        drawButton(ctx->btnVoicePrev, "<", ButtonStyle::Neutral, vCount > 1);
        drawRect(boxLeft, y + 11, boxRight, y - 11, 0.13f, 0.15f, 0.19f, 0.94f);
        drawBorder(boxLeft, y + 11, boxRight, y - 11, 0.42f, 0.46f, 0.54f, 0.90f);
        const std::string fittedVoice = fitText(vName, std::max(40, boxRight - boxLeft - 10));
        XPLMDrawString(cyan, boxLeft + 6, y - 4, const_cast<char*>(fittedVoice.c_str()), nullptr, xplmFont_Proportional);
        drawButton(ctx->btnVoiceNext, ">", ButtonStyle::Neutral, vCount > 1);
        drawButton(ctx->btnTestVoice, "TEST VOICE", ButtonStyle::Accent);

        // Bottom bar: [ BACK ]  [ HIDE ]
        ctx->btnBack = {l + pad, btnTop, l + pad + 72, btnBot};
        ctx->showBtnBack = true;
        drawButton(ctx->btnBack, "BACK");

        ctx->btnHide = {hideLeft, btnTop, r - pad, btnBot};
        drawButton(ctx->btnHide, "HIDE");
        return;
    }

    // ---- PAGE 3: ACTIVE MISSION TIMELINE (EXCLUSIVE PAGE ONCE STARTED) ------------------------
    const AircraftConfig& cfg = ctx->linkState.aircraftConfig;
    const MissionTimeline& tl = ctx->timeline;
    const bool done = tl.completed || ctx->linkState.isSelectedMissionCompleted();

    // Top mission banner with live mission timer (T+HH:MM:SS)
    {
        const double elapsed = done
            ? std::max(0.0, tl.endElapsedSec - tl.startElapsedSec)
            : (tl.active ? std::max(0.0, XPLMGetElapsedTime() - tl.startElapsedSec) : 0.0);
        const std::string timerTxt = formatMissionTimer(elapsed);
        const int tw = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, timerTxt.c_str(), static_cast<int>(timerTxt.size())));

        drawRect(l + pad, y, r - pad, y - 22,
                 done ? 0.08f : 0.11f, done ? 0.34f : 0.16f, done ? 0.15f : 0.24f, 0.94f);
        drawBorder(l + pad, y, r - pad, y - 22,
                   done ? 0.36f : 0.34f, done ? 0.84f : 0.56f, done ? 0.46f : 0.82f, 0.85f);

        const std::string leftHdr = fitText(
            (done ? "[COMPLETED] " : "[IN MISSION] ") + cfg.missionCode + "   " +
            (cfg.departureIcao.empty() ? "---" : cfg.departureIcao) + " -> " +
            (cfg.arrivalIcao.empty() ? "---" : cfg.arrivalIcao),
            std::max(100, contentW - tw - 18));
        XPLMDrawString(done ? green : white, l + pad + 6, y - 15, const_cast<char*>(leftHdr.c_str()), nullptr, xplmFont_Proportional);
        XPLMDrawString(done ? green : cyan, r - pad - 6 - tw, y - 15, const_cast<char*>(timerTxt.c_str()), nullptr, xplmFont_Proportional);
        y -= 28;
    }

    // Planned T/O (ETD) & Started UTC & Route Distance strip
    {
        auto fmtShort = [](int64_t ep) -> std::string {
            if (ep <= 0) return "--:--Z";
            return formatHhMmZ(ep);
        };
        char metaBuf[180];
        if (done) {
            std::snprintf(metaBuf, sizeof(metaBuf), "Started %s   |   Planned T/O %s   |   Arrived %s",
                          fmtShort(tl.startedUtcSec).c_str(),
                          fmtShort(tl.plannedTakeoffUtcSec).c_str(),
                          fmtShort(tl.completedUtcSec).c_str());
        } else if (tl.distToDestNm > 0.5) {
            std::snprintf(metaBuf, sizeof(metaBuf), "Started %s   |   Planned T/O %s   |   %.0f NM to %s",
                          fmtShort(tl.startedUtcSec).c_str(),
                          fmtShort(tl.plannedTakeoffUtcSec).c_str(),
                          tl.distToDestNm,
                          cfg.arrivalIcao.empty() ? "DEST" : cfg.arrivalIcao.c_str());
        } else {
            std::snprintf(metaBuf, sizeof(metaBuf), "Started %s   |   Planned T/O %s   |   At %s",
                          fmtShort(tl.startedUtcSec).c_str(),
                          fmtShort(tl.plannedTakeoffUtcSec).c_str(),
                          cfg.arrivalIcao.empty() ? "DEST" : cfg.arrivalIcao.c_str());
        }
        const std::string fittedMeta = fitText(metaBuf, contentW);
        XPLMDrawString(muted, l + pad, y - 7, const_cast<char*>(fittedMeta.c_str()), nullptr, xplmFont_Proportional);
        y -= 20;
    }

    // ---- STRAIGHT HORIZONTAL TIMELINE (DEP -> ARR) WITH 7 MILESTONE MARKS ---------------------
    {
        const int boxTop = y;
        const int boxBot = y - 82;
        drawRect(l + pad, boxTop, r - pad, boxBot, 0.11f, 0.12f, 0.15f, 0.92f);
        drawBorder(l + pad, boxTop, r - pad, boxBot, 0.28f, 0.32f, 0.38f, 0.85f);

        const std::string depTag = cfg.departureIcao +
            (cfg.departureParking.empty() ? "" : (" (" + cfg.departureParking + ")"));
        const std::string arrTag = cfg.arrivalIcao +
            (cfg.arrivalParking.empty() ? "" : (" (" + cfg.arrivalParking + ")"));
        const std::string depFit = fitText(depTag, contentW / 2 - 12);
        const std::string arrFit = fitText(arrTag, contentW / 2 - 12);
        const int arrW = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, arrFit.c_str(), static_cast<int>(arrFit.size())));
        XPLMDrawString(green, l + pad + 8, boxTop - 14, const_cast<char*>(depFit.c_str()), nullptr, xplmFont_Proportional);
        XPLMDrawString(cyan, r - pad - 8 - arrW, boxTop - 14, const_cast<char*>(arrFit.c_str()), nullptr, xplmFont_Proportional);

        const int railL = l + pad + 26;
        const int railR = r - pad - 26;
        const int railW = std::max(80, railR - railL);
        const int railY = boxTop - 46;

        // Straight base line + completed green fill
        drawRect(railL, railY + 2, railR, railY - 2, 0.30f, 0.33f, 0.39f, 0.95f);
        const double prog = done ? 1.0 : std::clamp(tl.progress01, 0.0, 1.0);
        const int progX = railL + static_cast<int>(std::lround(prog * railW));
        if (progX > railL) {
            drawRect(railL, railY + 2, progX, railY - 2, 0.26f, 0.84f, 0.42f, 0.98f);
        }

        struct MarkInfo {
            const char* label;
            int64_t actualSec;
            int64_t plannedSec;
        };
        const MarkInfo marks[7] = {
            {"START", tl.startedUtcSec,   0},
            {"T/O",   tl.takeoffUtcSec,   tl.plannedTakeoffUtcSec},
            {"CRZ",   tl.cruiseUtcSec,    0},
            {"DES",   tl.descentUtcSec,   0},
            {"LDG",   tl.landingUtcSec,   0},
            {"PARK",  tl.parkingUtcSec,   0},
            {"END",   tl.completedUtcSec, 0}
        };

        auto fmtHm = [](int64_t ep) -> std::string {
            if (ep <= 0) return "--:--";
            std::string s = formatHhMmZ(ep);
            if (!s.empty() && s.back() == 'Z') s.pop_back();
            return s;
        };

        for (int i = 0; i < 7; ++i) {
            const int mx = railL + static_cast<int>(std::lround((static_cast<double>(i) / 6.0) * railW));
            const bool reached = (marks[i].actualSec > 0) || (done && i == 6);

            if (reached) {
                drawRect(mx - 4, railY + 5, mx + 4, railY - 5, 0.30f, 0.88f, 0.46f, 1.0f);
                drawBorder(mx - 4, railY + 5, mx + 4, railY - 5, 0.85f, 1.0f, 0.88f, 0.95f);
            } else {
                drawRect(mx - 3, railY + 4, mx + 3, railY - 4, 0.22f, 0.24f, 0.29f, 0.96f);
                drawBorder(mx - 3, railY + 4, mx + 3, railY - 4, 0.50f, 0.54f, 0.60f, 0.90f);
            }

            const int lblW = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, marks[i].label, static_cast<int>(std::strlen(marks[i].label))));
            XPLMDrawString(reached ? green : muted, mx - lblW / 2, railY + 12,
                           const_cast<char*>(marks[i].label), nullptr, xplmFont_Proportional);

            std::string timeStr;
            float* timeCol = muted;
            if (marks[i].actualSec > 0) {
                timeStr = fmtHm(marks[i].actualSec);
                timeCol = white;
            } else if (marks[i].plannedSec > 0) {
                timeStr = "E" + fmtHm(marks[i].plannedSec);
                timeCol = amber;
            } else {
                timeStr = "--:--";
                timeCol = muted;
            }
            const int tw = static_cast<int>(XPLMMeasureString(xplmFont_Proportional, timeStr.c_str(), static_cast<int>(timeStr.size())));
            XPLMDrawString(timeCol, mx - tw / 2, railY - 19,
                           const_cast<char*>(timeStr.c_str()), nullptr, xplmFont_Proportional);
        }

        if (!done) {
            XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
            glColor4f(0.45f, 0.86f, 1.0f, 1.0f);
            glBegin(GL_POLYGON);
            glVertex2i(progX, railY + 7);
            glVertex2i(progX + 6, railY);
            glVertex2i(progX, railY - 7);
            glVertex2i(progX - 6, railY);
            glEnd();
        }

        y = boxBot - 10;
    }

    // ---- LOWER CONTEXT PANEL: COMPLETED / WEATHER ALERT / ARRIVAL CHECKLIST / ENROUTE ---------
    int bx = l + pad;
    if (done) {
        drawRect(l + pad, y, r - pad, y - 22, 0.10f, 0.46f, 0.20f, 0.96f);
        XPLMDrawString(white, l + pad + 8, y - 15, const_cast<char*>("MISSION COMPLETED"), nullptr, xplmFont_Proportional);
        const std::string doneMsg = !tl.completedSummary.empty()
            ? tl.completedSummary
            : (!ctx->linkState.completedMessage.empty()
                   ? ctx->linkState.completedMessage
                   : std::string("Flight logged in Apron Dispatch. Click END MISSION when ready."));
        const std::string fittedDone = fitText(doneMsg, contentW);
        XPLMDrawString(green, l + pad, y - 36, const_cast<char*>(fittedDone.c_str()), nullptr, xplmFont_Proportional);

        ctx->btnEndMission = {bx, btnTop, bx + 132, btnBot};
        ctx->showBtnEndMission = true;
        drawButton(ctx->btnEndMission, "END MISSION", ButtonStyle::Positive);
        bx += 138;
    } else if (tl.awaitingAppCompletion) {
        drawRect(l + pad, y, r - pad, y - 22, 0.14f, 0.36f, 0.56f, 0.96f);
        XPLMDrawString(white, l + pad + 8, y - 15, const_cast<char*>("ARRIVED"), nullptr, xplmFont_Proportional);
        const std::string waitMsg = fitText("Arrived -- waiting for Apron Dispatch to log the flight...", contentW);
        XPLMDrawString(white, l + pad, y - 36, const_cast<char*>(waitMsg.c_str()), nullptr, xplmFont_Proportional);

        ctx->btnEndMission = {bx, btnTop, bx + 152, btnBot};
        ctx->showBtnEndMission = true;
        drawButton(ctx->btnEndMission, "COMPLETE MISSION", ButtonStyle::Positive);
        bx += 158;
    } else if (!alertsOnShow.empty()) {
        drawAlert(y, true);
        bx = drawAlertButtons(bx);
    } else if (tl.landingUtcSec > 0) {
        const ArrivalReadiness arr = currentArrivalReadiness(*ctx);
        char line1[160];
        if (arr.parkingRequired && arr.parkingOk) {
            std::snprintf(line1, sizeof(line1), "[OK] Arrival Stand: At %s Stand %s (%.0f m)",
                          cfg.arrivalIcao.c_str(), cfg.arrivalParking.c_str(), arr.distanceToParkingM);
        } else if (arr.parkingRequired && arr.airportOk) {
            // Any stand completes the mission: the briefed one may be taken, or ATC may give another.
            std::snprintf(line1, sizeof(line1), "[OK] Arrival: %s, any stand (planned %s)",
                          cfg.arrivalIcao.c_str(), cfg.arrivalParking.c_str());
        } else {
            std::snprintf(line1, sizeof(line1), "%s Arrival: %s",
                          arr.airportOk ? "[OK]" : "[!!]",
                          cfg.arrivalIcao.empty() ? "Destination" : cfg.arrivalIcao.c_str());
        }
        const std::string fit1 = fitText(line1, contentW);
        XPLMDrawString(arr.airportOk ? green : amber, l + pad, y - 10,
                       const_cast<char*>(fit1.c_str()), nullptr, xplmFont_Proportional);

        char line2[160];
        std::snprintf(line2, sizeof(line2), "%s Engines: %s   |   %s Park Brake: %s",
                      arr.enginesOff ? "[OK]" : "[!!]", arr.enginesOff ? "OFF" : "RUNNING",
                      arr.parkingBrakeSet ? "[OK]" : "[!!]", arr.parkingBrakeSet ? "SET" : "OFF");
        XPLMDrawString((arr.enginesOff && arr.parkingBrakeSet) ? green : white, l + pad, y - 28,
                       line2, &contentW, xplmFont_Proportional);
        if (arr.stopped && arr.enginesOff && arr.parkingBrakeSet && !arr.airportOk) {
            const std::string note = fitText("Diverted? END HERE logs the flight at this airport.", contentW);
            XPLMDrawString(muted, l + pad, y - 46, const_cast<char*>(note.c_str()), nullptr, xplmFont_Proportional);
            ctx->btnEndHere = {bx, btnTop, bx + 92, btnBot};
            ctx->showBtnEndHere = true;
            drawButton(ctx->btnEndHere, "END HERE", ButtonStyle::Accent, ctx->linkState.connected);
            bx += 98;
        }
    } else {
        const double altFt = ctx->drElevMeters ? (XPLMGetDatad(ctx->drElevMeters) * 3.280839895) : 0.0;
        const double gsKts = ctx->drGroundSpeed ? std::max(0.0, static_cast<double>(XPLMGetDataf(ctx->drGroundSpeed)) * 1.943844492) : 0.0;
        const char* phaseName = "TAXI / PRE-TAKEOFF";
        if (tl.stage == TimelineStage::Takeoff) phaseName = "CLIMB / TAKEOFF";
        else if (tl.stage == TimelineStage::Cruise) phaseName = "CRUISE";
        else if (tl.stage == TimelineStage::Descent) phaseName = "DESCENT / APPROACH";

        char liveBuf[160];
        std::snprintf(liveBuf, sizeof(liveBuf), "Phase: %s   |   Alt %.0f ft   |   GS %.0f kt",
                      phaseName, altFt, gsKts);
        XPLMDrawString(white, l + pad, y - 10, liveBuf, &contentW, xplmFont_Proportional);

        // From Apron Dispatch: the next point and the fuel against the plan
        int lineY = y - 28;
        bool planLoaded = false;
        if (tl.stage == TimelineStage::PreTakeoff) { // in the air it would start the route again
            const PlanStatus plan = planStatus(*ctx);
            const bool loaded = planLoaded = plan.state == PlanLoad::State::Loaded;
            const std::string planLine = fitText(plan.text, contentW);
            XPLMDrawString(loaded ? green : plan.state == PlanLoad::State::Failed ? amber : white, l + pad, lineY,
                           const_cast<char*>(planLine.c_str()), nullptr, xplmFont_Proportional);
            lineY -= 18;
            ctx->btnLoadPlan = {bx, btnTop, bx + 140, btnBot};
            ctx->showBtnLoadPlan = true;
            drawButton(ctx->btnLoadPlan, loaded ? "LOAD AGAIN" : "LOAD FLIGHT PLAN",
                       loaded ? ButtonStyle::Neutral : ButtonStyle::Accent, ctx->linkState.connected);
            bx += 146;
        }
        if (ctx->linkState.connected && ctx->linkState.flightInfoMissionId == cfg.missionId) {
            for (const std::string& text : ctx->linkState.flightInfo) {
                if (lineY < btnTop + 8) break;
                const std::string line = fitText(text, contentW);
                float* colour = text.rfind("CHECK:", 0) == 0 ? amber : cyan; // not as planned, before the takeoff
                XPLMDrawString(colour, l + pad, lineY, const_cast<char*>(line.c_str()), nullptr, xplmFont_Proportional);
                lineY -= 18;
            }
        }
        if (planLoaded && lineY >= btnTop + 8) {
            const std::string form = fitText(flightPlanFormText(cfg), contentW);
            XPLMDrawString(white, l + pad, lineY, const_cast<char*>(form.c_str()), nullptr, xplmFont_Proportional);
            lineY -= 18;
        }
        if (lineY >= btnTop + 8) {
            const std::string wxLine = fitText(watchStatusMessage(ctx->linkState.watchStatus), contentW);
            XPLMDrawString(muted, l + pad, lineY, const_cast<char*>(wxLine.c_str()), nullptr, xplmFont_Proportional);
        }
    }

    if (bx + 66 < hideLeft) {
        ctx->btnAudio = {bx, btnTop, bx + 64, btnBot};
        ctx->showBtnAudio = true;
        drawButton(ctx->btnAudio, "AUDIO");
    }

    ctx->btnHide = {hideLeft, btnTop, r - pad, btnBot};
    drawButton(ctx->btnHide, "HIDE");
}

void syncMenuChecks(PluginContext& ctx);

int onMouseClick(XPLMWindowID, int x, int y, XPLMMouseStatus status, void* inRefcon) {
    auto* ctx = static_cast<PluginContext*>(inRefcon);
    if (!ctx) return 1;

    if (status == xplm_MouseDown && ctx->btnChecklists.contains(x, y)) {
        if (ctx->checklists) ctx->checklists->toggle();
        return 1;
    }

    // Support smooth click & drag on the Alert Volume slider
    if (ctx->viewMode == ViewMode::AudioSettings) {
        auto updateVolumeFromX = [&](int mx) {
            const int w = std::max(1, ctx->sliderVolumeTrack.right - ctx->sliderVolumeTrack.left);
            const float f = static_cast<float>(mx - ctx->sliderVolumeTrack.left) / static_cast<float>(w);
            ctx->alertVolume = std::clamp(f, 0.0f, 1.0f);
        };
        if (status == xplm_MouseDrag && ctx->draggingVolume) {
            updateVolumeFromX(x);
            return 1;
        }
        if (status == xplm_MouseUp && ctx->draggingVolume) {
            updateVolumeFromX(x);
            ctx->draggingVolume = false;
            saveSettings(*ctx);
            return 1;
        }
        if (status == xplm_MouseDown && ctx->sliderVolumeTrack.contains(x, y)) {
            ctx->draggingVolume = true;
            updateVolumeFromX(x);
            return 1;
        }
    } else if (status == xplm_MouseUp) {
        ctx->draggingVolume = false;
    }

    if (status != xplm_MouseDown) return 1;

    if (ctx->btnHide.contains(x, y)) {
        showWindow(*ctx, false);
        return 1;
    }

    if (ctx->viewMode == ViewMode::AudioSettings) {
        if (ctx->btnToggleSound.contains(x, y)) {
            ctx->soundEnabled = !ctx->soundEnabled;
            syncMenuChecks(*ctx);
            saveSettings(*ctx);
            return 1;
        }
        if (ctx->btnToggleSpeech.contains(x, y)) {
            ctx->speechEnabled = !ctx->speechEnabled;
            syncMenuChecks(*ctx);
            saveSettings(*ctx);
            return 1;
        }
        if (ctx->btnTestChime.contains(x, y)) {
            if (ctx->chime) ctx->chime->play(1, ctx->alertVolume);
            return 1;
        }
        if (ctx->voice && !ctx->voice->voices().empty()) {
            const size_t n = ctx->voice->voices().size();
            if (ctx->btnVoicePrev.contains(x, y) && n > 1) {
                const size_t cur = ctx->voice->selectedIndex();
                ctx->voice->selectIndex(cur == 0 ? n - 1 : cur - 1);
                saveSettings(*ctx);
                return 1;
            }
            if (ctx->btnVoiceNext.contains(x, y) && n > 1) {
                ctx->voice->selectIndex((ctx->voice->selectedIndex() + 1) % n);
                saveSettings(*ctx);
                return 1;
            }
        }
        if (ctx->btnTestVoice.contains(x, y)) {
            if (ctx->voice) ctx->voice->speak("Weather caution. Thunderstorms ahead, in 20 minutes.", ctx->alertVolume);
            return 1;
        }
        if (ctx->showBtnBack && ctx->btnBack.contains(x, y)) {
            ctx->viewMode = ctx->timeline.active ? ViewMode::ActiveMission : ctx->returnViewMode;
            return 1;
        }
        return 1;
    }

    if (ctx->showBtnAck && ctx->btnAck.contains(x, y)) {
        acknowledgeCurrent(*ctx);
        return 1;
    }
    if (ctx->showBtnPager && (ctx->btnPrev.contains(x, y) || ctx->btnNext.contains(x, y))) {
        stepAlert(ctx->linkState, ctx->btnNext.contains(x, y) ? 1 : -1);
        return 1;
    }

    if (ctx->viewMode == ViewMode::Missions) {
        for (const MissionRowHit& hit : ctx->missionHits) {
            if (hit.rect.contains(x, y)) {
                logLine("Mission chosen");
                ctx->linkState.selectedMissionId = hit.id;
                ctx->setupFeedback.clear();
                if (ctx->tcp && ctx->tcp->isConnected()) {
                    ctx->tcp->sendLine(encodeSelectMission(hit.id));
                }
                ctx->viewMode = ViewMode::MissionSetup;
                return 1;
            }
        }
        if (ctx->showBtnScroll) {
            if (ctx->btnScrollUp.contains(x, y) && ctx->missionScroll > 0) {
                --ctx->missionScroll;
                return 1;
            }
            if (ctx->btnScrollDown.contains(x, y)) {
                ++ctx->missionScroll;
                return 1;
            }
        }
        if (ctx->showBtnAudio && ctx->btnAudio.contains(x, y)) {
            ctx->returnViewMode = ViewMode::Missions;
            ctx->viewMode = ViewMode::AudioSettings;
            return 1;
        }
        return 1;
    }

    if (ctx->showBtnLoadPlan && ctx->btnLoadPlan.contains(x, y)) {
        runSetupAction(*ctx, "LOAD FLIGHT PLAN", askForFlightPlan);
        if (!ctx->plan.message.empty()) logLine("LOAD FLIGHT PLAN: " + ctx->plan.message);
        return 1;
    }

    if (ctx->viewMode == ViewMode::MissionSetup) {
        if (ctx->showBtnSetTime && ctx->btnSetTime.contains(x, y)) {
            runSetupAction(*ctx, "SET TIME", setSimTimeToBriefing);
            return 1;
        }
        if (ctx->showBtnEnableWx && ctx->btnEnableWx.contains(x, y)) {
            runSetupAction(*ctx, "ENABLE LIVE WX", enableLiveWeather);
            return 1;
        }
        if (ctx->showBtnApplyLoad && ctx->btnApplyLoad.contains(x, y)) {
            runSetupAction(*ctx, "APPLY LOAD", applyBriefingToAircraft);
            return 1;
        }
        if (ctx->showBtnStartMission && ctx->startMissionEnabled && ctx->btnStartMission.contains(x, y)) {
            startSelectedMission(*ctx);
            return 1;
        }
        if (ctx->showBtnBack && ctx->btnBack.contains(x, y)) {
            ctx->viewMode = ViewMode::Missions;
            return 1;
        }
        if (ctx->showBtnAudio && ctx->btnAudio.contains(x, y)) {
            ctx->returnViewMode = ViewMode::MissionSetup;
            ctx->viewMode = ViewMode::AudioSettings;
            return 1;
        }
        return 1;
    }

    // Active Mission Timeline view buttons
    if (ctx->showBtnEndHere && ctx->btnEndHere.contains(x, y)) {
        logLine("END HERE pressed");
        // The timeline stays: the program answers with the completed mission, or says there what is missing
        if (ctx->tcp && ctx->tcp->isConnected()) ctx->tcp->sendLine(encodeCompleteMission(ctx->timeline.missionId));
        return 1;
    }
    if (ctx->showBtnEndMission && ctx->btnEndMission.contains(x, y)) {
        endActiveMission(*ctx);
        return 1;
    }
    if (ctx->showBtnAudio && ctx->btnAudio.contains(x, y)) {
        ctx->returnViewMode = ViewMode::ActiveMission;
        ctx->viewMode = ViewMode::AudioSettings;
        return 1;
    }
    return 1;
}

int onRightClick(XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 1; }
XPLMCursorStatus onCursor(XPLMWindowID, int, int, void*) { return xplm_CursorDefault; }

int onMouseWheel(XPLMWindowID, int, int, int, int clicks, void* inRefcon) {
    auto* ctx = static_cast<PluginContext*>(inRefcon);
    if (!ctx || ctx->viewMode != ViewMode::Missions) return 0;
    ctx->missionScroll = std::max(0, ctx->missionScroll - clicks);
    return 1;
}

void onKey(XPLMWindowID, char, XPLMKeyFlags, char, void*, int) { /* Never grabs keyboard focus */ }

// ---- Flight loop (~5 Hz on X-Plane's main thread) ---------------------------------------------

float onFlightLoop(float, float, int, void* inRefcon) {
    auto* ctx = static_cast<PluginContext*>(inRefcon);
    if (!ctx || !ctx->tcp) return 0.2f;

    const double simSec = XPLMGetElapsedTime();
    const int64_t wallSec = static_cast<int64_t>(std::time(nullptr));

    const float aglMeters = ctx->drAglMeters ? XPLMGetDataf(ctx->drAglMeters) : 1000.0f;
    const bool lowAgl = aglMeters < kQuietAglMeters;

    if (ctx->prevLowAgl && !lowAgl) {
        const ApplyResult released = releaseHeldAlerts(ctx->linkState);
        handleAlertTriggers(*ctx, released);
    }
    ctx->prevLowAgl = lowAgl;

    const TcpClient::PollResult poll = ctx->tcp->poll(simSec);
    if (poll.justConnected) {
        ctx->linkState.connected = true;
        ctx->linkState.disconnectedSinceSec = 0;
        logLine("Connected to the program");
        ctx->tcp->sendLine(encodeHello(APRON_PLUGIN_VERSION, "12"));
    }
    if (poll.justDisconnected) {
        ctx->linkState.connected = false;
        ctx->linkState.disconnectedSinceSec = wallSec;
        logLine("Connection to the program lost");
    }

    const bool poppedOut = ctx->window && XPLMWindowIsPoppedOut(ctx->window) != 0;
    if (poppedOut != ctx->windowPoppedOut) logLine(poppedOut ? "Window popped out" : "Window back in X-Plane");
    ctx->windowPoppedOut = poppedOut;

    for (const std::string& line : poll.lines) {
        const ApplyResult r = applyServerMessage(ctx->linkState, line, wallSec, lowAgl);
        handleAlertTriggers(*ctx, r);
        if (r.checklistsChanged && ctx->checklists) ctx->checklists->listsChanged();
    }
    if (ctx->checklists && ctx->linkState.aircraftConfig.available &&
        ctx->checklistsMissionId != ctx->linkState.aircraftConfig.missionId) {
        ctx->checklistsMissionId = ctx->linkState.aircraftConfig.missionId;
        ctx->checklists->missionChanged();
    }

    // Update active mission timeline milestones & completion detection at 5 Hz
    const bool replay = ctx->drReplay && XPLMGetDatai(ctx->drReplay) != 0; // a flight of before is shown again
    if (ctx->timeline.active && ctx->linkState.aircraftConfig.available && !replay) {
        const double lat = ctx->drLat ? XPLMGetDatad(ctx->drLat) : 0.0;
        const double lon = ctx->drLon ? XPLMGetDatad(ctx->drLon) : 0.0;
        const double altFt = ctx->drElevMeters ? (XPLMGetDatad(ctx->drElevMeters) * 3.280839895) : 0.0;
        const double aglFt = static_cast<double>(aglMeters) * 3.280839895;
        const double vsFpm = ctx->drVsFpm ? static_cast<double>(XPLMGetDataf(ctx->drVsFpm)) : 0.0;
        const double gsKts = ctx->drGroundSpeed
            ? std::max(0.0, static_cast<double>(XPLMGetDataf(ctx->drGroundSpeed)) * 1.943844492)
            : 0.0;
        const bool brakeSet = ctx->drParkingBrake ? (XPLMGetDataf(ctx->drParkingBrake) > 0.25f) : false;
        const bool wasAwaiting = ctx->timeline.awaitingAppCompletion;
        updateMissionTimeline(ctx->timeline, ctx->linkState.aircraftConfig,
                              currentSimUtcSec(*ctx),
                              isAircraftOnGround(*ctx), lat, lon,
                              altFt, aglFt, vsFpm, gsKts,
                              isAnyEngineRunning(*ctx), brakeSet);
        if (!wasAwaiting && ctx->timeline.awaitingAppCompletion) {
            ctx->viewMode = ViewMode::ActiveMission;
            showWindow(*ctx, true);
        }
    }
    return 0.2f;
}

// ---- Menu & Commands --------------------------------------------------------------------------

enum MenuAction : intptr_t {
    kMenuShow = 1,
    kMenuAbortMission = 2,
    kMenuAudio = 4,
    kMenuAck = 5,
    kMenuSound = 6,
    kMenuSpeech = 7,
    kMenuTest = 8,
    kMenuChecklists = 9
};

void syncMenuChecks(PluginContext& ctx) {
    if (!ctx.menu) return;
    XPLMCheckMenuItem(ctx.menu, ctx.menuItemSound, ctx.soundEnabled ? xplm_Menu_Checked : xplm_Menu_Unchecked);
    XPLMCheckMenuItem(ctx.menu, ctx.menuItemSpeech, ctx.speechEnabled ? xplm_Menu_Checked : xplm_Menu_Unchecked);
}

void onMenuAction(void* inMenuRef, void* inItemRef) {
    auto* ctx = static_cast<PluginContext*>(inMenuRef);
    if (!ctx) return;
    const auto action = reinterpret_cast<intptr_t>(inItemRef);
    switch (action) {
        case kMenuShow:
            showWindow(*ctx, ctx->window ? !XPLMGetWindowIsVisible(ctx->window) : true);
            break;
        case kMenuAbortMission:
            if (ctx->timeline.active) endActiveMission(*ctx, true);
            else ctx->viewMode = ViewMode::Missions;
            showWindow(*ctx, true);
            break;
        case kMenuAudio:
            if (ctx->viewMode != ViewMode::AudioSettings) ctx->returnViewMode = ctx->viewMode;
            ctx->viewMode = ViewMode::AudioSettings;
            showWindow(*ctx, true);
            break;
        case kMenuAck:
            acknowledgeCurrent(*ctx);
            break;
        case kMenuSound:
            ctx->soundEnabled = !ctx->soundEnabled;
            syncMenuChecks(*ctx);
            saveSettings(*ctx);
            break;
        case kMenuSpeech:
            ctx->speechEnabled = !ctx->speechEnabled;
            syncMenuChecks(*ctx);
            saveSettings(*ctx);
            break;
        case kMenuChecklists:
            if (ctx->checklists) ctx->checklists->toggle();
            break;
        case kMenuTest:
            logLine("Test alert");
            triggerTestAlert(*ctx);
            break;
        default:
            break;
    }
}

int onCommandToggle(XPLMCommandRef, XPLMCommandPhase phase, void* refcon) {
    auto* ctx = static_cast<PluginContext*>(refcon);
    if (ctx && ctx->window && phase == xplm_CommandBegin) {
        showWindow(*ctx, !XPLMGetWindowIsVisible(ctx->window));
    }
    return 0;
}

int onCommandAck(XPLMCommandRef, XPLMCommandPhase phase, void* refcon) {
    auto* ctx = static_cast<PluginContext*>(refcon);
    if (ctx && phase == xplm_CommandBegin) {
        acknowledgeCurrent(*ctx);
    }
    return 0;
}

} // namespace

// ---- Required X-Plane Plugin Entry Points -----------------------------------------------------

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDesc) {
    std::strcpy(outName, "Apron Dispatch");
    std::strcpy(outSig, "com.aprondispatch.weatherwatch");
    std::strcpy(outDesc, "Mission pre-flight gate, briefing load/fuel/CG setup, and weather watch for Apron Dispatch.");

    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);

    logLine("Plugin " APRON_PLUGIN_VERSION " started");

    g_ctx = new PluginContext();
    g_ctx->settingsPath = computeSettingsPath();
    loadSettings(*g_ctx);
    g_ctx->tcp = std::make_unique<TcpClient>();
    g_ctx->chime = std::make_unique<CockpitChime>();
    g_ctx->voice = std::make_unique<CockpitVoice>();
    g_ctx->voice->initialize();
    g_ctx->voice->selectById(g_ctx->savedVoiceId);

    g_ctx->drLat = XPLMFindDataRef("sim/flightmodel/position/latitude");
    g_ctx->drLon = XPLMFindDataRef("sim/flightmodel/position/longitude");
    g_ctx->drElevMeters = XPLMFindDataRef("sim/flightmodel/position/elevation");
    g_ctx->drAglMeters = XPLMFindDataRef("sim/flightmodel/position/y_agl");
    g_ctx->drVsFpm = XPLMFindDataRef("sim/flightmodel/position/vh_ind_fpm");
    g_ctx->drOnGround = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    g_ctx->drVrEnabled = XPLMFindDataRef("sim/graphics/VR/enabled");
    g_ctx->drWxSource = XPLMFindDataRef("sim/weather/region/weather_source");
    g_ctx->drWxChangeMode = XPLMFindDataRef("sim/weather/region/change_mode");
    g_ctx->drParkingBrake = XPLMFindDataRef("sim/cockpit2/controls/wheel_brake_ratio");
    if (!g_ctx->drParkingBrake) g_ctx->drParkingBrake = XPLMFindDataRef("sim/cockpit2/controls/parking_brake_ratio"); // its name before
    g_ctx->drEngRunning = XPLMFindDataRef("sim/flightmodel/engine/ENGN_running");
    g_ctx->drGroundSpeed = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    g_ctx->drZuluSec = XPLMFindDataRef("sim/time/zulu_time_sec");
    g_ctx->drLocalSec = XPLMFindDataRef("sim/time/local_time_sec");
    g_ctx->drLocalDateDays = XPLMFindDataRef("sim/time/local_date_days");
    g_ctx->drUseSystemTime = XPLMFindDataRef("sim/time/use_system_time");
    g_ctx->drReplay = XPLMFindDataRef("sim/time/is_in_replay");

    g_ctx->drEmptyKg = XPLMFindDataRef("sim/aircraft/weight/acf_m_empty");
    g_ctx->drStationMaxKg = XPLMFindDataRef("sim/aircraft/weight/acf_m_station_max");
    g_ctx->drStationRefZ = XPLMFindDataRef("sim/aircraft/weight/acf_stations_ref_z");
    g_ctx->drStationsKg = XPLMFindDataRef("sim/flightmodel/weight/m_stations");
    g_ctx->drFixedPayloadKg = XPLMFindDataRef("sim/flightmodel/weight/m_fixed");
    g_ctx->drTankRat = XPLMFindDataRef("sim/aircraft/overflow/acf_tank_rat");
    g_ctx->drFuelTanksKg = XPLMFindDataRef("sim/flightmodel/weight/m_fuel");
    g_ctx->drFuelTotalKg = XPLMFindDataRef("sim/flightmodel/weight/m_fuel_total");
    g_ctx->drCgZFwd = XPLMFindDataRef("sim/aircraft/overflow/acf_cgZ_fwd");
    g_ctx->drCgZAft = XPLMFindDataRef("sim/aircraft/overflow/acf_cgZ_aft");
    g_ctx->drCgOffsetZ = XPLMFindDataRef("sim/flightmodel2/misc/cg_offset_z");

    XPLMCreateWindow_t params{};
    params.structSize = sizeof(params);
    params.left = g_ctx->savedLeft;
    params.top = g_ctx->savedTop;
    params.right = g_ctx->savedRight;
    params.bottom = g_ctx->savedBottom;
    params.visible = 0;
    params.drawWindowFunc = onDrawWindow;
    params.handleMouseClickFunc = onMouseClick;
    params.handleRightClickFunc = onRightClick;
    params.handleMouseWheelFunc = onMouseWheel;
    params.handleKeyFunc = onKey;
    params.handleCursorFunc = onCursor;
    params.refcon = g_ctx;
    params.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    params.layer = xplm_WindowLayerFloatingWindows;
    g_ctx->window = XPLMCreateWindowEx(&params);
    if (g_ctx->window) {
        XPLMSetWindowPositioningMode(g_ctx->window, xplm_WindowPositionFree, -1);
        XPLMSetWindowResizingLimits(g_ctx->window, 480, 285, 820, 560);
        XPLMSetWindowTitle(g_ctx->window, "Apron Dispatch");
    }

    g_ctx->menuSlot = XPLMAppendMenuItem(XPLMFindPluginsMenu(), "Apron Dispatch", nullptr, 0);
    g_ctx->menu = XPLMCreateMenu("Apron Dispatch", XPLMFindPluginsMenu(), g_ctx->menuSlot, onMenuAction, g_ctx);
    if (g_ctx->menu) {
        XPLMAppendMenuItem(g_ctx->menu, "Show window", reinterpret_cast<void*>(kMenuShow), 0);
        XPLMAppendMenuItem(g_ctx->menu, "Checklists", reinterpret_cast<void*>(kMenuChecklists), 0);
        XPLMAppendMenuItem(g_ctx->menu, "Audio & voice...", reinterpret_cast<void*>(kMenuAudio), 0);
        XPLMAppendMenuItem(g_ctx->menu, "Acknowledge alert", reinterpret_cast<void*>(kMenuAck), 0);
        XPLMAppendMenuSeparator(g_ctx->menu);
        XPLMAppendMenuItem(g_ctx->menu, "Abort active mission", reinterpret_cast<void*>(kMenuAbortMission), 0);
        XPLMAppendMenuSeparator(g_ctx->menu);
        g_ctx->menuItemSound = XPLMAppendMenuItem(g_ctx->menu, "Sound", reinterpret_cast<void*>(kMenuSound), 0);
        g_ctx->menuItemSpeech = XPLMAppendMenuItem(g_ctx->menu, "Speech", reinterpret_cast<void*>(kMenuSpeech), 0);
        XPLMAppendMenuSeparator(g_ctx->menu);
        XPLMAppendMenuItem(g_ctx->menu, "Test alert", reinterpret_cast<void*>(kMenuTest), 0);
        syncMenuChecks(*g_ctx);
    }

    g_ctx->cmdToggle = XPLMCreateCommand("apron_dispatch/toggle_window", "Toggle Apron Dispatch window");
    g_ctx->cmdAck = XPLMCreateCommand("apron_dispatch/acknowledge", "Acknowledge current Apron Dispatch alert");
    XPLMRegisterCommandHandler(g_ctx->cmdToggle, onCommandToggle, 0, g_ctx);
    XPLMRegisterCommandHandler(g_ctx->cmdAck, onCommandAck, 0, g_ctx);

    g_ctx->checklists = std::make_unique<ChecklistWindow>(g_ctx->linkState.checklists, [](const std::string& text) {
        if (g_ctx && g_ctx->voice) g_ctx->voice->speak(text, g_ctx->alertVolume);
    });

    XPLMCreateFlightLoop_t fl{};
    fl.structSize = sizeof(fl);
    fl.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    fl.callbackFunc = onFlightLoop;
    fl.refcon = g_ctx;
    g_ctx->flightLoop = XPLMCreateFlightLoop(&fl);

    return 1;
}

PLUGIN_API void XPluginStop(void) {
    if (!g_ctx) return;
    saveSettings(*g_ctx);
    if (g_ctx->flightLoop) {
        XPLMDestroyFlightLoop(g_ctx->flightLoop);
        g_ctx->flightLoop = nullptr;
    }
    if (g_ctx->cmdToggle) XPLMUnregisterCommandHandler(g_ctx->cmdToggle, onCommandToggle, 0, g_ctx);
    if (g_ctx->cmdAck) XPLMUnregisterCommandHandler(g_ctx->cmdAck, onCommandAck, 0, g_ctx);
    g_ctx->checklists.reset();
    if (g_ctx->menu) {
        XPLMDestroyMenu(g_ctx->menu);
        g_ctx->menu = nullptr;
    }
    if (g_ctx->window) {
        XPLMDestroyWindow(g_ctx->window);
        g_ctx->window = nullptr;
    }
    if (g_ctx->tcp) g_ctx->tcp->stop();
    if (g_ctx->chime) g_ctx->chime->stopAll();
    if (g_ctx->voice) g_ctx->voice->shutdown();
    delete g_ctx;
    g_ctx = nullptr;
}

PLUGIN_API int XPluginEnable(void) {
    if (!g_ctx) return 0;
    g_ctx->tcp->start(kDefaultPort);
    if (g_ctx->flightLoop) XPLMScheduleFlightLoop(g_ctx->flightLoop, 0.2f, 1);
    return 1;
}

PLUGIN_API void XPluginDisable(void) {
    if (!g_ctx) return;
    saveSettings(*g_ctx);
    if (g_ctx->flightLoop) XPLMScheduleFlightLoop(g_ctx->flightLoop, 0.0f, 1);
    if (g_ctx->tcp) g_ctx->tcp->stop();
    if (g_ctx->chime) g_ctx->chime->stopAll();
    g_ctx->linkState.connected = false;
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID, int, void*) {}
