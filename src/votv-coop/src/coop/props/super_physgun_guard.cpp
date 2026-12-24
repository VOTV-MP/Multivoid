// coop/props/super_physgun_guard.cpp -- see coop/props/super_physgun_guard.h.

#include "coop/props/super_physgun_guard.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstring>
#include <string>

namespace coop::super_physgun_guard {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowEnd, "super_physgun_guard", L"lib_C", L"End", Declared);
constexpr int kTagEnd = 0x53504745;  // 'SPGE'

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watched = false;
uint32_t g_refused = 0;

// End names its author in __WorldContext, the blueprint that asked.
sg::Verdict OnEndPre(const sg::Call& call) {
    // [dev] super_physgun_guard_off, the drill's red: the game closes, as it wrote it.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::super_physgun_guard_off);
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (s_off || !s || !s->running() || !call.function || !call.locals) return sg::Verdict::Run;
    const int32_t at = R::FindParamOffset(call.function, L"__WorldContext");
    void* gun = nullptr;
    if (at >= 0) std::memcpy(&gun, call.locals + at, sizeof(gun));
    if (!gun || !R::IsLive(gun) || R::ClassNameOf(gun) != L"prop_physgun_s_C") return sg::Verdict::Run;
    ++g_refused;
    UE_LOGW("super_physgun_guard: the game mode allows no super physgun -- its End is refused and the gun %p goes", gun);
    // Its BeginPlay is still on the stack: the destroy waits for the next game-thread turn.
    ue_wrap::game_thread::Post([gun, idx = R::InternalIndexOf(gun)] {
        if (R::IsLiveByIndex(gun, idx)) ue_wrap::engine::DestroyActor(gun);
    });
    coop::chat_feed::Push(std::string(l10n::T("The Super Physgun is only allowed in Sandbox mode.")),
                          coop::chat_feed::Keep::Transient);
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowEnd, kTagEnd, &OnEndPre, nullptr))
        UE_LOGE("super_physgun_guard: the watch on lib_C::End was refused -- a super physgun outside Sandbox closes the game");
}

uint32_t Refused() { return g_refused; }

}  // namespace coop::super_physgun_guard
