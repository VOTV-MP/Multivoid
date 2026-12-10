// coop/dev/prop_act_port_drill_usedon.cpp -- the UsedOn and TorchTake families' arms of the ported families' drill
// (coop/dev/prop_act_port_drill): a held item used on a prop, each step judged at the asker's commit, and a torch holder's take
// and put, and the join arm's torch holder. See coop/props/prop_act_usedon and coop/props/prop_act_torch.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/bucket_sync.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstring>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr uint8_t kUsedOn = static_cast<uint8_t>(coop::net::PropActFamily::UsedOn);
constexpr uint8_t kTorchTake = static_cast<uint8_t>(coop::net::PropActFamily::TorchTake);

// The hand's item used on `copy` as the use key does: its playerUsedOn with the hand actor and the player's holding_name.
bool UseOnHeld(void* copy, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    void* const hand = coop::hand_item::LocalHandActor();
    const int32_t off = me ? R::FindPropertyOffset(R::ClassOf(me), L"holding_name") : -1;
    ue_wrap::FVector at{};
    if (!copy || !hand || off < 0 || !E::TryGetActorLocation(copy, at)) return false;
    R::FName held;
    std::memcpy(&held, static_cast<const char*>(me) + off, sizeof(held));
    return ue_wrap::prop_use::CallPlayerUsedOn(copy, me, nullptr, at, nullptr, hand, held);
}

// The hand item's left use with `copy` what the player looks at: the flour reads `lookAtActor`, the tank `hitresult`.
bool HandLmbAt(void* copy, bool hit) {
    void* const me = coop::players::Registry::Get().Local();
    void* const hand = coop::hand_item::LocalHandActor();
    ue_wrap::FVector at{};
    if (!copy || !me || !hand || !E::TryGetActorLocation(copy, at)) return false;
    if (hit) {
        const int32_t mo = R::FindPropertyOffset(R::ClassOf(copy), L"StaticMesh");   // the hit names the mask's mesh
        void* const mesh = mo >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(copy) + mo) : nullptr;
        if (!ue_wrap::hit_result::WriteField(me, L"hitresult", copy, mesh, at)) return false;
    } else {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(me), L"lookAtActor");
        if (off < 0) return false;
        *reinterpret_cast<void**>(static_cast<char*>(me) + off) = copy;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandUse_LMB"));
    return f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(hand, f);
}
// The press waits for the asker's copy to hold the water the host filled (the flour's own `Takes` reads 30 or more): a copy still at
// 0 is not asked of the host, and the step would measure that.
constexpr float kFlourWaterCm = 30.f;
bool FlourReady(void* copy) {
    ue_wrap::bucket::Plain b;
    return ue_wrap::bucket::ReadPlain(copy, b) && b.height >= kFlourWaterCm;
}
bool FlourOn(void* copy, uint32_t) {
    ue_wrap::bucket::Plain b;
    const bool read = ue_wrap::bucket::ReadPlain(copy, b);
    Fact("the bucket's copy holds %.1f water (read=%d); the hand holds %p", read ? b.height : -1.f, read ? 1 : 0,
         coop::hand_item::LocalHandActor());
    return HandLmbAt(copy, false);
}
bool TankOn(void* copy, uint32_t) { return HandLmbAt(copy, true); }

constexpr float kNoHold = -2.f;      // NearestTorchCm: the holder has no hold to measure from
constexpr float kMountedCm = 40.f;   // a torch this near a holder's hold is the one it mounts (prop_act_torch)

// The nearest prop_torch_C to `holder`'s hold in cm, -1 with none, kNoHold without a hold; `at` is where the hold stands.
float NearestTorchCm(void* holder, ue_wrap::FVector& at) {
    const int32_t ho = holder ? R::FindPropertyOffset(R::ClassOf(holder), L"hold") : -1;
    void* const hold = ho >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(holder) + ho) : nullptr;
    if (!hold || !E::TryGetComponentLocation(hold, at)) return kNoHold;
    float best = -1.f;
    for (void* t : R::FindObjectsByClass(L"prop_torch_C")) {
        ue_wrap::FVector q{};
        if (!t || !R::IsLive(t) || !E::TryGetActorLocation(t, q)) continue;
        const float d = std::sqrt((q.X - at.X) * (q.X - at.X) + (q.Y - at.Y) * (q.Y - at.Y) + (q.Z - at.Z) * (q.Z - at.Z));
        if (best < 0.f || d < best) best = d;
    }
    return best;
}

// The asker's copy of the holder stands still (its place is the one the tick before read) and its hold is within the match distance
// of a torch copy: the test the take's own holder match makes (prop_act_torch), read on the copy. A pose that ends under the press
// moves the holder, and a take pressed then finds no holder to run on.
bool HolderReady(void* copy) {
    static void* s_copy = nullptr;
    static ue_wrap::FVector s_at{};
    ue_wrap::FVector now{};
    if (!copy || !E::TryGetActorLocation(copy, now)) return false;
    const bool still = s_copy == copy && std::fabs(now.X - s_at.X) < 0.5f && std::fabs(now.Y - s_at.Y) < 0.5f &&
                       std::fabs(now.Z - s_at.Z) < 0.5f;
    s_copy = copy;
    s_at = now;
    ue_wrap::FVector hold{};
    const float d = NearestTorchCm(copy, hold);
    return still && d >= 0.f && d <= kMountedCm;
}

// The holder's take (action 7), as its action menu runs it; the hold's place and the nearest torch to it said first.
bool TakeTorch(void* copy, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    const float best = NearestTorchCm(copy, at);
    if (!me || best == kNoHold) return false;
    Fact("the holder's hold stands at (%.0f, %.0f, %.0f); the nearest torch is %.0f cm from it", at.X, at.Y, at.Z, best);
    return ue_wrap::prop_use::CallActionOptionIndex(copy, me, nullptr, at, 7, nullptr);
}

// HOST seeds: a compost bucket full (level 5), a scuba mask with no tank, a water bucket full, a torch holder emptied.
void CompostFull(void* p) { SeedState(p, 5, 0); }
void MaskEmpty(void* p) { SeedState(p, 0, -1); }
void BucketFilled(void* p) {
    // Filled to its own top: past it the bucket's tick pours the rest, and a copy refuses a row past its range.
    ue_wrap::bucket::Plain b;
    if (!ue_wrap::bucket::ReadPlain(p, b) || b.maxHeight < 30.f ||
        !ue_wrap::bucket::WritePlain(p, b.maxHeight, b.soap, b.alcoholP, b.alcohol, b.alcReady))
        return Finish(coop::rig_verdict::Outcome::Invalid, "the water bucket could not be filled to 30 or more");
    const uint32_t seq = coop::bucket_sync::MarkDirty(p);
    Fact("the water bucket filled to %.1f, its row seq %u", b.maxHeight, seq);
}
void HolderEmptied(void* p) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(p), L"torch");
    void** const torch = off >= 0 ? reinterpret_cast<void**>(static_cast<char*>(p) + off) : nullptr;
    if (!torch) return Finish(coop::rig_verdict::Outcome::Invalid, "the torch holder has no torch field");
    if (*torch && R::IsLive(*torch)) E::DestroyActor(*torch);
    *torch = nullptr;
}
// The holder's own begin play mounts a torch no other player is told of; the take is of one the holder's putTorch mounted, as
// a player's put mounts it. The holder is first set on the floor below it and held there, as one on a wall stands: a mounted
// torch is an actor of its own that does not follow a falling holder, so a copy's holder would land away from it.
void HolderRemounted(void* p) {
    HolderEmptied(p);
    if (Ended()) return;
    ue_wrap::FVector at{};
    ue_wrap::trace::Hit floor;
    const uint8_t kWorldStatic = 0;
    if (!E::TryGetActorLocation(p, at) ||
        !ue_wrap::trace::LineHitForObjects(p, at, ue_wrap::FVector{at.X, at.Y, at.Z - 500.f}, &kWorldStatic, 1, nullptr, 0,
                                           &floor) ||
        !floor.blocked)
        return Finish(coop::rig_verdict::Outcome::Invalid, "no floor under the torch holder");
    E::SetActorSimulatePhysics(p, false);
    E::SetActorLocation(p, floor.point);
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_torch_C");
    void* const item = cls ? E::SpawnActor(cls, floor.point) : nullptr;
    ue_wrap::ParamFrame f(item ? R::FindDispatchFunctionCached(R::ClassOf(p), L"putTorch") : nullptr);
    if (!f.valid() || !f.Set<void*>(L"InputPin", item) || !ue_wrap::Call(p, f))
        return Finish(coop::rig_verdict::Outcome::Invalid, "the host's putTorch did not run on the holder");
}

// A holder's own `torch`, live, or null.
void* OwnTorch(void* holder) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(holder), L"torch");
    void* const torch = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(holder) + off) : nullptr;
    return torch && R::IsLive(torch) && R::NameEquals(R::NameOf(R::ClassOf(torch)), L"prop_torch_C") ? torch : nullptr;
}
// A copy of a holder shows a torch: its own `torch`, or a prop_torch_C standing at its hold.
bool HolderShowsTorch(void* copy, uint32_t /*hostWord*/) {
    if (OwnTorch(copy)) return true;
    ue_wrap::FVector at{};
    const float d = NearestTorchCm(copy, at);
    return d >= 0.f && d <= kMountedCm;
}
// HOST: a holder spawned in play mounts nothing (its `spawnTorch` is a begin-play thing), so a torch is mounted as a player's put
// mounts one: a prop_torch_C spawned at the holder's `hold` and handed to the holder's own putTorch. The mounted torch is an actor
// of its own that does not follow a holder that falls, so the holder is first held where it stands. The step counts as seeded
// only when the holder's `torch` is set and shows at its hold.
void HolderHasTorch(void* p) {
    ue_wrap::FVector holdAt{};
    const int32_t ho = R::FindPropertyOffset(R::ClassOf(p), L"hold");
    void* const hold = ho >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(p) + ho) : nullptr;
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_torch_C");
    if (!hold || !cls || !E::TryGetComponentLocation(hold, holdAt))
        return Finish(coop::rig_verdict::Outcome::Invalid, "the host's torch holder has no hold, or prop_torch_C is not loaded");
    E::SetActorSimulatePhysics(p, false);
    void* const item = E::SpawnActor(cls, holdAt);
    ue_wrap::ParamFrame f(item ? R::FindDispatchFunctionCached(R::ClassOf(p), L"putTorch") : nullptr);
    if (!f.valid() || !f.Set<void*>(L"InputPin", item) || !ue_wrap::Call(p, f))
        return Finish(coop::rig_verdict::Outcome::Invalid, "the host's putTorch did not run on the holder");
    if (!OwnTorch(p)) return Finish(coop::rig_verdict::Outcome::Invalid, "the holder's torch is not set after its putTorch");
    if (!HolderShowsTorch(p, 0)) Finish(coop::rig_verdict::Outcome::Invalid, "the holder's torch stands away from its hold");
}

const Step kHeld[] = {
    {"dough on a baking tray", L"prop_bakingtray_C", kUsedOn, true, Press::Custom, 0, nullptr, L"cookiedough",
     L"prop_cookingFood_cookiedough_C", false, &UseOnHeld},
    {"dough on a bread mold", L"prop_breadmold_C", kUsedOn, true, Press::Custom, 0, nullptr, L"doughball", L"prop_doughball_C",
     false, &UseOnHeld},
    {"fries on a meatball", L"prop_meatball_C", kUsedOn, true, Press::Custom, 0, nullptr, L"french_sl",
     L"prop_cookingFood_french_C", false, &UseOnHeld},
    {"scrap paper on a full compost bucket", L"prop_compostBucket_C", kUsedOn, true, Press::Custom, 0, nullptr, L"scrap_paper",
     L"prop_paper_C", true, &UseOnHeld, &CompostFull},
};
const Step kAimed[] = {
    {"a tank on a scuba mask", L"prop_equipment_scuba_C", kUsedOn, true, Press::Custom, 0, nullptr, L"scuba_t",
     L"prop_scubaTank_C", true, &TankOn, &MaskEmpty},
    {"a camcorder on its tripod", L"prop_vidcamTripod_C", kUsedOn, true, Press::Custom, 0, nullptr, L"vidcam", L"prop_vidcam_C",
     false, &UseOnHeld},
    {"flour on a water bucket", L"prop_bucket_C", kUsedOn, true, Press::Custom, 0, nullptr, L"flour", L"prop_flour_C", false,
     &FlourOn, &BucketFilled, 0xFF, true, nullptr, 1, nullptr, &FlourReady},
};
// The put is of a holder emptied, the take of one the host mounted (HolderRemounted).
const Step kTorch[] = {
    {"a torch put in an empty holder", L"prop_torchHolder_C", kUsedOn, true, Press::Custom, 0, nullptr, L"torch", L"prop_torch_C",
     false, &UseOnHeld, &HolderEmptied},
    {"a torch taken from its holder", L"prop_torchHolder_C", kTorchTake, true, Press::Custom, 0, nullptr, nullptr, nullptr, false,
     &TakeTorch, &HolderRemounted, 0xFF, true, nullptr, 1, nullptr, &HolderReady},
};

// The join arm's part: a holder that mounts a torch on the host, whose copy on a joiner has its own `spawnTorch` cleared, so the
// torch it shows is the host's, carried by the snapshot alone. Decided once the snapshot is applied (JoinerJudge).
const Step kJoinTorch[] = {
    {"a torch holder's own torch", L"prop_torchHolder_C", kTorchTake, false, Press::Action, 0, nullptr, nullptr, nullptr, false, nullptr,
     &HolderHasTorch, 0xFF, true, &HolderShowsTorch},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("join", Kind::Join, kJoinTorch)),
    ArmRegistrar(MakeArm("usedon", Kind::Verbs, kHeld)),
    ArmRegistrar(MakeArm("usedon_aim", Kind::Verbs, kAimed)),
    ArmRegistrar(MakeArm("torch", Kind::Verbs, kTorch)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
