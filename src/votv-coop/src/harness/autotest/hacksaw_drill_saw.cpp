// harness/autotest/hacksaw_drill_saw.cpp -- see harness/autotest/hacksaw_drill.h.

#include "hacksaw_drill.h"

#include "coop/dev/drill_hand.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_echo_suppress.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/engine/engine_physics.h"

#include <windows.h>

#include <cstdint>
#include <sstream>
#include <vector>

namespace harness::autotest::hacksaw_drill {
namespace {

namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const wchar_t* kDeskPath = L"/Game/objects/prop_container_desk.prop_container_desk_C";
constexpr const wchar_t* kDiscPath = L"/Game/objects/prop_floppyDisc_R.prop_floppyDisc_R_C";
constexpr float kNearCm = 400.f;
constexpr ULONGLONG kHopEveryMs = 100;
constexpr float kHopCmS = 40.f;   // a hop of under a centimetre: the desk stays under the saw's aim
constexpr float kNextTickSec = 0.001f;   // a cut this long is completed by one tick

void* g_saw = nullptr;  // the saw in this peer's hand, from TakeSaw to the cut

bool IsScrap(void* p) { return ue_wrap::prop::GetPropNameString(p).rfind(L"scrap_", 0) == 0; }

// The scraps within kNearCm of `at`. Game thread.
std::vector<void*> ScrapsAt(const ue_wrap::FVector& at) {
    std::vector<void*> found;
    for (void* p : R::FindObjectsByClass(L"prop_C")) {
        if (!R::IsLive(p) || !IsScrap(p)) continue;
        ue_wrap::FVector l{};
        if (!ue_wrap::engine::TryGetActorLocation(p, l)) continue;
        const float dx = l.X - at.X, dy = l.Y - at.Y, dz = l.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz <= kNearCm * kNearCm) found.push_back(p);
    }
    return found;
}

template <class T>
bool WriteField(void* obj, const wchar_t* name, const T& v) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return false;
    *reinterpret_cast<T*>(static_cast<uint8_t*>(obj) + off) = v;
    return true;
}

// A float of the saw's, or -1 when it does not read. Game thread.
float SawFloat(const wchar_t* name) {
    const int32_t off = g_saw && R::IsLive(g_saw) ? R::FindPropertyOffset(R::ClassOf(g_saw), name) : -1;
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const uint8_t*>(g_saw) + off) : -1.f;
}

// The saw's target, or null. Game thread.
void* SawTarget() {
    const int32_t off = g_saw && R::IsLive(g_saw) ? R::FindPropertyOffset(R::ClassOf(g_saw), L"sawingProp") : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(g_saw) + off) : nullptr;
}

// One parameterless bool function, read as the engine answers it: 1 or 0, -1 when it did not run, 2 when its answer did not
// read. Game thread.
int BoolCall(void* obj, const wchar_t* fnName) {
    void* fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fnName) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(obj, f)) return -1;
    bool v = false;
    for (const wchar_t* name : {L"ReturnValue", L"return"})
        if (f.GetRaw(name, &v, static_cast<int32_t>(sizeof(v)))) return v ? 1 : 0;
    return 2;
}

// The saw's start-of-cut gates as the Blueprint applies them to the prop it took (prop_hacksaw.cpp, the label after its
// target is set: simulating physics on the prop's StaticMesh, propData.heavy, processMat, isNotSawable), and whether its
// tick is on afterwards: a refused gate leaves the target set and the tick off. Said once, at the start. Game thread.
void LogStartGates(void* prop) {
    void* mesh = ue_wrap::prop::GetStaticMesh(prop);
    const int sim = mesh ? (ue_wrap::engine::IsComponentSimulatingPhysics(mesh) ? 1 : 0) : -1;
    ue_wrap::prop_gather::PropDataFlags pd{};
    const bool pdRead = ue_wrap::prop_gather::ReadPropData(prop, pd);
    UE_LOGI("hacksaw: the saw's start gates on this copy %p: StaticMesh %p simulating=%d (the BP needs 1), heavy=%d "
            "(read=%d, needs 1), processMat=%d (needs 1), isNotSawable=%d (needs 0); the saw's tick enabled afterwards=%d",
            prop, mesh, sim, pdRead && pd.heavy ? 1 : 0, pdRead ? 1 : 0, BoolCall(g_saw, L"processMat"),
            BoolCall(prop, L"isNotSawable"), BoolCall(g_saw, L"IsActorTickEnabled"));
}

// The inventory's own addObject, once the container's inventory has run its init (before that its arrays are not built).
bool PutIn(void* container, void* item) {
    if (!ue_wrap::container_inventory::InventoryInitialized(container)) return false;
    void* inv = ue_wrap::container_inventory::InventoryOf(container);
    void* fn = inv ? R::FindDispatchFunctionCached(R::ClassOf(inv), L"addObject") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"actor", item) || !f.Set<int32_t>(L"insertIndex1", -1) || !ue_wrap::Call(inv, f))
        return false;
    return f.Get<bool>(L"return");
}

}  // namespace

bool TakeSaw(bool client) {
    void* saw = nullptr;
    const bool held = fs::Wait("the saw in hand", 60, [&] {
        fs::OnGameThread([&] {
            void* me = coop::players::Registry::Get().Local();
            ue_wrap::engine::MainPlayerGrabState gs{};
            void* h = me && ue_wrap::engine::ReadMainPlayerGrabState(me, gs) ? gs.holdingActor : nullptr;
            if (h && R::IsLive(h) && R::ClassNameOf(h) == L"prop_hacksaw_C") saw = h;
            else coop::dev::drill_hand::TakeIntoHandNow(L"hacksaw", L"prop_hacksaw_C");
        });
        return saw != nullptr;
    });
    if (!held) return false;
    if (client && !fs::Wait("the hand lane's announce of the saw", 60, [] {
            bool a = false;
            fs::OnGameThread([&] { a = coop::hand_item::OwnAnnounced(L"prop_hacksaw_C"); });
            return a;
        }))
        return false;
    fs::OnGameThread([&] { g_saw = saw; });
    return true;
}

bool WaitMoving(const fs::Target& t) {
    return fs::Wait("the host's stream moves this peer's copy of the desk", 60, [&t] {
        bool parked = false;
        fs::OnGameThread([&] { parked = coop::prop_drive_stream::IsParked(fs::FindProp(t)); });
        return parked;
    });
}

bool KeepMoving(const fs::Target& t) {
    ULONGLONG last = 0;
    return fs::Wait("the client's cut of the moving desk", fs::kStepSec, [&] {
        bool gone = false;
        const ULONGLONG now = ::GetTickCount64();
        const bool hop = now - last >= kHopEveryMs;
        fs::OnGameThread([&] {
            void* prop = fs::FindProp(t);
            gone = prop == nullptr;
            void* mesh = prop && hop ? ue_wrap::prop::GetStaticMesh(prop) : nullptr;
            if (mesh) ue_wrap::engine::SetComponentLinearVelocity(mesh, 0.f, 0.f, kHopCmS);
        });
        if (hop) last = now;
        return gone;
    });
}

bool FireCut(const fs::Target& t, float seconds, bool moving) {
    bool started = false, took = false, runs = false, parked = false;
    fs::OnGameThread([&] {
        void* me = coop::players::Registry::Get().Local();
        void* prop = fs::FindProp(t);
        void* fn = g_saw && R::IsLive(g_saw) ? R::FindDispatchFunctionCached(R::ClassOf(g_saw), L"playerHandUse_LMB") : nullptr;
        ue_wrap::ParamFrame f(fn);
        parked = prop && coop::prop_drive_stream::IsParked(prop);
        if (moving && !parked) return;
        started = me && prop && fn && f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(g_saw, f);
        if (!started) return;
        // The saw's start of a cut, once its gates pass, sets `time` from the prop's volume and material (the Blueprint, at
        // the label after its gates): a drill sets the duration it wants after it.
        const float own = SawFloat(L"time");
        WriteField<float>(g_saw, L"time", seconds);
        UE_LOGI("hacksaw: the saw's use ran: its time after it is %.1f s (set to %.1f), sawingProp %p, complete %.2f, the "
                "host's stream moves the desk: %d", own, seconds, prop, SawFloat(L"complete"), parked ? 1 : 0);
        LogStartGates(prop);
        took = SawTarget() != nullptr;
        runs = BoolCall(g_saw, L"IsActorTickEnabled") == 1;
    });
    if (moving && !parked) {
        fs::Verdict(RV::Outcome::Invalid, "'%ls' came to rest before the cut", t.cls.c_str());
        return false;
    }
    if (!started) {
        fs::Verdict(RV::Outcome::Invalid, "the saw's playerHandUse_LMB did not run on '%ls'", t.cls.c_str());
        return false;
    }
    if (!took) {
        fs::Verdict(RV::Outcome::Invalid, "the saw's own gates took no target on '%ls'", t.cls.c_str());
        return false;
    }
    if (!runs) {
        fs::Verdict(parked ? RV::Outcome::Fail : RV::Outcome::Invalid, "the saw's own gates refused '%ls'%s (its tick stayed "
                    "off)", t.cls.c_str(), parked ? " while the host's stream moves it" : "");
        return false;
    }
    return true;
}

bool StartCut(const fs::Target& t, bool moving) { return fs::AimAt(t) && FireCut(t, kCutSec, moving); }

float SawFloatNow(const wchar_t* name) {
    float v = -1.f;
    fs::OnGameThread([&] { v = SawFloat(name); });
    return v;
}

bool SawEndedHere() { return g_saw && R::IsLive(g_saw) && SawTarget() == nullptr; }

bool SawEnded() {
    bool ended = false;
    fs::OnGameThread([&] { ended = SawEndedHere(); });
    return ended;
}

void CompleteOnNextTick() {
    if (g_saw && R::IsLive(g_saw) && SawTarget()) WriteField<float>(g_saw, L"time", kNextTickSec);
}

int ScrapsNotMirroredHere() {
    int n = 0;
    for (void* p : R::FindObjectsByClass(L"prop_C")) {
        if (!R::IsLive(p) || !IsScrap(p)) continue;
        const coop::element::Element* el =
            coop::element::Registry::Get().Get(coop::element::Registry::Get().EidForActor(p));
        if (!el || !el->IsMirror()) ++n;
    }
    return n;
}

int TickEnabled() {
    int on = -1;
    fs::OnGameThread([&] { on = BoolCall(g_saw, L"IsActorTickEnabled"); });
    return on;
}

bool SpawnDesk(fs::Target& t, int slot) {
    if (!fs::SpawnInFront(slot, kDeskPath, t)) return false;
    int put = 0;
    return fs::Wait("the desk's inventory up and filled", 60, [&] {
        fs::OnGameThread([&] {
            void* desk = fs::FindProp(t);
            for (; put < 2 && desk && ue_wrap::container_inventory::InventoryInitialized(desk); ++put) {
                ue_wrap::FVector p{};
                ue_wrap::engine::TryGetActorLocation(desk, p);
                void* cls = ue_wrap::asset_load::LoadObjectByPath(kDiscPath);
                void* disc = cls ? ue_wrap::engine::SpawnActor(cls, {p.X, p.Y, p.Z + 60.f + 20.f * static_cast<float>(put)}) : nullptr;
                const bool in = disc && PutIn(desk, disc);
                if (disc) ue_wrap::engine::DestroyActor(disc);
                if (!in) break;
            }
        });
        return put == 2;
    });
}

std::string Show(const Reading& r) { return std::to_string(r.scrap) + " " + std::to_string(r.others); }

bool Parse(const std::string& s, Reading& r) {
    std::istringstream in(s);
    return static_cast<bool>(in >> r.scrap >> r.others);
}

int ScrapNear(const ue_wrap::FVector& at) {
    int n = 0;
    fs::OnGameThread([&] { n = static_cast<int>(ScrapsAt(at).size()); });
    return n;
}

int GuestBornScrapNear(const ue_wrap::FVector& at) {
    int n = 0;
    fs::OnGameThread([&] {
        for (void* p : ScrapsAt(at))
            if (coop::element::Registry::IsLocalId(coop::element::Registry::Get().EidForActor(p))) ++n;
    });
    return n;
}

// A nearest-walk per prop, so a handful of walks.
int OthersNear(const fs::Target& t) {
    int n = 0;
    fs::OnGameThread([&] {
        std::vector<void*> seen;
        for (int i = 0; i < 40; ++i) {
            const ue_wrap::prop::NearestResult r =
                ue_wrap::prop::FindNearest(t.at, false, nullptr, nullptr, {seen.data(), seen.size()});
            if (!r.prop || r.dist > kNearCm) break;
            seen.push_back(r.prop);
            // What a hand shows (this peer's held item, the mirrors of the others') is no spill, and a hand fills
            // between a count and its reading.
            if (r.keyString == t.key || IsScrap(r.prop) || coop::hand_item::IsHandAxisActor(r.prop)) continue;
            ++n;
        }
    });
    return n;
}

bool Watch(const char* me, const fs::Target& t, const Reading& before, void* copy, const Reading* want, Reading& out) {
    bool byWire = true;
    if (!fs::Wait("the prop gone", fs::kStepSec, [&] {
            bool gone = false;
            fs::OnGameThread([&] {
                gone = fs::FindProp(t) == nullptr;
                if (gone && copy) byWire = coop::prop_echo_suppress::IsIncomingDestroy(copy);
            });
            return gone;
        }))
        return false;
    if (!byWire) {
        fs::Verdict(RV::Outcome::Fail, "this peer's copy of '%ls' went by its own act, not by the host's destroy", t.cls.c_str());
        return false;
    }
    if (!want) {
        // The host makes a cut in one game-thread call (the scraps, `broken`, the destroy): with the prop gone the counts
        // are final, so a short one is the answer.
        out.scrap = ScrapNear(t.at) - before.scrap;
        out.others = OthersNear(t) - before.others;
        if (out.scrap < 1 || out.others < 2) {
            fs::Verdict(RV::Outcome::Fail, "the cut of '%ls' left %d scrap and %d other props, where it owes a scrap and the two "
                        "discs", t.cls.c_str(), out.scrap, out.others);
            return false;
        }
    } else if (!fs::Wait("the scrap and the spill settled", fs::kStepSec, [&] {
            out.scrap = ScrapNear(t.at) - before.scrap;
            out.others = OthersNear(t) - before.others;
            return out.scrap >= want->scrap && out.others >= want->others;
        }))
        return false;
    UE_LOGI("hacksaw: %hs the prop is gone, new within %.0f m: scrap %d, other props %d", me, kNearCm / 100.f, out.scrap,
            out.others);
    return true;
}

}  // namespace harness::autotest::hacksaw_drill
