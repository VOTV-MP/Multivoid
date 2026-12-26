// coop/dev/erie_drill_birth.cpp -- the Erie drill's arms that judge a birth: guest-hold and plush-birth. See
// coop/dev/erie_drill.h.
//
// guest-hold: the client lays an Erie hold of its own. The record of a hold it took from its inventory is what lets the
// drop lane send it to the host (coop/props/prop_drop_intent), so the drill parks the key of the hold it spawns as that
// take would have. The host's hold mints the one Erie and ends; the client's ends by the host's destroy of its key.
// plush-birth: the client calls its copy of the host's plush to turn, which the gate must refuse; then the host's turns.

#include "erie_drill_detail.h"

#include "coop/creatures/npc_world_enum.h"
#include "coop/net/session.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/session/world_load_episode.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_instances.h"

#include <string>

namespace coop::dev::erie_drill::detail {

namespace R = ue_wrap::reflection;

namespace {

constexpr const wchar_t* kHold = L"prop_erieHold_C";
constexpr const wchar_t* kPlush = L"prop_eriePlush_C";
constexpr const char* kPlushGate = "eriePlush.fuck";
constexpr uint64_t kTurnBoundMs = 240000;   // a plush turns through its own timed steps before its Erie stands

enum class HS { Start, WaitGuest, WaitErie, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;

enum class CSt { WaitReady, WaitGo, WaitPlush, WaitWord, Finished };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;

bool Plush() { return CurrentArm() == Arm::PlushBirth; }

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

void* FindPlush() {
    void* found[2];
    return ue_wrap::world_instances::Find(kPlush, found, 2) > 0 ? found[0] : nullptr;
}

// The plush's own turn, as its food and its hits call it.
bool Turn(void* plush) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(plush), L"fuck"));
    return pf.valid() && ue_wrap::Call(plush, pf);
}

// HOST: the one Erie the birth left, named to the client once its element id stands.
void AwaitErie(coop::net::Session& s) {
    const Counted n = CountLiving();
    const uint64_t bound = Plush() ? kTurnBoundMs : kBoundMs;
    if (n.all == 0) {
        g_hostWait.Late(Plush() ? "the host's plush never became an Erie" : "no Erie stood on the host after the guest's hold",
                        bound);
        return;
    }
    if (n.all > 1) return Fail("%d living Eries stand on the host", n.all);
    if (n.unnamed > 0) {
        // A caught spawn is enrolled by the drain that empties the queue: with none queued, no birth source caught it.
        if (coop::npc_world_enum::PendingExSpawnCount() == 0)
            return Fail("the host's Erie has no element id: no birth source caught it");
        return;
    }
    if (!Plush() && CountClass(kHold) > 0) return Fail("the host's hold still stands beside its Erie");
    Say(s, kData | n.eid);
    Fact("the one Erie stands on the host as eid %u, named to the client", n.eid);
    HostGo(HS::WaitVerdict);
}

// CLIENT: the guest's own hold, laid and handed to the drop lane.
void LayGuestHold() {
    void* const hold = LayProp(kHold);
    if (!hold) return Invalid("the guest's Erie hold did not spawn");
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(hold);
    if (key.empty() || key == L"None") return Invalid("the guest's Erie hold has no key");
    coop::prop_drop_intent::NoteClientKeyedDestroy(key);
    Fact("laid an Erie hold of this player's own, key '%ls'", key.c_str());
    ClientGo(CSt::WaitWord);
}

// CLIENT: the guest's call of its copy's turn, which the gate refuses.
void TryTurn(coop::net::Session& s, void* copy) {
    const uint64_t before = coop::spawn_authority::RefusalCount(kPlushGate);
    if (!Turn(copy)) return Invalid("the turn of the client's plush did not dispatch");
    if (coop::spawn_authority::RefusalCount(kPlushGate) == before)
        return Fail("the guest's own turn of the plush was not refused at the gate");
    Say(s, kActed);
    Fact("the turn of this client's copy was refused at the gate; told the host");
    ClientGo(CSt::WaitWord);
}

}  // namespace

void BirthHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (Plush()) {
            if (CountClass(kPlush) > 0) return Invalid("the host's world already holds an Erie plush");
            if (!LayProp(kPlush)) return Invalid("the Erie plush did not spawn");
            Fact("laid an Erie plush ahead");
        } else {
            // The host builds the guest's hold by a class it must already have (coop/props/prop_drop_intent), as in play,
            // where a guest holds what came from the host's world.
            if (!PropClass(kHold)) return Invalid("the Erie hold's class did not load on the host");
            Say(s, kGo);
            Fact("told the client to lay its hold");
        }
        HostGo(Plush() ? HS::WaitGuest : HS::WaitErie);
        return;
    case HS::WaitGuest: {
        if (!Heard(kActed)) {
            g_hostWait.Late("the client never tried its own turn");
            return;
        }
        void* const plush = FindPlush();
        if (!plush || !Turn(plush)) return Invalid("the host's plush did not turn");
        Fact("the host's plush turns");
        HostGo(HS::WaitErie);
        return;
    }
    case HS::WaitErie:
        return AwaitErie(s);
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict");
        return;
    }
}

void BirthClientTick(coop::net::Session& s) {
    // At every step: an Erie here that no element names is one this client minted itself.
    if (g_c != CSt::WaitReady && g_c != CSt::Finished) {
        const int minted = CountLiving().unnamed;
        if (minted > 0) return Fail("this client minted %d Erie of its own", minted);
    }
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart() || coop::world_load_episode::InReconcileWindow()) return;
        Fact("in the host's world");
        ClientGo(Plush() ? CSt::WaitPlush : CSt::WaitGo);
        return;
    case CSt::WaitGo:
        if (!Heard(kGo)) {
            g_clientWait.Late("the host never said to lay the hold");
            return;
        }
        return LayGuestHold();
    case CSt::WaitPlush: {
        void* const copy = FindPlush();
        if (!copy) {
            g_clientWait.Late("the host's plush never stood here");
            return;
        }
        return TryTurn(s, copy);
    }
    case CSt::WaitWord: {
        const uint32_t eid = NamedEid();
        if (!eid || !MirrorOf(eid, kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror", Plush() ? kTurnBoundMs : kBoundMs);
            return;
        }
        g_c = CSt::Finished;
        // The host's destroy of the laid hold precedes its word on the one ordered stream.
        if (!Plush() && CountClass(kHold) > 0) return Fail("this client still holds the hold it laid");
        const Counted n = CountLiving();
        if (n.all != 1) return Fail("%d living Eries stand on this client, not the host's one", n.all);
        Pass("one Erie stands here, the host's mirror");
        return;
    }
    case CSt::Finished:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
