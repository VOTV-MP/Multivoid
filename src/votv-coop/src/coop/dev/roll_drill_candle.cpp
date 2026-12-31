// coop/dev/roll_drill_candle.cpp -- the roll drill's candle arm, both peers' halves; see coop/dev/roll_drill.h. The guest lays a
// candle from its hand, a flame of its own world leaves the copy out, its lighter lights the host's, a rejoin meets it burning,
// and the guest takes it up. On the drill's thread, the game read and acted on in game-thread tasks.

#include "roll_drill_detail.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_state.h"
#include "coop/building/laid_candle.h"
#include "coop/dev/drill_hand.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_fire_ask.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace RA  = coop::roll_act;
namespace LC  = coop::laid_candle;
namespace OI  = ue_wrap::object_index;
using ue_wrap::FVector;

constexpr const wchar_t* kItemPath   = L"/Game/objects/prop_candle.prop_candle_C";
constexpr const wchar_t* kLighterCls = L"prop_lighter_C";
constexpr int kModel = 3;  // not the class's own, so a model that did not cross shows

Laid g_candle;  // the host's: the candle the first leg laid

void Collect(void* ctx, void* actor, void*) {
    if (coop::building_state::IsCandleName(R::ClassNameOf(actor))) static_cast<std::vector<void*>*>(ctx)->push_back(actor);
}
bool Candles(std::vector<void*>& out) {
    out.clear();
    return coop::building_enrol::WalkLivePieces(&Collect, &out);
}

struct ItemWalk {
    void*               world;
    std::vector<void*>& out;
};
void CollectItem(void* ctx, void* obj, int32_t) {
    auto& w = *static_cast<ItemWalk*>(ctx);
    if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && ue_wrap::world_identity::WorldOf(obj) == w.world)
        w.out.push_back(obj);
}

// Whether the candle's flame is drawn: its own `flame` component's bVisible.
bool FlameShown(void* candle) {
    const int32_t off = candle ? R::FindPropertyOffset(R::ClassOf(candle), L"flame") : -1;
    void* flame = nullptr;
    if (off >= 0) std::memcpy(&flame, static_cast<const uint8_t*>(candle) + off, sizeof(flame));
    int32_t at = -1;
    uint8_t mask = 0;
    return flame && R::IsLive(flame) && R::FindBoolProperty(R::ClassOf(flame), L"bVisible", at, mask) && at >= 0 &&
           (static_cast<const uint8_t*>(flame)[at] & mask) != 0;
}

bool CallUse(void* item, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(item), fn));
    return f.valid() && f.Set<void*>(L"player", LocalPlayer()) && ue_wrap::Call(item, f);
}

// ---- the guest ----

// The held candle turned to `kModel` by the item's own right click, which goes round the models.
std::string GuestModel() {
    uint8_t model = 0xFF;
    TU::OnGT([&] {
        for (int i = 0; i < 2 * LC::kModels && LC::ModelOf(HeldRoll(), model) && model != kModel; ++i)
            if (!CallUse(HeldRoll(), L"playerHandUse_RMB")) return;
    });
    return model == kModel ? Ok() : Bad("the held candle's model could not be turned");
}

std::string GuestCount() {
    std::vector<void*> candles;
    bool walked = false;
    TU::OnGT([&] { walked = Candles(candles); });
    return walked ? Ok(std::to_string(candles.size())) : Bad("the guest's candles could not be walked");
}

// The click was asked of the host; a candle of this world's own before any ask is the failure the lane is for.
std::string GuestAsked(uint32_t asks, size_t count) {
    bool asked = false, own = false;
    if (!TU::Poll("the click asked of the host, or a candle here", kStepS, [&] {
            std::vector<void*> now;
            asked = RA::dev::Read().asks > asks;
            own = Candles(now) && now.size() > count;
            return asked || own;
        }))
        return Bad("the click was not asked and laid nothing");
    return asked ? Ok() : Fail("the guest's click laid a candle in its own world, unasked");
}

// The lighter in the hand, open, clicked on the copy of the host's candle. First a flame with no tool of this player's is tried on
// the copy, as a burning candle beside it would: the host's is out, so the copy must stay out.
std::string GuestLight(uint32_t eid) {
    TU::OnGT([&] { coop::dev::drill_hand::TakeIntoHandNow(L"lighter", kLighterCls); });
    if (!TU::Poll("the lighter in the hand and announced", kStepS, [&] {
            return ClassOf(Hands().holdingActor) == kLighterCls && coop::hand_item::OwnAnnounced(kLighterCls);
        }))
        return Bad("the hand never held the lighter");
    std::string bad, fail;
    TU::OnGT([&] {
        void* const lighter = Hands().holdingActor;
        void* const copy = PieceActor(eid);
        FVector at{};
        int32_t open = -1;
        uint8_t mask = 0;
        const int32_t uses = lighter ? R::FindPropertyOffset(R::ClassOf(lighter), L"uses") : -1;
        if (!copy || uses < 0 || !R::FindBoolProperty(R::ClassOf(lighter), L"opened", open, mask) || open < 0 ||
            !E::TryGetActorLocation(copy, at)) {
            bad = "the copy or the lighter does not read";
            return;
        }
        if (LC::TimeOf(copy) > 0.f) bad = "the copy burns before the light";
        else if (!ue_wrap::prop::CallAttemptIgnite(copy)) bad = "the candle's attemptIgnite does not run";
        else if (LC::TimeOf(copy) > 0.f) fail = "a flame of the guest's own world lit its copy";
        if (!bad.empty() || !fail.empty()) return;
        static_cast<uint8_t*>(lighter)[open] |= mask;
        const int32_t kUses = 10;
        std::memcpy(static_cast<uint8_t*>(lighter) + uses, &kUses, sizeof(kUses));
        if (!ue_wrap::hit_result::WriteField(LocalPlayer(), L"hitResult", copy, E::RootComponentOf(copy), at) ||
            !CallUse(lighter, L"playerHandUse_LMB"))
            bad = "the lighter's click did not run";
        else if (LC::TimeOf(copy) > 0.f)
            fail = "the lighter's click lit the guest's copy alone";
    });
    return !bad.empty() ? Bad(bad) : !fail.empty() ? Fail(fail) : Ok();
}

std::string GuestBurns(uint32_t eid) {
    if (!TU::Poll("the copy burning", kStepS, [&] { return LC::TimeOf(PieceActor(eid)) > 0.f; }))
        return Bad("the host's candle burns and the guest's copy never did");
    Settle();
    bool shown = false;
    TU::OnGT([&] { shown = FlameShown(PieceActor(eid)); });
    return shown ? Ok() : Fail("the guest's copy burns with no flame shown");
}

// ---- the host ----

// The host's words on its guests' lights: the attempts it ran, and the asks it refused.
uint32_t LightsJudged() {   // game thread
    const coop::prop_act_fire_ask::Counters now = coop::prop_act_fire_ask::GetCounters();
    uint32_t n = now.performed[0];
    for (const uint32_t refused : now.refused) n += refused;
    return n;
}

bool HaveCandle() {
    if (g_candle.eid) return true;
    TU::Invalid("this leg needs the candle leg in this run");
    return false;
}

}  // namespace

void* SpawnCandleItemAt(const FVector& at) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kItemPath);
    void* const item = cls ? E::BeginDeferredSpawn(cls, at, {}, 1) : nullptr;
    return item && E::FinishDeferredSpawn(item, at, {}) ? item : nullptr;
}

bool CandleItems(std::vector<void*>& out) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kItemPath);
    if (!cls || !OI::IsSeeded() || OI::DrainAll() == SIZE_MAX || OI::Backlog() != 0) return false;
    out.clear();
    ItemWalk w{ue_wrap::world_identity::CurrentWorld(), out};
    OI::ForEachInstanceOfKind(cls, &CollectItem, &w);
    return true;
}

std::string GuestCandle(std::istream& in) {
    std::string word;
    uint32_t eid = 0;
    in >> word;
    if (word == "model") return GuestModel();
    if (word == "count") return GuestCount();
    if (word == "asked") {
        uint32_t asks = 0;
        size_t count = 0;
        in >> asks >> count;
        return GuestAsked(asks, count);
    }
    in >> eid;
    if (word == "light") return GuestLight(eid);
    if (word == "burns") return GuestBurns(eid);
    return Bad("an unknown candle command: " + word);
}

bool LegCandle(std::string& facts) {
    Staged item;
    PressInfo press;
    std::vector<void*> before, now;
    std::string count, countNow;
    bool walked = false;
    if (!StageItem(&SpawnCandleItemAt, 60.f, 150.f, item) || !HandOver(item) || !Cmd("candle model") ||
        !Aim("aim floor 100", nullptr) || !Cmd("candle count", count))
        return false;
    TU::OnGT([&] { walked = Candles(before); });
    if (!walked) {
        TU::Invalid("the host's candles could not be walked");
        return false;
    }
    const RA::dev::Counts base = Snapshot();
    if (!Press(press) || !Cmd("candle asked " + std::to_string(press.asks) + " " + count)) return false;
    Decision d;
    if (!Decided(base, d)) return false;
    if (!d.laid) {
        TU::Fail("the host refused the lay, reason %d: %hs", d.reason, d.why.c_str());
        return false;
    }
    std::vector<void*> added;
    if (!TU::Poll("the laid candle with its element id", kStepS, [&] {
            if (!Candles(now)) return false;
            added.clear();
            for (void* a : now)
                if (std::find(before.begin(), before.end(), a) == before.end()) added.push_back(a);
            g_candle.eid = added.empty() ? 0 : EidOf(added[0]);
            return g_candle.eid != 0;
        })) {
        TU::Invalid("the laid candle got no element id");
        return false;
    }
    uint8_t model = 0xFF;
    void* carrier = nullptr;
    Pose at;
    std::wstring file;
    bool read = false, dropLives = false;
    TU::OnGT([&] {
        g_candle.actor.Set(added[0]);
        g_candle.facts = FactsOf(added[0]);
        read = LC::ModelOf(added[0], model) && ReadFacts(g_candle.facts, at, file);
        E::GetAttachParentActor(added[0], carrier);
        dropLives = H().birth.Get() != nullptr;
    });
    if (!read) {
        TU::Invalid("the laid candle does not read: '%hs'", g_candle.facts.c_str());
        return false;
    }
    if (added.size() != 1 || model != kModel || !carrier || dropLives) {
        TU::Fail("%zu candles laid, model %d of %d, attached %d, the dropped item still there %d", added.size(), model, kModel,
                 carrier ? 1 : 0, dropLives ? 1 : 0);
        return false;
    }
    if (Dist(at.at, press.preview.at) > 1.f || AngleDiff(at.rot, press.preview.rot) > 1.f) {
        TU::Fail("laid %.1f uu and %.1f deg from where the guest looked", Dist(at.at, press.preview.at),
                 AngleDiff(at.rot, press.preview.rot));
        return false;
    }
    if (!Cmd("same " + std::to_string(g_candle.eid) + " " + g_candle.facts) || !Cmd("gone " + Hex(item.key) + " 1") ||
        !Cmd("candle count", countNow))
        return false;
    if (std::atoi(countNow.c_str()) != std::atoi(count.c_str()) + 1) {
        TU::Fail("the guest holds %hs candles, from %hs", countNow.c_str(), count.c_str());
        return false;
    }
    facts = TU::Text("one candle of model %d on both, at the guest's look, attached, the item gone", kModel);
    return true;
}

bool LegCandleLight(std::string& facts) {
    float time = 0.f;
    const std::string eid = std::to_string(g_candle.eid);
    if (!HaveCandle()) return false;
    uint32_t judged = 0;
    TU::OnGT([&] { judged = LightsJudged(); });
    if (!Cmd("candle light " + eid)) return false;
    if (!TU::Poll("the host's word on the light", kStepS, [&] { return LightsJudged() > judged; })) {
        TU::Invalid("the host never judged the guest's light");
        return false;
    }
    Settle();
    TU::OnGT([&] { time = LC::TimeOf(g_candle.actor.Get()); });
    if (!(time > 0.f)) {
        TU::Fail("the guest's lighter never lit the host's candle");
        return false;
    }
    if (!Cmd("candle burns " + eid)) return false;
    facts = TU::Text("the host's candle burns for %.0f s and the guest's copy shows its flame", time);
    return true;
}

bool LegCandleLeave(std::string& facts) {
    if (!HaveCandle() || !Cmd("empty") || !Cmd("leave")) return false;
    if (!TU::Poll("the guest gone", 120, [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    H().left = true;
    facts = "the guest left";
    return true;
}

bool LegCandleJoin(std::string& facts) {
    std::string life;
    float time = 0.f;
    if (!HaveCandle()) return false;
    if (!H().left || !TU::Poll("the guest joined again", 600, [] { return GuestJoined(); })) {
        TU::Invalid("the guest never left, or never joined again");
        return false;
    }
    if (!Cmd("life", life)) return false;
    if (life != "2") {
        TU::Invalid("the guest is in its first life: VOTVCOOP_ROLL_DRILL_REJOIN is not 1");
        return false;
    }
    // The host made its element ids anew when its last guest left.
    TU::OnGT([&] {
        g_candle.eid = EidOf(g_candle.actor.Get());
        time = LC::TimeOf(g_candle.actor.Get());
    });
    if (!g_candle.eid || !(time > 0.f)) {
        TU::Fail("the host's candle is gone, out or without an element id after the rejoin");
        return false;
    }
    const std::string eid = std::to_string(g_candle.eid);
    if (!Cmd("same " + eid + " " + g_candle.facts) || !Cmd("candle burns " + eid)) return false;
    facts = TU::Text("the rejoined guest's candle is the host's and burns, %.0f s left on the host", time);
    return true;
}

bool LegCandleTake(std::string& facts) {
    if (!HaveCandle()) return false;
    const std::string eid = std::to_string(g_candle.eid);
    std::string last, count, countNow;
    if (!Cmd("pwait " + eid) || !Cmd("item crowbar prop_crowbar_C") || !Cmd("candle count", count) || !Cmd("lastgive", last) ||
        !GuestTakes(g_candle.eid) || !Cmd("give " + last) || !Cmd("pgone " + eid) || !Cmd("candle count", countNow))
        return false;
    if (std::atoi(countNow.c_str()) != std::atoi(count.c_str()) - 1) {
        TU::Fail("the guest holds %hs candles, from %hs", countNow.c_str(), count.c_str());
        return false;
    }
    if (!Cmd("ungrip")) return false;
    g_candle = Laid{};
    facts = "the candle is gone on both and the guest grips the item";
    return true;
}

}  // namespace coop::dev::roll_drill::detail
