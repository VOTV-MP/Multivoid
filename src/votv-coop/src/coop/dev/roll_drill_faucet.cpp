// coop/dev/roll_drill_faucet.cpp -- the roll drill's faucet arm, both peers' halves; see coop/dev/roll_drill.h. Over a dry floor
// the guest's click puts nothing and a forged place is refused; on earth with water under it the guest's faucet stands in both
// worlds, its tap turns on for both, a rejoin meets it running, and the guest takes it up. On the drill's thread, the game read
// and acted on in game-thread tasks.

#include "roll_drill_detail.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_state.h"
#include "coop/building/laid_faucet.h"
#include "coop/dev/director/stand_check.h"
#include "coop/net/session.h"
#include "coop/session/teleport_client.h"
#include "harness/session_runtime.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace RA = coop::roll_act;
namespace LF = coop::laid_faucet;
namespace OI = ue_wrap::object_index;
namespace TR = ue_wrap::trace;
using ue_wrap::FVector;

constexpr const wchar_t* kItemPath = L"/Game/objects/prop_faucet.prop_faucet_C";
constexpr int kActionTap = 5;          // the faucet's own on and off
constexpr int kGrid = 24;              // points along each side of a water volume's box
constexpr float kOverWaterUU = 150.f;  // the earth is at most this far over the water, inside the item's own 200
constexpr float kFromUpUU = 2000.f;    // the earth is met from this far up, so a roofed spot is none
constexpr float kStandOffCm = 90.f;    // the guest stands this far from the spot
constexpr float kLevelNormalZ = 0.97f;

Laid g_faucet;      // the host's: the faucet the first leg put
FVector g_spot{};   // the earth it looks at, and the stand beside it
FVector g_stand{};

void Collect(void* ctx, void* actor, void*) {
    if (coop::building_state::IsFaucetName(R::ClassNameOf(actor))) static_cast<std::vector<void*>*>(ctx)->push_back(actor);
}
bool Faucets(std::vector<void*>& out) {
    out.clear();
    return coop::building_enrol::WalkLivePieces(&Collect, &out);
}

struct Walk {
    void*               world;
    std::vector<void*>& out;
};
void CollectLive(void* ctx, void* obj, int32_t) {
    auto& w = *static_cast<Walk*>(ctx);
    if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && ue_wrap::world_identity::WorldOf(obj) == w.world)
        w.out.push_back(obj);
}

bool Flag(void* obj, const wchar_t* name) {
    int32_t at = -1;
    uint8_t mask = 0;
    return obj && R::FindBoolProperty(R::ClassOf(obj), name, at, mask) && at >= 0 &&
           (static_cast<const uint8_t*>(obj)[at] & mask) != 0;
}

// "faucets items", or empty when the world could not be walked.
std::string Count() {
    std::vector<void*> faucets, items;
    return Faucets(faucets) && FaucetItems(items) ? TU::Text("%zu %zu", faucets.size(), items.size()) : std::string();
}

// HOST, game thread: a spot of level earth over unfrozen water that the item's own checks take, with a stand beside it.
bool FindSpot(void* item, FVector& spot, FVector& stand, std::string& why) {
    void* const cls = OI::ClassByName(L"waterVolume_C");
    void* const me = LocalPlayer();
    std::vector<void*> volumes;
    Walk w{ue_wrap::world_identity::CurrentWorld(), volumes};
    if (cls) OI::ForEachInstanceOfKind(cls, &CollectLive, &w);
    int frozen = 0, earth = 0, takes = 0;
    for (void* v : volumes) {
        FVector o{}, x{};
        if (Flag(v, L"frozen")) {
            ++frozen;
            continue;
        }
        if (!E::GetActorBounds(v, false, o, x)) continue;
        const float top = o.Z + x.Z;
        for (int i = 0; i < kGrid * kGrid; ++i) {
            const float px = o.X + x.X * (2.f * static_cast<float>(i % kGrid) / (kGrid - 1) - 1.f);
            const float py = o.Y + x.Y * (2.f * static_cast<float>(i / kGrid) / (kGrid - 1) - 1.f);
            TR::Hit hit;
            if (!TR::LineHitChannel(item, {px, py, top + kFromUpUU}, {px, py, top}, 0, nullptr, 0, &hit) || !hit.blocked ||
                hit.point.Z > top + kOverWaterUU || hit.normal.Z < kLevelNormalZ)
                continue;
            ++earth;
            if (LF::GroundAt(item, hit.point, hit.physMaterial) != LF::Ground::Takes) continue;
            ++takes;
            const char* no = "";
            if (!coop::director::RingStand(me, hit.point, kStandOffCm, 1.f, 0.f, hit.point.Z, nullptr, &stand, &no)) continue;
            spot = hit.point;
            return true;
        }
    }
    why = TU::Text("%zu water volumes, %d frozen, %d level points over water, %d the item takes, none with a stand",
                   volumes.size(), frozen, earth, takes);
    return false;
}

// The guest put on the stand beside the spot by the game's teleport, looking at it.
bool GuestToStand() {
    bool sent = false;
    const float yaw = std::atan2(g_spot.Y - g_stand.Y, g_spot.X - g_stand.X) * 57.29578f;
    TU::OnGT([&] {
        sent = coop::teleport_client::OrderToPose(harness::session_runtime::Session(), 1, g_stand, {0.f, yaw, 0.f});
    });
    if (!sent) TU::Invalid("the guest's teleport to the stand was not sent");
    return sent && Cmd("faucet at " + Vec(g_stand));
}

bool HaveFaucet() {
    if (g_faucet.eid) return true;
    TU::Invalid("this leg needs the faucet leg in this run");
    return false;
}

bool GuestCounts(int& faucets, int& items) {
    std::string reply;
    if (!Cmd("faucet count", reply)) return false;
    std::istringstream in(reply);
    if (in >> faucets >> items) return true;
    TU::Invalid("the guest's counts did not read: '%hs'", reply.c_str());
    return false;
}

// ---- the guest ----

// The click was asked of the host; a faucet of this world's own before any ask is the failure the lane is for.
std::string GuestAsked(uint32_t asks, size_t count) {
    bool asked = false, own = false;
    if (!TU::Poll("the click asked of the host, or a faucet here", kStepS, [&] {
            std::vector<void*> now;
            asked = RA::dev::Read().asks > asks;
            own = Faucets(now) && now.size() > count;
            return asked || own;
        }))
        return Bad("the click was not asked and put nothing");
    return asked ? Ok() : Fail("the guest's click put a faucet in its own world, unasked");
}

// The copy's tap is on, and with it what the game's `upd` shows of it: the water, and the tick while no hose is on.
std::string GuestRuns(uint32_t eid) {
    if (!TU::Poll("the copy's tap on", kStepS, [&] { return Flag(PieceActor(eid), L"active"); }))
        return Bad("the host's faucet runs and the guest's copy never did");
    Settle();
    bool on = false, ticks = false;
    TU::OnGT([&] {
        void* const copy = PieceActor(eid);
        on = Flag(copy, L"active");
        ticks = copy && E::IsActorTickEnabled(copy);
    });
    return on && ticks ? Ok() : Fail(TU::Text("the guest's copy has its tap on %d and its water running %d", on ? 1 : 0, ticks ? 1 : 0));
}

}  // namespace

bool IsFaucetItem(const std::wstring& cls) { return coop::building_state::SameClassName(cls, LF::kItemClass); }

void* SpawnFaucetItemAt(const FVector& at) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kItemPath);
    void* const item = cls ? E::BeginDeferredSpawn(cls, at, {}, 1) : nullptr;
    return item && E::FinishDeferredSpawn(item, at, {}) ? item : nullptr;
}

bool FaucetItems(std::vector<void*>& out) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kItemPath);
    if (!cls || !OI::IsSeeded() || OI::DrainAll() == SIZE_MAX || OI::Backlog() != 0) return false;
    out.clear();
    Walk w{ue_wrap::world_identity::CurrentWorld(), out};
    OI::ForEachInstanceOfKind(cls, &CollectLive, &w);
    return true;
}

std::string GuestFaucet(std::istream& in) {
    std::string word;
    uint32_t eid = 0;
    in >> word;
    if (word == "count") {
        std::string count;
        TU::OnGT([&] { count = Count(); });
        return count.empty() ? Bad("the guest's faucets could not be walked") : Ok(count);
    }
    if (word == "asked") {
        uint32_t asks = 0;
        size_t count = 0;
        in >> asks >> count;
        return GuestAsked(asks, count);
    }
    if (word == "unasked") {  // the click ran the game's own body: its hint, nothing asked and nothing put
        uint32_t asks = 0, now = 0;
        size_t count = 0;
        bool walked = false, held = false;
        in >> asks >> count;
        Settle();
        std::vector<void*> faucets;
        TU::OnGT([&] {
            now = RA::dev::Read().asks;
            walked = Faucets(faucets);
            held = IsFaucetItem(ClassOf(Hands().holdingActor));
        });
        if (!walked) return Bad("the guest's faucets could not be walked");
        return now == asks && faucets.size() == count && held
                   ? Ok()
                   : Fail(TU::Text("over a dry floor the click sent %u asks, left %zu faucets from %zu, the item in the hand %d",
                                   now - asks, faucets.size(), count, held ? 1 : 0));
    }
    if (word == "at") {
        FVector at{};
        in >> at.X >> at.Y >> at.Z;
        if (!TU::Poll("the guest on the stand", kStepS, [&] {
                FVector here{};
                return E::TryGetActorLocation(LocalPlayer(), here) && Dist(here, at) < 60.f;
            }))
            return Bad("the guest never came to the stand");
        Settle();
        return Ok();
    }
    in >> eid;
    if (word == "runs") return GuestRuns(eid);
    return Bad("an unknown faucet command: " + word);
}

bool LegFaucetDry(std::string& facts) {
    Staged item;
    PressInfo press;
    FVector floor{};
    bool found = false;
    int faucets = 0, items = 0;
    if (!StageItem(&SpawnFaucetItemAt, 60.f, 150.f, item) || !HandOver(item) || !Aim("aim floor 100", nullptr) ||
        !GuestCounts(faucets, items) || !Press(press) ||
        !Cmd(TU::Text("faucet unasked %u %d", press.asks, faucets)) || !Cmd("drop"))
        return false;
    uint32_t eid = 0;
    if (!TU::Poll("the host's prop of the guest's drop", kStepS, [&] {
            eid = EidOf(H().birth.Get());
            return eid != 0 && PropActor(eid) != nullptr;
        })) {
        TU::Invalid("the host never took the guest's drop");
        return false;
    }
    TU::OnGT([&] { found = FloorAt(H().feet, H().yaw, 100.f, floor); });
    if (!found) {
        TU::Invalid("no floor before the guest");
        return false;
    }
    const RA::dev::Counts base = Snapshot();
    Decision d;
    if (!Cmd(TU::Text("send %d %u %d 0 6 %.2f %.2f %.2f 0 %.2f 0", static_cast<int>(coop::net::PropActFamily::Roll), eid,
                      static_cast<int>(RA::kOpLayAt), floor.X, floor.Y, floor.Z + 2.f, H().yaw)) ||
        !Decided(base, d))
        return false;
    bool kept = false;
    TU::OnGT([&] { kept = PropActor(eid) != nullptr; });
    if (d.laid || !kept || d.why != "no earth with water under it at the place") {
        TU::Fail("asked for a dry floor the host put it %d, kept the item %d, and said '%hs'", d.laid ? 1 : 0, kept ? 1 : 0,
                 d.why.c_str());
        return false;
    }
    facts = "over a dry floor the click asks nothing, and the host refuses a forged place there";
    return true;
}

bool LegFaucet(std::string& facts) {
    Staged item;
    PressInfo press;
    std::vector<void*> before, now;
    std::string why;
    bool found = false, walked = false;
    int faucets = 0, items = 0, faucetsNow = 0, itemsNow = 0;
    if (!StageItem(&SpawnFaucetItemAt, 60.f, 150.f, item)) return false;
    TU::OnGT([&] { found = item.actor.Get() && FindSpot(item.actor.Get(), g_spot, g_stand, why); });
    if (!found) {
        TU::Invalid("no earth with water under it was found: %hs", why.c_str());
        return false;
    }
    UE_LOGI("roll-act: the faucet's spot %hs, the stand %hs", Vec(g_spot).c_str(), Vec(g_stand).c_str());
    if (!HandOver(item) || !GuestToStand() || !Aim("aim at " + Vec(g_spot), nullptr) || !GuestCounts(faucets, items)) return false;
    TU::OnGT([&] { walked = Faucets(before); });
    if (!walked) {
        TU::Invalid("the host's faucets could not be walked");
        return false;
    }
    const RA::dev::Counts base = Snapshot();
    if (!Press(press) || !Cmd(TU::Text("faucet asked %u %d", press.asks, faucets))) return false;
    Decision d;
    if (!Decided(base, d)) return false;
    if (!d.laid) {
        TU::Fail("the host refused the faucet, reason %d: %hs", d.reason, d.why.c_str());
        return false;
    }
    std::vector<void*> added;
    if (!TU::Poll("the faucet with its element id", kStepS, [&] {
            if (!Faucets(now)) return false;
            added.clear();
            for (void* a : now)
                if (std::find(before.begin(), before.end(), a) == before.end()) added.push_back(a);
            g_faucet.eid = added.empty() ? 0 : EidOf(added[0]);
            return g_faucet.eid != 0;
        })) {
        TU::Invalid("the faucet got no element id");
        return false;
    }
    Pose at;
    std::wstring file;
    bool read = false, dropLives = false;
    TU::OnGT([&] {
        g_faucet.actor.Set(added[0]);
        g_faucet.facts = FactsOf(added[0]);
        read = ReadFacts(g_faucet.facts, at, file);
        dropLives = H().birth.Get() != nullptr;
    });
    if (!read) {
        TU::Invalid("the faucet does not read: '%hs'", g_faucet.facts.c_str());
        return false;
    }
    if (added.size() != 1 || dropLives || Dist(at.at, press.preview.at) > 1.f || AngleDiff(at.rot, press.preview.rot) > 1.f) {
        TU::Fail("%zu faucets put, the dropped item still there %d, %.1f uu and %.1f deg from the guest's look", added.size(),
                 dropLives ? 1 : 0, Dist(at.at, press.preview.at), AngleDiff(at.rot, press.preview.rot));
        return false;
    }
    if (!Cmd("same " + std::to_string(g_faucet.eid) + " " + g_faucet.facts) || !Cmd("gone " + Hex(item.key) + " 1") ||
        !GuestCounts(faucetsNow, itemsNow))
        return false;
    if (faucetsNow != faucets + 1) {
        TU::Fail("the guest holds %d faucets, from %d", faucetsNow, faucets);
        return false;
    }
    facts = "one faucet on both, where the guest looked, the item gone";
    return true;
}

bool LegFaucetTap(std::string& facts) {
    if (!HaveFaucet()) return false;
    const std::string eid = std::to_string(g_faucet.eid);
    if (!Cmd("act piece " + eid + " " + std::to_string(kActionTap))) return false;
    if (!TU::Poll("the host's tap on", kStepS, [] { return Flag(g_faucet.actor.Get(), L"active"); })) {
        TU::Invalid("the host's faucet never ran after the guest's turn of it");
        return false;
    }
    if (!Cmd("faucet runs " + eid)) return false;
    facts = "the guest's turn of the tap runs the water on both";
    return true;
}

bool LegFaucetLeave(std::string& facts) {
    if (!HaveFaucet() || !Cmd("leave")) return false;
    if (!TU::Poll("the guest gone", 120, [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    H().left = true;
    facts = "the guest left";
    return true;
}

bool LegFaucetJoin(std::string& facts) {
    std::string life;
    if (!HaveFaucet()) return false;
    if (!H().left || !TU::Poll("the guest joined again", 600, [] { return GuestJoined(); })) {
        TU::Invalid("the guest never left, or never joined again");
        return false;
    }
    if (!Cmd("life", life)) return false;
    if (life != "2") {
        TU::Invalid("the guest is in its first life: VOTVCOOP_ROLL_DRILL_REJOIN is not 1");
        return false;
    }
    bool runs = false;
    TU::OnGT([&] {  // the host made its element ids anew when its last guest left
        g_faucet.eid = EidOf(g_faucet.actor.Get());
        runs = Flag(g_faucet.actor.Get(), L"active");
    });
    if (!g_faucet.eid || !runs) {
        TU::Fail("the host's faucet is gone, off or without an element id after the rejoin");
        return false;
    }
    const std::string eid = std::to_string(g_faucet.eid);
    if (!Cmd("same " + eid + " " + g_faucet.facts) || !Cmd("faucet runs " + eid)) return false;
    facts = "the rejoined guest's faucet is the host's and its water runs";
    return true;
}

bool LegFaucetTake(std::string& facts) {
    if (!HaveFaucet()) return false;
    const std::string eid = std::to_string(g_faucet.eid);
    int faucets = 0, items = 0, faucetsNow = 0, itemsNow = 0;
    std::vector<void*> before, now;
    bool walked = false;
    if (!Cmd("pwait " + eid) || !GuestToStand() || !GuestCounts(faucets, items)) return false;
    TU::OnGT([&] { walked = FaucetItems(before); });
    if (!walked || !GuestTakes(g_faucet.eid) || !Cmd("pgone " + eid)) {
        if (!walked) TU::Invalid("the host's faucet items could not be walked");
        return false;
    }
    TU::OnGT([&] { walked = FaucetItems(now); });
    if (!walked) {
        TU::Invalid("the host's faucet items could not be walked");
        return false;
    }
    if (now.size() != before.size() + 1) {
        TU::Fail("the take-up left %zu faucet items on the host, from %zu", now.size(), before.size());
        return false;
    }
    Settle();
    if (!GuestCounts(faucetsNow, itemsNow)) return false;
    if (faucetsNow != faucets - 1 || itemsNow != items + 1) {
        TU::Fail("the guest holds %d faucets and %d items, from %d and %d", faucetsNow, itemsNow, faucets, items);
        return false;
    }
    g_faucet = Laid{};
    facts = "the faucet is gone on both and one item stands for it on both";
    return true;
}

}  // namespace coop::dev::roll_drill::detail
