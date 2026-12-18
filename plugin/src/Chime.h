#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

namespace apron_plugin {

// Generates clean cockpit chimes in 16-bit mono PCM (44.1 kHz) and plays them on X-Plane's interior audio bus.
class CockpitChime {
public:
    CockpitChime();
    ~CockpitChime();

    CockpitChime(const CockpitChime&) = delete;
    CockpitChime& operator=(const CockpitChime&) = delete;

    // level: 1 = single caution chime, 2 = double warning chime. volume01: 0.0 (mute) .. 1.0 (full).
    void play(int level, float volume01 = 1.0f);
    void stopAll();

private:
    static std::vector<int16_t> buildTone(double freqHz, double durationSec, double gain);
    static std::vector<int16_t> buildSilence(double durationSec);

    struct ActiveChannel {
        CockpitChime* self = nullptr;
        void* channel = nullptr;
    };
    static void onChannelComplete(void* inRefcon, int status);

    std::vector<int16_t> m_cautionPcm;
    std::vector<int16_t> m_warningPcm;
    std::mutex m_mutex;
    std::vector<ActiveChannel*> m_active;
};

} // namespace apron_plugin
