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

CockpitChime::~CockpitChime() {
    stopAll();
}

void CockpitChime::onChannelComplete(void* inRefcon, int) {
    auto* entry = static_cast<ActiveChannel*>(inRefcon);
    if (!entry) return;
    if (entry->self) {
        std::lock_guard<std::mutex> lock(entry->self->m_mutex);
        auto& list = entry->self->m_active;
        list.erase(std::remove(list.begin(), list.end(), entry), list.end());
    }
    delete entry;
}

void CockpitChime::stopAll() {
    std::vector<void*> toStop;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        toStop.reserve(m_active.size());
        for (ActiveChannel* entry : m_active) {
            if (entry && entry->channel) toStop.push_back(entry->channel);
        }
    }
    for (void* ch : toStop) {
        XPLMStopAudio(static_cast<FMOD_CHANNEL*>(ch));
    }
    // Clean up any entries whose completion callback was not invoked synchronously.
    std::lock_guard<std::mutex> lock(m_mutex);
    for (ActiveChannel* entry : m_active) {
        entry->self = nullptr;
    }
    m_active.clear();
}

void CockpitChime::play(int level, float volume01) {
    const float vol = std::clamp(volume01, 0.0f, 1.0f);
    if (vol <= 0.005f) return;
    // Buffers are immutable after construction; XPLMPlayPCMOnBus expects non-const void*.
    std::vector<int16_t>& src = (level >= 2) ? m_warningPcm : m_cautionPcm;
    if (src.empty()) return;

    stopAll();

    auto* entry = new ActiveChannel{this, nullptr};
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_active.push_back(entry);
    }

    auto cb = [](void* refcon, FMOD_RESULT status) {
        CockpitChime::onChannelComplete(refcon, static_cast<int>(status));
    };

    FMOD_CHANNEL* ch = XPLMPlayPCMOnBus(src.data(),
                                        static_cast<uint32_t>(src.size() * sizeof(int16_t)),
                                        FMOD_SOUND_FORMAT_PCM16,
                                        kSampleRate,
                                        1,
                                        0,
                                        xplm_AudioInterior,
                                        cb,
                                        entry);
    if (ch) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (std::find(m_active.begin(), m_active.end(), entry) != m_active.end()) {
                entry->channel = ch;
            }
        }
        XPLMSetAudioVolume(ch, vol);
    } else {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = std::find(m_active.begin(), m_active.end(), entry);
        if (it != m_active.end()) {
            m_active.erase(it);
            delete entry;
        }
    }
}

} // namespace apron_plugin
