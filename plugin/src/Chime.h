#pragma once

#include <cstdint>
#include <vector>

namespace apron_plugin {

// Generates clean cockpit chimes in 16-bit mono PCM (44.1 kHz) and plays them on X-Plane's interior audio bus.
class CockpitChime {
public:
    CockpitChime();

    // level: 1 = single caution chime, 2 = double warning chime. volume01: 0.0 (mute) .. 1.0 (full).
    void play(int level, float volume01 = 1.0f);

private:
    static std::vector<int16_t> buildTone(double freqHz, double durationSec, double gain);
    static std::vector<int16_t> buildSilence(double durationSec);

    std::vector<int16_t> m_cautionPcm;
    std::vector<int16_t> m_warningPcm;
    std::vector<int16_t> m_playPcm; // scaled buffer kept alive while FMOD reads it
};

} // namespace apron_plugin
