// coop/dev/inventory_pickup_drill.cpp -- see coop/dev/inventory_pickup_drill.h. The entry and what both halves share; the
// halves are inventory_pickup_drill_host.cpp and inventory_pickup_drill_client.cpp.

#include "coop/dev/inventory_pickup_drill.h"

#include "coop/config/config.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "inventory_pickup_drill_detail.h"   // co-located private header (src tree, not include/)
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdarg>
#include <cstdio>
#include <map>
#include <vector>

namespace coop::dev::inventory_pickup_drill {
namespace detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace KI = coop::prop_key_index;
namespace RV = coop::rig_verdict;
namespace SR = ue_wrap::save_record;

bool g_said = false;                // this peer's verdict is out

}  // namespace

// This peer's verdict, once: every later leg of it stops. The rig's latch is cleared when a host's last client leaves, so the
// once is kept here too.
void Decide(RV::Outcome outcome, const char* fmt, ...) {
    char why[360] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    if (outcome == RV::Outcome::Fail) UE_LOGE("[INV-PICKUP-DRILL] FAIL %hs", why);
    else if (outcome == RV::Outcome::Invalid) UE_LOGW("[INV-PICKUP-DRILL] INVALID %hs", why);
    if (g_said) return;
    g_said = true;
    RV::Say("pickup", outcome, "%s", why);
}

bool Decided() { return g_said; }

bool RedSwap() {
    static const bool s_swap = ::coop::config::ReadEnv("VOTVCOOP_INV_PICKUP_DRILL_RED") == "swap";
    return s_swap;
}

void* LocalPlayer() {
    void* player = coop::players::Registry::Get().Local();
    return player && R::IsLive(player) && E::GetController(player) ? player : nullptr;
}

const SR::SaveRecord* FindCarried(const ue_wrap::inventory::PlayerInventory& items, const std::wstring& key, int* count) {
    const SR::SaveRecord* first = nullptr;
    int n = 0;
    for (const auto& r : items.inventory)
        if (r.key == key && n++ == 0) first = &r;
    if (count) *count = n;
    return first;
}

KI::Read StandingInWorld(int& which) {
    for (int i = 0; i < kThingCount; ++i) {
        void* actor = nullptr;
        const KI::Read read = KI::Resolve(g_keys[i], &actor);
        if (read == KI::Read::Miss) continue;
        which = i;
        return read;
    }
    return KI::Read::Miss;
}

// Which keys stand in the world under the three classes, on THIS peer, at the drill's events. A pickup is a destroy on every
// other peer, so a key that leaves one census and comes back in a later one, or two live actors under one key, is the duplicate
// a rejoiner then finds at the item's old spot.
constexpr size_t kCensusLines = 16;

void KeyCensus() {
    static int s_runs = 0;
    static std::map<std::wstring, std::vector<void*>> s_last;
    const bool first = s_runs++ == 0;
    std::map<std::wstring, std::vector<void*>> now;
    size_t actors = 0;
    for (const Thing& t : kThings)
        for (void* a : R::FindObjectsByClass(t.cls)) {
            if (!a || !R::IsLive(a)) continue;
            now[R::ClassNameOf(a) + L"|" + ue_wrap::prop::GetInteractableKeyString(a)].push_back(a);
            ++actors;
        }
    size_t lines = 0;
    auto say = [&lines](const char* what, const std::wstring& id, const std::vector<void*>& at) {
        if (++lines > kCensusLines) return;
        std::string ptrs;
        for (void* a : at) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), " %p", a);
            ptrs += buf;
        }
        UE_LOGI("[INV-PICKUP-DRILL] census: %hs '%ls' (%zu live:%hs)", what, id.c_str(), at.size(),
                ptrs.c_str());
    };
    for (const auto& [id, at] : now) {
        const auto was = s_last.find(id);
        if (at.size() > 1 && (first || was == s_last.end() || was->second.size() != at.size()))
            say("SEVERAL LIVE ACTORS UNDER ONE KEY", id, at);
        else if (!first && was == s_last.end())
            say("APPEARED", id, at);
        else if (!first && was->second != at)
            say("SAME KEY, ANOTHER ACTOR", id, at);
    }
    if (!first)
        for (const auto& [id, at] : s_last)
            if (!now.count(id)) say("GONE", id, at);
    UE_LOGI("[INV-PICKUP-DRILL] census #%d: %zu live actors under %zu keys, %zu line(s)%hs",
            s_runs, actors, now.size(), lines, lines > kCensusLines ? " (capped)" : "");
    s_last = std::move(now);
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    static const bool s_on = ::coop::config::ReadEnv("VOTVCOOP_INV_PICKUP_DRILL") == "1";
    if (!s_on || !session) return;
    static bool s_saidRed = false;
    if (detail::RedSwap() && !s_saidRed) {
        s_saidRed = true;
        UE_LOGW("[INV-PICKUP-DRILL] RED swap armed: the host expects the drive's contents in the disc");
    }
    detail::HostSaveTick(*session);   // the save leg is its own instrument: the saves go on past a verdict
    if (detail::Decided()) return;
    if (coop::roster::LocalIsHost()) detail::HostTick(*session);
    else detail::ClientTick();
}

}  // namespace coop::dev::inventory_pickup_drill
