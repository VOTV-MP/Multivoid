// l10n/sink_log.cpp -- see l10n/sink_log.h.

#include "l10n/sink_log.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>

namespace l10n::sink_log {
namespace {

constexpr size_t kMaxDistinct = 512;   // a human-read list, never a store
constexpr size_t kShownBytes  = 80;

std::atomic<bool> g_on{false};
std::mutex g_mu;
std::unordered_set<std::string> g_seen;
bool g_capSaid = false;

std::string Utf8Of(const wchar_t* w) {
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize(static_cast<size_t>(n) - 1);
    return s;
}

// The first kShownBytes bytes, cut at a UTF-8 boundary, with control characters made visible.
std::string Shown(const std::string& s) {
    size_t n = s.size() < kShownBytes ? s.size() : kShownBytes;
    if (n < s.size())
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    std::string out;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '\n') out += "\\n";
        else if (c < 0x20) out += '?';
        else out += static_cast<char>(c);
    }
    return out;
}

uintptr_t RvaOf(const void* addr) {
    HMODULE mod = nullptr;
    if (!addr || !::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       static_cast<LPCWSTR>(addr), &mod) || !mod)
        return 0;
    return reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
}

void Observe(const std::string& text, const char* sink, void* caller) {
    if (text.empty() || text.find("[[") != std::string::npos) return;
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_seen.size() >= kMaxDistinct) {
        if (!g_capSaid) {
            g_capSaid = true;
            UE_LOGI("l10n-sink: cap reached (%zu distinct texts) -- no more are logged", kMaxDistinct);
        }
        return;
    }
    if (!g_seen.insert(text).second) return;
    UE_LOGI("l10n-sink: RAW \"%s\" at %s caller=+0x%llx", Shown(text).c_str(), sink,
            static_cast<unsigned long long>(RvaOf(caller)));
}

}  // namespace

void Enable() {
    g_on.store(true, std::memory_order_relaxed);
    const char* loc = ActiveLocale();
    if (_stricmp(loc, "en_XA") == 0)
        UE_LOGI("l10n-sink: on, locale %s -- a drawn text without [[ ]] was not looked up", loc);
    else
        UE_LOGW("l10n-sink: on, but the locale is '%s', not en_XA -- every text will read RAW", loc);
}

void ObserveWide(const wchar_t* text, void* caller) {
    if (!g_on.load(std::memory_order_relaxed) || !text) return;
    Observe(Utf8Of(text), "umg", caller);
}

void ObserveFeed(const char* utf8, void* caller) {
    if (!g_on.load(std::memory_order_relaxed) || !utf8) return;
    Observe(utf8, "feed", caller);
}

}  // namespace l10n::sink_log
