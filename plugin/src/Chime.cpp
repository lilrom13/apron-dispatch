#include "Chime.h"

#include "XPLMSound.h"

#include <algorithm>
#include <cmath>

namespace apron_plugin {

namespace {
constexpr int kSampleRate = 44100;
constexpr double kPi = 3.14159265358979323846;
} // namespace

CockpitChime::CockpitChime() {
    // Single clean soft chime for Caution (660 Hz, 0.32 s)
    m_cautionPcm = buildTone(660.0, 0.32, 0.45);

    // Double chime for Warning (880 Hz -> gap -> 660 Hz)
    auto hi = buildTone(880.0, 0.20, 0.55);
    auto gap = buildSilence(0.09);
    auto lo = buildTone(660.0, 0.28, 0.55);
    m_warningPcm.reserve(hi.size() + gap.size() + lo.size());
    m_warningPcm.insert(m_warningPcm.end(), hi.begin(), hi.end());
    m_warningPcm.insert(m_warningPcm.end(), gap.begin(), gap.end());
    m_warningPcm.insert(m_warningPcm.end(), lo.begin(), lo.end());
}

std::vector<int16_t> CockpitChime::buildTone(double freqHz, double durationSec, double gain) {
    const size_t n = static_cast<size_t>(durationSec * kSampleRate);
    std::vector<int16_t> pcm(n, 0);
    const double attackSec = 0.012;
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kSampleRate;
        const double attack = std::min(1.0, t / attackSec);
        const double decay = std::exp(-5.0 * t / durationSec);
        const double wave = std::sin(2.0 * kPi * freqHz * t) + 0.18 * std::sin(4.0 * kPi * freqHz * t);
        const double s = std::clamp(wave * gain * attack * decay, -1.0, 1.0);
        pcm[i] = static_cast<int16_t>(s * 32767.0);
    }
    return pcm;
}

std::vector<int16_t> CockpitChime::buildSilence(double durationSec) {
    return std::vector<int16_t>(static_cast<size_t>(durationSec * kSampleRate), 0);
}

void CockpitChime::play(int level, float volume01) {
    const float vol = std::clamp(volume01, 0.0f, 1.0f);
    if (vol <= 0.005f) return;
    const std::vector<int16_t>& src = (level >= 2) ? m_warningPcm : m_cautionPcm;
    if (src.empty()) return;

    m_playPcm.resize(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        const float scaled = std::clamp(static_cast<float>(src[i]) * vol, -32767.0f, 32767.0f);
        m_playPcm[i] = static_cast<int16_t>(scaled);
    }

    FMOD_CHANNEL* ch = XPLMPlayPCMOnBus(m_playPcm.data(),
                                        static_cast<uint32_t>(m_playPcm.size() * sizeof(int16_t)),
                                        FMOD_SOUND_FORMAT_PCM16,
                                        kSampleRate,
                                        1,
                                        0,
                                        xplm_AudioInterior,
                                        nullptr,
                                        nullptr);
    if (ch) {
        XPLMSetAudioVolume(ch, 1.0f);
    }
}

} // namespace apron_plugin
