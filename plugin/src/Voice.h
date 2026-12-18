#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace apron_plugin {

struct VoiceInfo {
    std::string id;   // "" = X-Plane default (XPLMSpeakString), otherwise OS TTS voice token ID
    std::string name; // Plain ASCII display name
};

/**
 * Non-blocking cockpit speech synthesizer.
 * On Windows, enumerates installed SAPI 5 voices and speaks asynchronously with selectable voice & volume.
 * Always keeps "X-Plane default" (XPLMSpeakString) as index 0 and fallback on non-Windows platforms.
 */
class CockpitVoice {
public:
    CockpitVoice();
    ~CockpitVoice();

    void initialize();
    void shutdown();

    const std::vector<VoiceInfo>& voices() const { return m_voices; }
    size_t selectedIndex() const { return m_selectedIndex; }
    std::string selectedId() const;
    std::string selectedName() const;

    void selectIndex(size_t idx);
    void selectById(const std::string& id);

    // Speaks asynchronously so X-Plane's main thread is never blocked. volume01: 0.0 .. 1.0.
    void speak(const std::string& text, float volume01);

private:
    struct Impl;
    Impl* m_impl = nullptr;
    std::vector<VoiceInfo> m_voices;
    size_t m_selectedIndex = 0;
};

} // namespace apron_plugin
