// coop/dev/building_laid_drill_acts_client.cpp -- the client's steps of the laid pieces drill's act arms: a held rug or candle
// made here and put on the floor ahead as the player's press does (its holder's hit written as the use trace writes it), the
// host's rug or candle taken up by its action, a put named 20 m away, and a done no grant names. See coop/dev/building_laid_drill.h.

#include "building_laid_drill_detail.h"

#include "coop/building/building_laid_ask.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"

#include <cstring>

namespace coop::dev::building_laid_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace BA = coop::building_laid_ask;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

namespace {

enum class CSt { WaitStart, WaitGo, Act, WaitHeld, WaitRun, WaitPiece, WaitGone, Finished };
CSt g_c = CSt::WaitStart;
uint64_t g_stepAt = 0;
BA::Counts g_base;
ue_wrap::CachedObjRef g_item;
int g_click = 0;  // the lights arm: 0 and 1 the two lights, 2 the finish

constexpr float kAheadCm = 150.f;
constexpr float kFarCm = 2000.f;   // the refused arm's place
constexpr float kFloorDz = -90.f;  // the floor under the player's capsule centre

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    Invalid("%s", why);
    return true;
}

// After the join's membership sweep too: an item made here before it is a local the host's snapshot never named, and goes.
bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
           coop::join_membership_sweep::HasLoadTailQuiesced();
}

bool IsTake() { return CurrentArm() == Arm::Take || CurrentArm() == Arm::TakeCandle; }
bool IsCandle() { return CurrentArm() == Arm::PutCandle || CurrentArm() == Arm::TakeCandle; }

void* Me() { return coop::players::Registry::Get().Local(); }

bool Ahead(float dist, ue_wrap::FVector& out) {
    ue_wrap::FVector at{};
    void* const me = Me();
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    out = ue_wrap::FVector{at.X + fwd.X * dist, at.Y + fwd.Y * dist, at.Z + kFloorDz};
    return true;
}

bool WriteObject(void* obj, const wchar_t* field, void* value) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &value, sizeof(value));
    return true;
}

// The put as the player's press makes it: a held item at the place, its holder's hit on the place, the item's own entry.
void Put() {
    ue_wrap::FVector at{};
    if (!Ahead(CurrentArm() == Arm::Refused ? kFarCm : kAheadCm, at)) return Invalid("this client's place does not read");
    void* const item = MakeActor(IsCandle() ? L"prop_candle_C" : L"prop_rug_C", ue_wrap::FVector{at.X, at.Y, at.Z + 20.f});
    if (!item) return Invalid("the held item was not made here");
    g_item.Set(item);
    void* const me = Me();
    if (!IsCandle() && !WriteObject(item, L"holdingPlayer", me)) return Invalid("the rug's holder does not write");
    // A held rug's tick lays its spawnLoc (a component placed in world space) on the floor its holder looks at; this one is
    // not held, so it is laid there here.
    if (!IsCandle()) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(item), L"spawnLoc");
        void* const loc = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(item) + off) : nullptr;
        if (!loc || !E::SetComponentRelativeLocation(loc, at))
            return Invalid("the rug's spawnLoc does not write");
    }
    if (!ue_wrap::hit_result::WriteField(me, L"hitResult", nullptr, nullptr, at)) return Invalid("the player's hit does not write");
    g_base = BA::Read();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(item), IsCandle() ? L"playerHandUse_LMB" : L"placeFromHand"));
    if (!f.valid()) return Invalid("the put's entry does not resolve");
    if (IsCandle()) f.Set<void*>(L"player", me);
    ue_wrap::Call(item, f);
    Fact("put a held %ls at (%.0f, %.0f, %.0f) as the press does", IsCandle() ? L"candle" : L"rug", at.X, at.Y, at.Z);
    Go(CSt::WaitRun);
}

// The take as the player's action makes it, on this client's copy of the host's piece.
void Take() {
    const uint32_t eid = EidOfWord(DataWordAt(0));
    const coop::element::Building* row = coop::element::BuildingMirrors().Get(eid);
    void* const copy = row ? row->LiveActor() : nullptr;
    if (!copy) {
        Late("the host's piece was never bound here");
        return;
    }
    g_base = BA::Read();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(copy), L"actionOptionIndex"));
    if (!f.valid()) return Invalid("the take's entry does not resolve");
    f.Set<void*>(L"player", Me());
    f.Set<uint8_t>(L"action", 7);
    ue_wrap::Call(copy, f);
    Fact("took up the %ls copy eid %u by its action", ClassOf(CurrentArm()), eid);
    Go(CSt::WaitRun);
}

bool IsLights() { return CurrentArm() == Arm::PutLights; }

// The lights arm: a spool made here and taken into the hand slot by the player's own pickup (Hold Object), whose hand item
// the hand lane announces to the host.
void LightsStart() {
    ue_wrap::FVector at{};
    void* const me = Me();
    void* const spool = Ahead(kAheadCm, at) ? MakeActor(L"prop_xmaslights_C", ue_wrap::FVector{at.X, at.Y, at.Z + 40.f}) : nullptr;
    if (!spool || !me) return Invalid("the spool was not made here");
    bool collected = false;
    if (!E::CallMainPlayerHoldObject(me, spool, collected) || !collected) return Invalid("the player's pickup did not take the spool");
    Fact("took a spool of lights into the hand");
    Go(CSt::WaitHeld);
}

// One click of the held spool (a light at a place ahead, then a second 120 cm aside), or its right click (the finish).
void LightsClick() {
    void* const spool = g_item.Get();
    void* const me = Me();
    if (!spool || !me) return Invalid("the spool left this client's hand");
    if (g_click < 2) {
        ue_wrap::FVector at{};
        if (!Ahead(kAheadCm, at)) return Invalid("this client's place does not read");
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        if (g_click == 1) at = ue_wrap::FVector{at.X - fwd.Y * 120.f, at.Y + fwd.X * 120.f, at.Z};
        if (!ue_wrap::hit_result::WriteField(me, L"hitResult", nullptr, nullptr, at)) return Invalid("the player's hit does not write");
    }
    g_base = BA::Read();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(spool), g_click < 2 ? L"playerHandUse_LMB" : L"playerHandUse_RMB"));
    if (!f.valid()) return Invalid("the spool's entry does not resolve");
    f.Set<void*>(L"player", me);
    ue_wrap::Call(spool, f);
    Fact("the spool's %s", g_click < 2 ? "click" : "right click");
    Go(CSt::WaitRun);
}

void Forge(coop::net::Session& s) {
    ue_wrap::FVector at{};
    void* const rug = Ahead(kAheadCm, at) ? MakeActor(L"rug_C", at) : nullptr;
    if (!rug) return Invalid("the rug to forge from was not made here");
    const bool sent = BA::dev::SendForgedDone(rug);
    E::DestroyActor(rug);
    if (!sent) return Invalid("the forged done could not be sent");
    DM::Send(s, DM::Tag::kLaid, kActed);
    Fact("sent a done no grant names, with a rug's record");
    Go(CSt::Finished);
}

}  // namespace

void ActsClientTick(coop::net::Session& s) {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;  // slot 1 is the drill's client
    switch (g_c) {
    case CSt::WaitStart:
        if (!MayStart()) return;
        DM::Send(s, DM::Tag::kLaid, kReady);
        Fact("joined -- told the host");
        return Go(CSt::WaitGo);
    case CSt::WaitGo:
        if (!PeerSaid(kGo)) {
            Late("the host never said to act");
            return;
        }
        return Go(CSt::Act);
    case CSt::Act:
        if (CurrentArm() == Arm::Forged) return Forge(s);
        if (IsTake()) return Take();
        if (IsLights()) return LightsStart();
        return Put();
    case CSt::WaitHeld:
        if (!coop::hand_item::OwnAnnouncedA(L"prop_xmaslights_C")) {
            Late("the spool in the hand was never announced");
            return;
        }
        {
            E::MainPlayerGrabState gs{};
            if (!E::ReadMainPlayerGrabState(Me(), gs) || !gs.holdingActor) return Invalid("the hand item does not read");
            g_item.Set(gs.holdingActor);  // the hand's spool, the item the game spawned for the slot
        }
        return LightsClick();
    case CSt::WaitRun: {
        const BA::Counts c = BA::Read();
        const bool asked = c.asked > g_base.asked;
        if (CurrentArm() == Arm::Refused) {
            if (c.ran > g_base.ran) return Fail("the put 20 m away was granted and ran: its held rug is spent (%d)", g_item.Get() ? 0 : 1);
            if (c.denied == g_base.denied) {
                Late("the host never answered the put 20 m away");
                return;
            }
            if (!g_item.Get()) return Fail("the refused put spent its held rug");
            return Pass("the host refused the put 20 m away and the held rug is whole");
        }
        if (asked && c.ran == g_base.ran && c.denied == g_base.denied) {
            Late("the host never answered the act");
            return;
        }
        if (IsLights() && g_click < 2 && c.ran > g_base.ran) {
            ++g_click;
            return LightsClick();
        }
        if (c.denied > g_base.denied && !IsLights()) return Fail("the host refused the act");
        DM::Send(s, DM::Tag::kLaid, kActed);  // with no ask (the red), the act ran here and the host says what it saw
        Fact("the act ran here (asked=%d) -- told the host", asked ? 1 : 0);
        return Go(IsTake() ? CSt::WaitGone : CSt::WaitPiece);
    }
    case CSt::WaitPiece: {
        if (!PeerSaid(kAllSent)) {
            Late("the host never named the laid piece");
            return;
        }
        const int j = JudgeWord(DataWordAt(0));
        if (j == 2) return;
        if (j == 1) {
            Late("the laid piece's op never built its copy here");
            return;
        }
        if (IsLights()) return Pass("the client's string of lights was asked light by light, laid and finished on the host");
        if (g_item.Get()) return Fail("the put was laid but its held item is whole here");
        return Pass("the client's put was asked, granted, run here and laid on the host, its held item spent");
    }
    case CSt::WaitGone:
        if (!PeerSaid(kGone)) {
            Late("the host never ended the taken piece");
            return;
        }
        return Pass("the client's take was asked, granted, run here and the host ended its piece");
    case CSt::Finished:
        return;
    }
}

}  // namespace coop::dev::building_laid_drill::detail
