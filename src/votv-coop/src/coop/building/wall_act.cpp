// coop/building/wall_act.cpp -- a guest's act on a standing wall: a family of prop_act, run on the host's copy. Wall (45)
// names the building piece by `eid`: op 1 in verb[0] is one stroke of a wallfixer, op 2 the wall builder's run and press,
// which takes an unfinished wall down. The host's own change to the wall reaches every peer (coop/building/building_birth).
//
// 0.9.0n. prop_wallfixer_C::fixing calls customWall_C::fix on the wall looked at, every half second of a held press: a wall
// below its `maxHealth` gains 5 and answers `isFine` false, and the tool spends one concrete; a whole wall says the game's
// line. prop_wallbuilder_C::playerHandUse_LMB with `input_run` held traces the player's arm over what stands or moves and
// destroys the customWall_unfinished_C it meets. The concrete is the guest's own tool's, spent at the stroke: a stroke the host
// refuses gives its unit back to the same tool while that tool is held or in the inventory, and else the unit is lost.
// The host judges an ask by the tool window a building ask is judged by (build_place::HeldLately), and a take-down by Custom
// Content too, without which the tool's own press does nothing.
// MTA's server judges an act on an element by its own copy of it (CGame.cpp:2529-2563). Game thread.

#include "coop/building/wall_act.h"

#include "coop/building/build_place.h"     // HeldLately, the reds
#include "coop/building/building_inert.h"  // ClientMustCancel
#include "coop/building/building_state.h"  // kHealthWallClasses
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coop::wall_act {
namespace {

namespace BS = coop::building_state;
namespace CC = ue_wrap::component_calls;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace N  = coop::net;
namespace PF = coop::prop_act_families;
namespace R  = ue_wrap::reflection;
namespace RQ = coop::prop_act_request;
namespace SG = ue_wrap::script_gate;
using coop::prop_act_host::Tally;

constexpr uint8_t kFamily = static_cast<uint8_t>(N::PropActFamily::Wall);
constexpr uint8_t kOpFix = 1, kOpDismantle = 2;
constexpr const wchar_t* kUnfinished = L"customWall_unfinished_C";
constexpr const wchar_t* kFixer = L"prop_wallfixer_C";
constexpr const wchar_t* kBuilder = L"prop_wallbuilder_C";

bool IsA(void* obj, const wchar_t* base) {
    void* const cls = obj ? ue_wrap::object_index::ClassByName(base) : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(obj), &cls, 1);
}

bool MustAsk() {
    return coop::building_inert::ClientMustCancel() && !coop::build_place::dev::RedIs(coop::build_place::dev::Red::AskOff);
}

// ---- GUEST ----

// A stroke asked of the host and not yet answered: the piece, and the tool that paid its unit of concrete.
struct Stroke {
    EL::ElementId eid = EL::kInvalidId;
    ue_wrap::CachedObjRef tool;
    std::wstring key;
};
std::vector<Stroke> g_strokes;
constexpr size_t kMaxStrokes = 16;
constexpr int32_t kFixerFull = 5;   // the units the wallfixer takes from a bucket

void NoteStroke(EL::ElementId eid, void* tool) {
    if (!IsA(tool, kFixer)) return;
    Stroke s;
    s.eid = eid;
    s.tool.Set(tool);
    s.key = ue_wrap::prop::GetKeyString(tool);
    if (s.key == L"None") s.key.clear();
    if (g_strokes.size() >= kMaxStrokes) g_strokes.erase(g_strokes.begin());
    g_strokes.push_back(std::move(s));
}

// The unit a refused stroke took, back into the tool that paid it: the one in the hand, or the record of its key in the
// inventory. A tool that went elsewhere keeps the loss.
void GiveUnitBack(const Stroke& s) {
    void* const hand = coop::hand_item::LocalHandActor();
    if (hand && (hand == s.tool.Get() || (!s.key.empty() && ue_wrap::prop::GetKeyString(hand) == s.key))) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(hand), L"concrete");
        int32_t units = 0;
        if (off < 0) return;
        std::memcpy(&units, static_cast<const uint8_t*>(hand) + off, sizeof(units));
        if (units >= kFixerFull) return;
        ++units;
        std::memcpy(static_cast<uint8_t*>(hand) + off, &units, sizeof(units));
        CC::CallParamlessNamed(hand, L"updConcrete");
        return;
    }
    ue_wrap::save_record::SaveRecord rec;   // the tool's own units are ints[0][0] of its record
    if (!s.key.empty() && ue_wrap::inventory::ReadByKey(s.key, rec) && !rec.ints.empty() && !rec.ints[0].empty() &&
        (rec.ints[0][0] >= kFixerFull || ue_wrap::inventory::WriteIntByKey(s.key, 0, 0, rec.ints[0][0] + 1)))
        return;
    UE_LOGI("wall_act: CLIENT the unit of a refused stroke is lost: its tool is neither held nor in the inventory");
}

void OnReply(uint32_t eid, const PF::Verb& verb, bool granted) {
    if (static_cast<uint8_t>(verb[0]) != kOpFix) return;
    const auto it = std::find_if(g_strokes.begin(), g_strokes.end(), [eid](const Stroke& s) { return s.eid == eid; });
    if (it == g_strokes.end()) return;
    const Stroke stroke = std::move(*it);
    g_strokes.erase(it);
    if (!granted) GiveUnitBack(stroke);
}

void OnDisconnect() { g_strokes.clear(); }

// The act asked of the host. False when it was not: the copy is not the host's yet, or an ask on this piece is on its way.
bool Ask(void* wall, uint8_t op) {
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(wall, EL::ElementType::Building, eid)) {
        coop::prop_act_lines::ShowNotReady();
        return false;
    }
    if (RQ::NewestWanted(kFamily, eid)) return false;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(wall);
    p.family = kFamily;
    p.verb[0] = static_cast<char>(op);
    return RQ::Ask(p, N::PropActFamily::Wall);
}

// The cancelled body leaves its out parameter as the tool set it: `isFine` false spends a concrete, so it is written false for
// a stroke the host is asked for, and true for one that is not.
R::ParamOffset g_isFineOff{L"isFine"};
SG::Verdict OnFixPre(const SG::Call& c) {
    if (!c.object || !MustAsk()) return SG::Verdict::Run;
    float health = 0.f, most = 0.f;
    const int32_t healthOff = R::FindPropertyOffset(R::ClassOf(c.object), L"health");
    const int32_t mostOff = R::FindPropertyOffset(R::ClassOf(c.object), L"maxHealth");
    if (healthOff >= 0 && mostOff >= 0) {
        std::memcpy(&health, static_cast<const uint8_t*>(c.object) + healthOff, sizeof(health));
        std::memcpy(&most, static_cast<const uint8_t*>(c.object) + mostOff, sizeof(most));
        // A whole wall: the body changes nothing and says the game's own line.
        if (health >= most) return SG::Verdict::Run;
    }
    const bool asked = Ask(c.object, kOpFix);
    EL::ElementId eid = EL::kInvalidId;
    if (asked && PF::SharedTarget(c.object, EL::ElementType::Building, eid)) NoteStroke(eid, c.callerObject);
    const int32_t off = g_isFineOff.Of(c.function);
    if (uint8_t* out = off >= 0 ? SG::OutParamPtr(c, off) : nullptr) *out = asked ? 0 : 1;
    return SG::Verdict::Cancel;
}

bool Running(void* player) {
    static R::BoolOffset sRun{L"input_run"};
    int32_t off = -1;
    uint8_t mask = 0;
    return sRun.Of(player, off, mask) && (static_cast<const uint8_t*>(player)[off] & mask) != 0;
}

// The press's own trace made here, so that a run and press at anything else stays the game's.
R::ParamOffset g_playerOff{L"player"};
SG::Verdict OnBuilderPressPre(const SG::Call& c) {
    if (!c.object || !MustAsk() || coop::build_place::dev::RedIs(coop::build_place::dev::Red::DismantleOff))
        return SG::Verdict::Run;
    const int32_t off = g_playerOff.Of(c.function);
    void* player = nullptr;
    if (off >= 0 && c.locals) std::memcpy(&player, static_cast<const uint8_t*>(c.locals) + off, sizeof(player));
    if (!player || !R::IsLive(player) || !Running(player)) return SG::Verdict::Run;
    ue_wrap::FVector from{};
    float arm = 0.f;
    if (!E::ReadMainPlayerCameraLocation(player, from) || !E::ReadMainPlayerArmLength(player, arm)) return SG::Verdict::Run;
    const ue_wrap::FRotator look = E::GetCameraRotation();
    constexpr float kDegToRad = 0.017453292f;
    const float flat = std::cos(look.Pitch * kDegToRad);
    const ue_wrap::FVector ahead{flat * std::cos(look.Yaw * kDegToRad), flat * std::sin(look.Yaw * kDegToRad),
                                 std::sin(look.Pitch * kDegToRad)};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitStatDyn(c.object, from,
                                        {from.X + ahead.X * arm, from.Y + ahead.Y * arm, from.Z + ahead.Z * arm}, &hit) ||
        !hit.blocked || !IsA(hit.actor, kUnfinished))
        return SG::Verdict::Run;
    Ask(hit.actor, kOpDismantle);
    return SG::Verdict::Cancel;
}

// ---- HOST ----

dev::Counts g_counts;

std::optional<Tally> Refuse(uint8_t slot, const N::PropActRequestPayload& req, Tally why, const char* what) {
    UE_LOGW("wall_act: HOST slot %u's ask (op %u) on eid %u refused: %s", static_cast<unsigned>(slot),
            static_cast<unsigned>(static_cast<uint8_t>(req.verb[0])), static_cast<unsigned>(req.eid), what);
    return why;
}

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* wall) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if ((op != kOpFix && op != kOpDismantle) ||
        std::any_of(req.verb + 1, req.verb + N::kPropActVerbBytes, [](char b) { return b != 0; }))
        return Refuse(slot, req, Tally::FitFamilyArg, "a malformed ask");
    if ((op == kOpDismantle) != IsA(wall, kUnfinished)) return Refuse(slot, req, Tally::FitFamilyRule, "not a wall of that act");
    if (!coop::build_place::dev::RedIs(coop::build_place::dev::Red::ToolOff) &&
        !coop::build_place::HeldLately(slot, op == kOpFix ? kFixer : kBuilder))
        return Refuse(slot, req, Tally::FitFamilyRule, "no tool of the sender's does it");
    if (op == kOpDismantle && !ue_wrap::votv_lib::CustomContent(coop::players::Registry::Get().Local(), false))
        return Refuse(slot, req, Tally::FitFamilyRule, "Custom Content is off");
    if (!coop::prop_act_judge::TakeBudget(kFamily, slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool Apply(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* wall) {
    if (static_cast<uint8_t>(req.verb[0]) == kOpDismantle) {
        if (!E::DestroyActor(wall)) return false;
    } else {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wall), L"fix"));
        if (!f.valid() || !ue_wrap::Call(wall, f)) return false;
    }
    ++g_counts.ran;
    UE_LOGI("wall_act: HOST slot %u's %s of eid %u ran", static_cast<unsigned>(slot),
            static_cast<uint8_t>(req.verb[0]) == kOpFix ? "fix" : "dismantle", static_cast<unsigned>(req.eid));
    return true;
}

void OnRefused(uint8_t, const N::PropActRequestPayload&, uint8_t) { ++g_counts.refused; }

UE_FACT_FN(kRowFix, "wall_act", L"customWall_C", L"fix", Declared);
UE_FACT_FN(kRowBuilderPress, "wall_act", L"prop_wallbuilder_C", L"playerHandUse_LMB", Declared);
constexpr int kTagFix = 0x57414C01, kTagBuilderPress = 0x57414C02;  // "WAL" 1..2

const PF::WatchDef kWatches[] = {
    {kRowFix, kTagFix, &OnFixPre, "wall fixed", "a guest's wallfixer mends its own copy of a wall alone"},
    {kRowBuilderPress, kTagBuilderPress, &OnBuilderPressPre, "unfinished wall taken down",
     "a guest takes down its own copy of an unfinished wall alone"}};
constexpr const wchar_t* kClasses[] = {BS::kHealthWallClasses[0], BS::kHealthWallClasses[1], BS::kHealthWallClasses[2],
                                       kUnfinished, nullptr};

const PF::Family kWallFamily = {
    .id = kFamily,
    .name = "wall",
    .target = EL::ElementType::Building,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 3.0f},   // a held wallfixer strokes twice a second
    .applyHostRun = &Apply,
    .targetClasses = kClasses,
    .onReply = &OnReply,
    .notesHand = true,   // the hand's owed state applied as the ask arrives, as a building ask's is
    .onRefused = &OnRefused,
};
const PF::Registrar kRegister(kWallFamily);

}  // namespace

namespace dev {
Counts Read() { return g_counts; }
}  // namespace dev
}  // namespace coop::wall_act
