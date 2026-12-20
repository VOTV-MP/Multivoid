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
#include <unordered_map>
#include <unordered_set>

namespace l10n::sink_log {
namespace {

constexpr size_t kMaxDistinct  = 512;  // a human-read list, never a store
constexpr size_t kMaxPerCaller = 32;   // one writer of ever-new text (a coordinates readout) must not spend the rest
constexpr size_t kShownBytes   = 80;

std::atomic<bool> g_on{false};
std::mutex g_mu;
std::unordered_set<std::string> g_seen;               // texts logged, digit runs collapsed
std::unordered_map<uintptr_t, size_t> g_perCaller;    // caller rva -> distinct texts logged for it
std::unordered_set<uintptr_t> g_callerCapSaid;
bool g_capSaid = false;

std::string Utf8Of(const wchar_t* w) {
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize(static_cast<size_t>(n) - 1);
    return s;
}

// The text with every run of digits made one '#': "x: 12 y: 340" and "x: 7 y: 5" are the same line, so a counter or a
// coordinate is logged once and not once per value.
std::string DigitsCollapsed(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] >= '0' && s[i] <= '9') {
            if (out.empty() || out.back() != '#') out += '#';
        } else {
            out += s[i];
        }
    }
    return out;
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
    const std::string key = DigitsCollapsed(text);
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_seen.count(key)) return;
    if (g_seen.size() >= kMaxDistinct) {
        if (!g_capSaid) {
            g_capSaid = true;
            UE_LOGI("l10n-sink: cap reached (%zu distinct texts) -- no more are logged", kMaxDistinct);
        }
        return;
    }
    const uintptr_t rva = RvaOf(caller);
    size_t& perCaller = g_perCaller[rva];
    if (perCaller >= kMaxPerCaller) {
        if (g_callerCapSaid.insert(rva).second)
            UE_LOGI("l10n-sink: cap reached for caller=+0x%llx (%zu distinct texts) -- no more of its texts are logged",
                    static_cast<unsigned long long>(rva), kMaxPerCaller);
        return;
    }
    ++perCaller;
    g_seen.insert(key);
    UE_LOGI("l10n-sink: RAW \"%s\" at %s caller=+0x%llx", ue_wrap::log::Text(Shown(text)).c_str(), sink,
            static_cast<unsigned long long>(rva));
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
