// coop/player/death_gameover.cpp -- see coop/player/death_gameover.h.

#include "coop/player/death_gameover.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/actor_end_play.h"

#include <array>
#include <cstdint>

namespace coop::death_revive::gameover {
namespace {

namespace OI = ue_wrap::object_index;
namespace R = ue_wrap::reflection;
namespace AEP = ue_wrap::actor_end_play;

constexpr const wchar_t* kClass = L"gameover_C";

// One death spawns one sequence; a few slots cover a second death before the first sequence ended.
struct Entry {
    void*   obj = nullptr;
    int32_t index = -1;
};
std::array<Entry, 4> g_live{};
uint32_t g_births = 0;
bool     g_listening = false;
bool     g_sinkAdded = false;
void*    g_cls = nullptr;
uint64_t g_clsVersion = ~0ull;

void Add(void* obj, int32_t index) {
    if (!obj || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    for (const Entry& e : g_live)
        if (e.obj == obj && e.index == index) return;
    for (Entry& e : g_live) {
        if (e.obj) continue;
        e = {obj, index};
        ++g_births;
        UE_LOGI("death_gameover: a game-over sequence is born (%p) -- a revive waits for its own travel", obj);
        return;
    }
    UE_LOGW("death_gameover: a game-over sequence is born with %zu already standing -- it is not tracked", g_live.size());
}

void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (cls && cls == g_cls) Add(obj, index);
}

// A death's object may be freed: matched by pointer and slot, and gone only when the slot no longer holds it.
void OnDeleted(void*, void* obj, void* cls, int32_t index) {
    for (Entry& e : g_live)
        if (e.obj == obj && e.index == index && OI::IsDeadTenant(obj, index, cls)) e = {};
}

// Any end of play: its own destroy, the world's teardown at a travel, its level streamed out.
void OnEndPlay(void* actor, AEP::Reason) {
    for (Entry& e : g_live)
        if (e.obj && e.obj == actor) e = {};
}

void SeedOne(void*, void* obj, int32_t index) {
    if (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) return;
    Add(obj, index);
}

}  // namespace

void Tick() {
    if (!g_listening) g_listening = OI::AddListener(OI::Listener{nullptr, &OnCreated, &OnDeleted});
    if (!g_sinkAdded) {
        g_sinkAdded = AEP::AddSink(&OnEndPlay);
        if (!g_sinkAdded) UE_LOGW("death_gameover: the end-of-play sink table is full -- a sequence's end is seen at its purge");
        g_sinkAdded = true;  // said once; the purge still ends the entry
    }
    const uint64_t v = OI::ClassSetVersion();
    if (v == g_clsVersion && g_cls) return;
    g_clsVersion = v;
    void* const was = g_cls;
    g_cls = OI::ClassByName(kClass);
    // The listener hears births from its registration on; a sequence listed before the class was found is met here once.
    if (g_cls && g_cls != was && g_listening) OI::ForEachInstance(g_cls, &SeedOne, nullptr);
}

bool Stands() {
    for (const Entry& e : g_live)
        if (e.obj) return true;
    return false;
}

uint32_t Births() { return g_births; }

bool Off() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::death_gameover_off);
    return off;
}

}  // namespace coop::death_revive::gameover
