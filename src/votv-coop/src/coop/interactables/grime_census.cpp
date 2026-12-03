// coop/interactables/grime_census.cpp -- see coop/interactables/grime_census.h.

#include "coop/interactables/grime_census.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"

#include <algorithm>
#include <cstdio>
#include <unordered_map>

namespace coop::grime_census {
namespace {

namespace R = ue_wrap::reflection;
namespace G = ue_wrap::grime;

// Two decals of a key whose dirt differs by more than this are told apart: one stroke can end the dirtier and spare the other.
constexpr float kDifferingProcess = 0.5f;

// A decal's class and dirt, as `<class>=<value>` ('?' for a dirt that does not read).
std::wstring Entry(const Decal& d, float& value, bool& read) {
    read = d.live && G::ReadProcess(d.actor, value);
    wchar_t num[32];
    if (read) std::swprintf(num, sizeof(num) / sizeof(num[0]), L"%.2f", static_cast<double>(value));
    else std::swprintf(num, sizeof(num) / sizeof(num[0]), L"?");
    return (d.live ? R::ClassNameOf(d.actor) : std::wstring(L"(gone)")) + L"=" + num;
}

}  // namespace

void Report(const std::vector<Decal>& decals, const Limits& limits) {
    static const bool s_perKey = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_log);
    std::unordered_map<std::wstring, std::vector<const Decal*>> byKey;
    size_t longest = 0;
    for (const Decal& d : decals) {
        byKey[*d.key].push_back(&d);
        longest = std::max(longest, d.key->size());
    }
    std::vector<const std::wstring*> multi;
    size_t extra = 0;
    for (const auto& kv : byKey)
        if (kv.second.size() > 1) {
            multi.push_back(&kv.first);
            extra += kv.second.size() - 1;
        }
    UE_LOGI("grime: key census -- %zu decal(s) on %zu key(s): %zu place(s) hold more than one decal (%zu extra, twins "
            "that share their place's key); the longest key is %zu of the wire's %zu characters (the longest ever made: "
            "%zu; %u refused as too long, %u spawn-time twin(s) kept out)", decals.size(), byKey.size(), multi.size(),
            extra, longest, limits.wireChars, limits.longestEver, limits.refused, limits.spawnTwins);
    std::sort(multi.begin(), multi.end(), [](const std::wstring* a, const std::wstring* b) { return *a < *b; });
    size_t differing = 0;
    for (const std::wstring* key : multi) {
        const auto& group = byKey[*key];
        std::wstring line;
        float lo = 0.f, hi = 0.f;
        bool any = false;
        for (const Decal* d : group) {
            float v = 0.f;
            bool read = false;
            const std::wstring e = Entry(*d, v, read);
            line += (line.empty() ? L"" : L", ") + e;
            if (!read) continue;
            lo = any ? std::min(lo, v) : v;
            hi = any ? std::max(hi, v) : v;
            any = true;
        }
        const bool differs = any && hi - lo > kDifferingProcess;
        if (differs) ++differing;
        if (s_perKey) UE_LOGI("grime: key %ls holds %zu: %ls", key->c_str(), group.size(), line.c_str());
    }
    UE_LOGI("grime: %zu multi-decal keys, %zu of them with differing values (> 0.5 apart)", multi.size(), differing);
}

}  // namespace coop::grime_census
