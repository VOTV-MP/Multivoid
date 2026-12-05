// coop/world/bury/bury_hole_choke.cpp -- see coop/world/bury/bury_hole_choke.h.

#include "coop/world/bury/bury_hole_choke.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld: a client's own world load runs natively
#include "coop/world/bury/bury_apply_latch.h"
#include "coop/world/bury/bury_dig_client.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::bury_hole_choke {
namespace {

namespace H  = ue_wrap::dirthole_hole;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

// dirthole_C's BeginPlay is the reveal. dirthole_rake_C's own BeginPlay calls it and then swaps its mesh, and that call is a call of
// this body, which the row sees: no row on the rake (a Declared row on it would cancel the swap too).
UE_FACT_FN(kRowBegin, "bury", L"dirthole_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBegin = 0x42524842;  // 'BRHB'

// What a refused BeginPlay was, the column of the counts and the said-latches.
enum Kind : int { kCopy, kChild, kOther, kKindCount };
constexpr const char* kKindText[kKindCount] = {"a copy of the host's hole (kept)", "a susDirtHole's child (kept)", "a hole of its own (destroyed)"};

std::atomic<coop::net::Session*> g_session{nullptr};
uint64_t g_refused[kKindCount] = {};
bool g_said[kKindCount] = {};
std::vector<ue_wrap::CachedObjRef> g_destroyNext;   // the holes a cancelled BeginPlay left: destroyed at the next tick
bool g_registered = false, g_refusedByGate = false, g_liveSaid = false;

// The dev row of the bury drill's dig_reveal arm: a client's own hole runs its reveal, resolved once.
bool ClientChokeOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_client_choke_off);
    return s;
}

bool OnClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

// A refusal: counted by kind, and said once per kind in a session.
void Refused(Kind kind, int cls) {
    ++g_refused[kind];
    if (g_said[kind]) return;
    g_said[kind] = true;
    UE_LOGI("bury: a client's game mints no hole after its world is ready -- a hole's BeginPlay refused: %s (class %ls; the rest are counted)",
            kKindText[kind], cls >= 0 ? H::ClassName(cls) : L"unknown");
}

// A hole's BeginPlay, on a client whose world is announced. The reveal is cancelled in every case; what becomes of the actor is the
// kind's.
sg::Verdict OnBeginPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object) || ClientChokeOff()) return sg::Verdict::Run;
    const int cls = H::ClassIndexOf(call.object);
    if (coop::bury_apply_latch::Applying()) {
        Refused(kCopy, cls);
        return sg::Verdict::Cancel;
    }
    // The destroy needs proof the hole is not a child: an owner that cannot be read keeps the actor, as a child's is.
    bool readable = false;
    const bool child = E::IsChildActor(call.object, readable);
    if (child || !readable) {
        Refused(kChild, cls);
        return sg::Verdict::Cancel;
    }
    // The local player's own dig is asked of the host before its hole is destroyed: the hole is read here, while it stands. It is
    // destroyed and not kept as a prediction, the inverse of Source's rule of predicted effects
    // (reference/source-sdk-2013/src/game/server/recipientfilter.cpp:288-304): the hole's BeginPlay IS the reveal, so keeping the actor
    // means running it, and its loot must be the host's. The host's hole reaches this client a round trip later, as it does every peer;
    // an ask the host refuses leaves no hole, and its reason is shown as a hint.
    coop::bury_dig_client::OnClientHole(call.object);
    Refused(kOther, cls);
    ue_wrap::CachedObjRef ref;
    ref.Set(call.object);
    g_destroyNext.push_back(ref);
    return sg::Verdict::Cancel;
}

}  // namespace

// Idempotent: the pump calls it every tick, so it stores the session and puts the watch in the role's state, nothing else.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (session && session->role() == coop::net::Role::Client) {
        if (g_registered || g_refusedByGate) return;
        if (sg::WatchName(kRowBegin, kTagBegin, &OnBeginPre, nullptr)) {
            g_registered = true;
            return;
        }
        g_refusedByGate = true;   // a full gate table is final
        UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process a client's game reveals "
                "its own holes", kRowBegin.Name(), kRowBegin.Class());
    } else if (g_registered) {   // a process that hosts after it joined: its host has no use for the client's row
        sg::UnwatchName(kRowBegin, kTagBegin, &OnBeginPre, nullptr);
        g_registered = false;
        g_liveSaid = false;
    }
}

void OnDisconnect() {
    if (g_refused[kCopy] + g_refused[kChild] + g_refused[kOther] != 0)
        UE_LOGI("bury: this session refused %llu hole begin(s) of the lane's copies, %llu of a susDirtHole's child and %llu of a client's own",
                static_cast<unsigned long long>(g_refused[kCopy]), static_cast<unsigned long long>(g_refused[kChild]),
                static_cast<unsigned long long>(g_refused[kOther]));
    for (uint64_t& n : g_refused) n = 0;
    for (bool& said : g_said) said = false;
    g_destroyNext.clear();
}

void Tick() {
    if (!g_destroyNext.empty()) {
        std::vector<ue_wrap::CachedObjRef> now;
        now.swap(g_destroyNext);
        for (const ue_wrap::CachedObjRef& ref : now)
            if (ref.Alive()) E::DestroyActor(ref.Get());
    }
    if (!g_registered || g_liveSaid) return;
    if (sg::NameWatchLive(kRowBegin, kTagBegin)) {
        g_liveSaid = true;
        UE_LOGI("bury: the client choke's hole gate is live: a hole's BeginPlay");
    } else if (sg::NameWatchSettled(kRowBegin, kTagBegin)) {   // dead for good: its name resolved into a full table, or the class has no such body
        g_liveSaid = true;
        UE_LOGE("bury: the client choke's hole gate is dead (resolved into a full table, or dirthole_C declares no ReceiveBeginPlay) -- a client's game "
                "reveals its own holes");
    }
}

}  // namespace coop::bury_hole_choke
