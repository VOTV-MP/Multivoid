// coop/creatures/krampus_stab.cpp -- see coop/creatures/krampus_stab.h.

#include "coop/creatures/krampus_stab.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/krampus.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::krampus_stab {
namespace {

namespace sg = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;

UE_FACT_FN(kRowStab, "creatures.krampus_stab", L"npc_krampus_C",
           L"BndEvt__krampus_stabRadius_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
constexpr int kTag = 0x4B530100;  // 'KS'

// The `stabPlayer` set aside for the call now running: its parameter frame tells its post from a nested call's.
struct Kept {
    const void*           frame = nullptr;
    ue_wrap::CachedObjRef krampus;
    void*                 player = nullptr;
};
Kept g_kept;

std::atomic<coop::net::Session*> g_session{nullptr};

bool Unresolved(const char* what) {
    static bool s_said = false;
    if (!s_said) {
        s_said = true;
        UE_LOGW("krampus_stab: %s does not resolve -- the host is stabbed for a guest who walks into the Krampus",
                what);
    }
    return false;
}

void PutBack() {
    if (!g_kept.frame) return;
    if (void* const krampus = g_kept.krampus.Get()) ue_wrap::krampus::WriteStabPlayer(krampus, g_kept.player);
    g_kept = Kept{};
}

// Puts the puppet in `stabPlayer` for this call, keeping what was there.
bool Point(const sg::Call& call, void* puppet) {
    void* kept = nullptr;
    if (!ue_wrap::krampus::ReadStabPlayer(call.object, kept)) return Unresolved("stabPlayer");
    if (!ue_wrap::krampus::WriteStabPlayer(call.object, puppet)) return Unresolved("stabPlayer");
    g_kept.frame = call.locals;
    g_kept.krampus.Set(call.object);
    g_kept.player = kept;
    return true;
}

sg::Verdict OnStubPre(const sg::Call& call) {
    static const bool sOff = coop::config::ResolveFlag(coop::config_registry::rows::krampus_stab_off);
    // Only the outermost call keeps and restores. A record left by a body that never reached its post goes back first,
    // with or without a session.
    if (g_kept.frame) {
        if (sg::IsBodyActive(call.function)) return sg::Verdict::Run;
        PutBack();
    }
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (sOff || !s || !s->connected() || s->role() != coop::net::Role::Host) return sg::Verdict::Run;
    static R::ParamOffset sOther{L"OtherActor"};
    const int32_t off = sOther.Of(call.function);
    if (off < 0 || !call.locals) {
        Unresolved("OtherActor");
        return sg::Verdict::Run;
    }
    void* const other = *reinterpret_cast<void* const*>(call.locals + off);
    // A guest lying down can be shown as a body of its own: that is the guest too, and the punch goes to the puppet.
    auto& players = coop::players::Registry::Get();
    const uint8_t slot = players.PeerIdOfBody(other);
    coop::RemotePlayer* const guest = slot == coop::players::kPeerIdUnknown ? nullptr : players.Puppet(slot);
    if (guest && guest->GetActor()) Point(call, guest->GetActor());
    return sg::Verdict::Run;
}

void OnStubPost(const sg::Call& call) {
    if (g_kept.frame && call.locals == g_kept.frame) PutBack();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    // A refusal is final for this game build: one attempt, said once.
    if (!sg::WatchName(kRowStab, kTag, &OnStubPre, &OnStubPost))
        Unresolved("the stab sphere's overlap stub");
}

}  // namespace coop::krampus_stab
