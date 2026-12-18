#include "Voice.h"

#include "XPLMUtilities.h"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <sapi.h>
#endif

namespace apron_plugin {

#ifdef _WIN32
namespace {

std::string wideToAscii(const wchar_t* ws) {
    if (!ws) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string utf8(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, utf8.data(), len, nullptr, nullptr);
    std::string ascii;
    ascii.reserve(utf8.size());
    for (unsigned char c : utf8) {
        if (c >= 0x20 && c <= 0x7E) ascii.push_back(static_cast<char>(c));
    }
    return ascii;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

} // namespace

struct CockpitVoice::Impl {
    bool comOwned = false;
    ISpVoice* voice = nullptr;
    std::vector<ISpObjectToken*> tokens; // index 0 is nullptr ("X-Plane default")
};
#else
struct CockpitVoice::Impl {};
#endif

CockpitVoice::CockpitVoice() {
    m_voices.push_back({"", "X-Plane default"});
}

CockpitVoice::~CockpitVoice() {
    shutdown();
}

void CockpitVoice::initialize() {
    if (m_impl) return;
    m_impl = new Impl();
    m_voices.clear();
    m_voices.push_back({"", "X-Plane default"});
    m_selectedIndex = 0;

#ifdef _WIN32
    m_impl->tokens.push_back(nullptr);

    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (hrCom == S_OK || hrCom == S_FALSE) {
        m_impl->comOwned = true;
    } else if (hrCom != RPC_E_CHANGED_MODE) {
        return;
    }

    ISpVoice* spVoice = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                reinterpret_cast<void**>(&spVoice))) || !spVoice) {
        return;
    }
    m_impl->voice = spVoice;

    ISpObjectTokenCategory* category = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                   IID_ISpObjectTokenCategory,
                                   reinterpret_cast<void**>(&category))) && category) {
        if (SUCCEEDED(category->SetId(SPCAT_VOICES, FALSE))) {
            IEnumSpObjectTokens* enumTok = nullptr;
            if (SUCCEEDED(category->EnumTokens(nullptr, nullptr, &enumTok)) && enumTok) {
                ULONG count = 0;
                if (SUCCEEDED(enumTok->GetCount(&count))) {
                    for (ULONG i = 0; i < count; ++i) {
                        ISpObjectToken* tok = nullptr;
                        if (SUCCEEDED(enumTok->Item(i, &tok)) && tok) {
                            wchar_t* idW = nullptr;
                            wchar_t* nameW = nullptr;
                            tok->GetId(&idW);
                            tok->GetStringValue(nullptr, &nameW);
                            std::string id = wideToAscii(idW);
                            std::string name = wideToAscii(nameW);
                            if (idW) CoTaskMemFree(idW);
                            if (nameW) CoTaskMemFree(nameW);
                            if (name.empty()) name = "Voice " + std::to_string(i + 1);
                            if (!id.empty()) {
                                m_voices.push_back({std::move(id), std::move(name)});
                                m_impl->tokens.push_back(tok);
                            } else {
                                tok->Release();
                            }
                        }
                    }
                }
                enumTok->Release();
            }
        }
        category->Release();
    }
#endif
}

void CockpitVoice::shutdown() {
    if (!m_impl) return;
#ifdef _WIN32
    if (m_impl->voice) {
        m_impl->voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
        m_impl->voice->Release();
        m_impl->voice = nullptr;
    }
    for (ISpObjectToken* tok : m_impl->tokens) {
        if (tok) tok->Release();
    }
    m_impl->tokens.clear();
    if (m_impl->comOwned) {
        CoUninitialize();
        m_impl->comOwned = false;
    }
#endif
    delete m_impl;
    m_impl = nullptr;
}

std::string CockpitVoice::selectedId() const {
    return (m_selectedIndex < m_voices.size()) ? m_voices[m_selectedIndex].id : std::string{};
}

std::string CockpitVoice::selectedName() const {
    return (m_selectedIndex < m_voices.size()) ? m_voices[m_selectedIndex].name : std::string("X-Plane default");
}

void CockpitVoice::selectIndex(size_t idx) {
    if (m_voices.empty()) {
        m_selectedIndex = 0;
        return;
    }
    m_selectedIndex = idx % m_voices.size();
#ifdef _WIN32
    if (m_impl && m_impl->voice && m_selectedIndex < m_impl->tokens.size() && m_impl->tokens[m_selectedIndex]) {
        m_impl->voice->SetVoice(m_impl->tokens[m_selectedIndex]);
    }
#endif
}

void CockpitVoice::selectById(const std::string& id) {
    if (id.empty()) {
        selectIndex(0);
        return;
    }
    for (size_t i = 0; i < m_voices.size(); ++i) {
        if (m_voices[i].id == id) {
            selectIndex(i);
            return;
        }
    }
    selectIndex(0);
}

void CockpitVoice::speak(const std::string& text, float volume01) {
    if (text.empty()) return;
    const float vol = std::clamp(volume01, 0.0f, 1.0f);
    if (vol <= 0.005f) return;

#ifdef _WIN32
    if (m_impl && m_impl->voice && m_selectedIndex > 0 && m_selectedIndex < m_impl->tokens.size() &&
        m_impl->tokens[m_selectedIndex]) {
        m_impl->voice->SetVoice(m_impl->tokens[m_selectedIndex]);
        m_impl->voice->SetVolume(static_cast<USHORT>(std::lround(vol * 100.0f)));
        const std::wstring w = utf8ToWide(text);
        if (!w.empty()) {
            m_impl->voice->Speak(w.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
            return;
        }
    }
#endif
    XPLMSpeakString(text.c_str());
}

} // namespace apron_plugin
