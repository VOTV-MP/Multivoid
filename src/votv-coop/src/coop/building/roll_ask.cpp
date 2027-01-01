// coop/building/roll_ask.cpp -- the guest's half of coop/building/roll_act: its own calls on a roll or a laid piece are
// cancelled and asked of the host, and a roll in the hand is first dropped by the game's own drop.
//
// The lay from the hand: the preview's place, or for a candle or a faucet the look's, is read, the body cancelled, and a tick later (the caller is the hand item's own
// graph, which the drop destroys) mainPlayer_C::simulateDrop drops what the hand holds at the place the player points at. The
// drop lane brings the roll to the host; the ask goes once the host's answer has bound it to an element. One lay is under way
// at a time: a press meanwhile says so. Before the ask the lay ends on a drop that did not happen, a roll gone before it
// was bound, or kLayBoundMs; once asked, on the reply or the ask's own expiry; at any time on a changed world or the
// session's end.

#include "roll_act_detail.h"

#include "coop/building/building_inert.h"
#include "coop/building/laid_candle.h"
#include "coop/building/laid_faucet.h"
#include "coop/building/roll_ask.h"
#include "coop/building/roll_bound.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/building_state_drill.h"  // [dev] the drill's red
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_drop_intent.h"  // DropWouldBeSuppressed
#include "l10n/l10n.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstring>
#include <string>

namespace coop::roll_act {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace EL  = coop::element;
namespace sg  = ue_wrap::script_gate;
namespace RQ  = coop::prop_act_request;
namespace PF  = coop::prop_act_families;
namespace BSD = coop::dev::building_state_drill;
using coop::net::PropActFamily;

constexpr uint8_t kActionLay = 4;    // a roll's action that lays it, and a laid piece's that opens its picker
constexpr uint8_t kActionTake = 7;
constexpr uint64_t kLayBoundMs = 10000;   // for the stages before the ask; inside the host's 15 s mark on a dropped roll

enum class Stage : uint8_t { None, Drop, Bind, Ready, Asked };
struct Lay {
    Stage stage = Stage::None;
    ue_wrap::CachedObjRef roll;      // the hand item the press was made with
    ue_wrap::CachedObjRef dropped;   // what the drop left in the world
    float place[6] = {};             // where the preview showed the piece: location, then pitch, yaw, roll
    uint8_t model = 0;               // a candle's, which its record does not hold
    uint32_t eid = 0;
    void* world = nullptr;
    uint64_t startedMs = 0;
};
Lay g_lay;
dev::Counts g_counts;
bool g_holdReleased = false;   // [dev] a drill has let the row's hold go

void End() {
    g_lay = Lay{};
    coop::roll_bound::Await(nullptr);
}

void Say(const char* line) { coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal); }

void Fail(const char* why) {
    UE_LOGW("roll_act: CLIENT the lay ended unasked or unanswered: %s", why);
    Say(l10n::T("It could not be laid."));
    End();
}

// A player's own act on a roll or a piece runs on the host: cancelled on a client in a session, freed by the drill's red
// rug_inert_off and by this module's own ask_off.
bool MustCancel() {
    if (!coop::building_inert::ClientMustCancel()) return false;
    if (BSD::CurrentArm() != BSD::Arm::RugInertOff && !dev::RedIs(dev::Red::AskOff)) return true;
    static bool sSaid = false;
    if (!sSaid) {
        sSaid = true;
        UE_LOGW("roll_act: [dev] a client's own rug, poster and roll calls run");
    }
    return false;
}

sg::Verdict Cancel() {
    ++g_counts.cancels;
    return sg::Verdict::Cancel;
}

bool Send(void* target, uint32_t eid, PropActFamily family, uint8_t op, const float* place, uint8_t model = 0) {
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(target);
    p.family = static_cast<uint8_t>(family);
    p.verb[0] = static_cast<char>(op);
    static_assert(kLayAtBytes <= coop::net::kPropActVerbBytes, "the lay's place fits the verb");
    static_assert(kLayCandleBytes <= coop::net::kPropActVerbBytes, "a candle's lay fits the verb");
    if (place) {
        std::memcpy(p.verb + 1, place, 6 * sizeof(float));
        p.verb[kLayAtBytes] = static_cast<char>(model);
    }
    if (!RQ::Ask(p, family)) return false;
    ++g_counts.asks;
    UE_LOGI("roll_act: CLIENT asked the host: family %u op %u eid %u", static_cast<unsigned>(family), static_cast<unsigned>(op), eid);
    return true;
}

// An ask on a shared target, none while one of the family's is in flight for it; a target that is no shared element yet is
// not ready.
void AskOnShared(void* target, EL::ElementType type, PropActFamily family, uint8_t op) {
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(target, type, eid)) {
        coop::prop_act_lines::ShowNotReady();
        return;
    }
    if (RQ::NewestWanted(static_cast<uint8_t>(family), static_cast<uint32_t>(eid))) return;
    Send(target, static_cast<uint32_t>(eid), family, op, nullptr);
}

int ActionParam(const sg::Call& c, R::ParamOffset& offset) {
    const int32_t o = offset.Of(c.function);
    return o >= 0 && c.locals ? c.locals[o] : -1;
}

// Where the preview shows the piece: a rug roll's `spawnLoc` arrow, a poster roll's `Decal`.
bool ReadPreview(void* roll, bool poster, float (&place)[6]) {
    static R::InstanceOffset sSpawnLoc{L"spawnLoc"}, sDecal{L"Decal"};
    const int32_t off = (poster ? sDecal : sSpawnLoc).Of(roll);
    if (off < 0) return false;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(roll) + off, sizeof(component));
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!component || !R::IsLive(component) || !E::TryGetComponentLocation(component, at) ||
        !E::TryGetComponentWorldRotation(component, rot))
        return false;
    const float read[6] = {at.X, at.Y, at.Z, rot.Pitch, rot.Yaw, rot.Roll};
    std::memcpy(place, read, sizeof(read));
    return true;
}

void TickDrop() {
    if (dev::Holding(dev::Hold::Drop)) return;
    void* const roll = g_lay.roll.Get();
    void* const player = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState grab{};
    if (!roll || !player || !E::ReadMainPlayerGrabState(player, grab) || grab.holdingActor != roll) {
        ++g_counts.forgotten;
        End();
        return;
    }
    void* const before = E::ReadMainPlayerDroppedItem(player);
    E::InvokeMainPlayerSimulateDrop(player, true, true, true);
    void* const after = E::ReadMainPlayerDroppedItem(player);
    if (!after || after == before || !R::IsLive(after)) {
        Fail("the game dropped nothing");
        return;
    }
    ++g_counts.drops;
    g_lay.dropped.Set(after);
    coop::roll_bound::Await(after);
    g_lay.stage = Stage::Bind;
}

void TickReady() {
    void* const dropped = g_lay.dropped.Get();
    if (!dropped) {
        Fail("the dropped roll is gone");
        return;
    }
    if (dev::Holding(dev::Hold::Ask)) return;
    // A send that failed has said its own line (prop_act_request::Ask).
    if (!Send(dropped, g_lay.eid, PropActFamily::Roll, kOpLayAt, g_lay.place, g_lay.model)) {
        End();
        return;
    }
    g_lay.stage = Stage::Asked;
}

}  // namespace

void Tick() {
    if (g_lay.stage == Stage::None) return;
    if (ue_wrap::world_identity::CurrentWorld() != g_lay.world) {
        End();
        return;
    }
    // A drill's hold keeps the lay at its stage: the bound does not run out while it holds.
    if ((g_lay.stage == Stage::Drop && dev::Holding(dev::Hold::Drop)) ||
        (g_lay.stage == Stage::Ready && dev::Holding(dev::Hold::Ask)))
        g_lay.startedMs = coop::net::NowMs();
    if (g_lay.stage != Stage::Asked && coop::net::NowMs() - g_lay.startedMs >= kLayBoundMs) {
        Fail("its bound ran out");
        return;
    }
    switch (g_lay.stage) {
    case Stage::Drop:
        TickDrop();
        return;
    case Stage::Bind:
        if (!g_lay.dropped.Get()) {
            Fail("the dropped roll is gone before it was bound");
            return;
        }
        if (!coop::roll_bound::Noted(g_lay.eid)) return;
        coop::roll_bound::Await(nullptr);
        g_lay.stage = Stage::Ready;
        TickReady();
        return;
    case Stage::Ready:
        TickReady();
        return;
    case Stage::Asked:
        // An ask whose wait ran out is told to no family (prop_act_request's expiry, which says its own line).
        if (!RQ::NewestWanted(static_cast<uint8_t>(PropActFamily::Roll), g_lay.eid)) End();
        return;
    case Stage::None:
        return;
    }
}

namespace dev {

bool RedIs(Red red) {
    static const Red armed = [] {
        constexpr const char* kArms[] = {"off",          "ask_off",   "surface_off", "yaw_host", "reach_actor",
                                         "own_drop_off", "mark_kept", "swallow_off", "wait_off"};
        const std::string value = coop::config::ResolveEnum(::coop::config_registry::rows::roll_act_red);
        for (size_t i = 0; i < sizeof(kArms) / sizeof(kArms[0]); ++i)
            if (value == kArms[i]) return static_cast<Red>(i);
        return Red::Off;
    }();
    return armed == red;
}

bool Holding(Hold hold) {
    static const Hold armed = [] {
        const std::string value = coop::config::ResolveEnum(::coop::config_registry::rows::roll_act_hold);
        return value == "drop" ? Hold::Drop : value == "ask" ? Hold::Ask : Hold::Off;
    }();
    return !g_holdReleased && armed == hold && hold != Hold::Off;
}

void Release() { g_holdReleased = true; }
void Arm() { g_holdReleased = false; }

Counts Read() { return g_counts; }

void ToolRefused(const char* why) {
    ++g_counts.toolRefused;
    ++g_counts.named;
    g_counts.why = why;
}

}  // namespace dev

namespace detail {

dev::Counts& Counted() { return g_counts; }

bool IsA(void* obj, const wchar_t* cls) {
    void* const base = ue_wrap::object_index::ClassByName(cls);
    return obj && base && R::IsDescendantOfAny(R::ClassOf(obj), &base, 1);
}

sg::Verdict OnRollActionPre(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    if (ActionParam(c, sAction) != kActionLay || !c.object || !MustCancel()) return sg::Verdict::Run;
    // A custom rug's own lay asks the game's Custom Content rule before the parent's body, which the cancel stands in front
    // of: asked here, and when it is off the game says its own line and nothing is sent.
    if (!IsA(c.object, L"prop_rug_c_C") || ue_wrap::votv_lib::CustomContent(c.object, true))
        AskOnShared(c.object, EL::ElementType::Prop, PropActFamily::Roll, kOpLayHere);
    return Cancel();
}

sg::Verdict OnHandUsePre(const sg::Call& c) {
    if (!c.object || !MustCancel()) return sg::Verdict::Run;
    void* const player = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState grab{};
    if (!player || !E::ReadMainPlayerGrabState(player, grab) || grab.holdingActor != c.object) return Cancel();
    if (coop::prop_drop_intent::DropWouldBeSuppressed()) {
        coop::prop_act_lines::ShowNotReady();
        return Cancel();
    }
    // The game's own guards: nothing pointed at, or a poster pointed at a thing that moves.
    ue_wrap::hit_result::Hit hit;
    if (!ue_wrap::hit_result::ReadField(player, L"hitResult", &hit) || !hit.blocking) return Cancel();
    const bool poster = IsA(c.object, L"prop_poster_C");
    if (poster && hit.component && E::IsComponentSimulatingPhysics(hit.component)) return Cancel();
    if (g_lay.stage != Stage::None && !dev::RedIs(dev::Red::SwallowOff)) {
        ++g_counts.swallowed;
        Say(l10n::T("Wait, the last one is still being laid."));
        return Cancel();
    }
    const bool faucet = IsA(c.object, coop::laid_faucet::kItemClass);
    if (faucet) {
        namespace LF = coop::laid_faucet;
        const LF::Ground ground = LF::GroundAt(c.object, hit.location, hit.physMaterial);
        if (ground == LF::Ground::Refuses) return sg::Verdict::Run;  // the game's body says why, and puts nothing
        if (ground == LF::Ground::Unread) {
            Fail("the ground under the look could not be read");
            return Cancel();
        }
    }
    Lay lay;
    const bool candle = IsA(c.object, coop::laid_candle::kItemClass);
    if (faucet ? !coop::laid_faucet::PlaceOf(player, hit, lay.place)
        : candle ? !coop::laid_candle::PlaceOf(player, hit, lay.place) || !coop::laid_candle::ModelOf(c.object, lay.model)
                 : !ReadPreview(c.object, poster, lay.place)) {
        Fail("the place of the lay could not be read");
        return Cancel();
    }
    lay.stage = Stage::Drop;
    lay.roll.Set(c.object);
    lay.world = ue_wrap::world_identity::CurrentWorld();
    lay.startedMs = coop::net::NowMs();
    coop::roll_bound::Await(nullptr);
    g_lay = lay;
    return Cancel();
}

sg::Verdict OnPlaceGroundPre(const sg::Call&) { return MustCancel() ? Cancel() : sg::Verdict::Run; }

sg::Verdict OnPieceActionPre(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    // A laid candle's body takes it up whatever the action; its menu offers the take alone.
    const int action = c.object && IsA(c.object, coop::laid_candle::kPieceClass) ? kActionTake : ActionParam(c, sAction);
    if ((action != kActionTake && action != kActionLay) || !c.object || !MustCancel()) return sg::Verdict::Run;
    if (action == kActionLay && IsA(c.object, coop::laid_faucet::kPieceClass)) return sg::Verdict::Run;  // a faucet has none
    if (action == kActionLay) {   // the picker: the host alone changes a laid piece's picture
        ++g_counts.hints;
        Say(l10n::T("Take it up first, then choose the picture."));
        return Cancel();
    }
    AskOnShared(c.object, EL::ElementType::Building, PropActFamily::Piece, kOpTake);
    return Cancel();
}

void OnRollReply(uint32_t eid, const PF::Verb& verb, bool) {
    if (g_lay.stage == Stage::Asked && eid == g_lay.eid && static_cast<uint8_t>(verb[0]) == kOpLayAt) End();
}

void ForgetLay() { End(); }

}  // namespace detail

}  // namespace coop::roll_act
