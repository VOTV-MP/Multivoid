// coop/dev/building_state_drill_rug_host.cpp -- the rug arm's host steps, and the verbs and reads the rug files share; see
// coop/dev/building_state_drill.h.
// Every act is the game's own call on the host; the host judges its own world first (an own act that did not work is
// INVALID), waits for the new piece's element row, and only then writes the words and the mark the client judges by.

#include "building_state_drill_detail.h"
#include "drill_turns.h"  // Text (src-local)

#include "coop/building/building_birth.h"
#include "coop/building/building_enrol.h"  // WalkLivePieces
#include "coop/dev/building_state_drill.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill::detail::rug {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace BS = coop::building_state;
namespace BB = coop::building_birth;
namespace OI = ue_wrap::object_index;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_identity;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;

constexpr const wchar_t* kPlainRollPath = L"/Game/objects/prop_rug.prop_rug_C";
constexpr const wchar_t* kCustomRollPath = L"/Game/objects/prop_rug_c.prop_rug_c_C";
constexpr uint8_t kActionLay = 4;   // a roll's action that lays it, and a rug's that opens its picker
constexpr uint8_t kActionTake = 7;  // a rug's take-up
constexpr float kAheadCm = 250.f;  // the rolls lie this far ahead of the host's player
constexpr float kLaneCm = 160.f;   // and each lane this far to the side of the one before
constexpr uint64_t kPeerBoundMs = 420000;  // a bound says INVALID, never a verdict
constexpr uint64_t kPollMs = 250;

// ---- what both sides read ----

void CollectRug(void* ctx, void* actor, void*) {
    if (BS::IsRugName(R::ClassNameOf(actor))) static_cast<std::vector<void*>*>(ctx)->push_back(actor);
}

struct RollWalk {
    void*               world;
    std::vector<void*>& out;
};

void CollectRoll(void* ctx, void* obj, int32_t) {
    auto& w = *static_cast<RollWalk*>(ctx);
    if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && WI::WorldOf(obj) == w.world) w.out.push_back(obj);
}

bool Int32At(void* obj, R::InstanceOffset& field, int32_t& out) {
    const int32_t off = obj ? field.Of(obj) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

bool NameAt(void* obj, R::InstanceOffset& field, std::wstring& out) {
    const int32_t off = obj ? field.Of(obj) : -1;
    if (off < 0) return false;
    out = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(obj) + off));
    return true;
}

bool WriteName(void* obj, const wchar_t* field, const std::wstring& value) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), field);
    if (off < 0) return false;
    const R::FName name = ue_wrap::fname_utils::StringToFName(value);
    std::memcpy(static_cast<uint8_t*>(obj) + off, &name, sizeof(name));
    return true;
}

// ---- the host's staging and acts (game thread) ----

// A point on the floor ahead of the host's player, `lane` to its side, a little above it.
bool FloorSpot(int lane, ue_wrap::FVector& at) {
    void* const player = coop::players::Registry::Get().Local();
    ue_wrap::FVector here;
    if (!player || !E::TryGetActorLocation(player, here)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(player);
    const float side = static_cast<float>(lane) * kLaneCm;
    const float x = here.X + fwd.X * kAheadCm - fwd.Y * side;
    const float y = here.Y + fwd.Y * kAheadCm + fwd.X * side;
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitStatDyn(player, {x, y, here.Z + 100.f}, {x, y, here.Z - 600.f}, &hit) || !hit.blocked)
        return false;
    at = {x, y, hit.point.Z + 15.f};
    return true;
}

// The rolls standing in the current world, a custom one being a child of the plain one's class; false when not walked.
bool Rolls(std::vector<void*>& out) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kPlainRollPath);
    if (!cls || !OI::IsSeeded() || OI::DrainAll() == SIZE_MAX || OI::Backlog() != 0) return false;
    RollWalk w{WI::CurrentWorld(), out};
    OI::ForEachInstanceOfKind(cls, &CollectRoll, &w);
    return true;
}

// The one of `now` that `before` does not hold; null when there is none.
void* NewOf(const std::vector<void*>& before, const std::vector<void*>& now) {
    for (void* a : now)
        if (std::find(before.begin(), before.end(), a) == before.end()) return a;
    return nullptr;
}

bool CallPick(void* rug, const wchar_t* name) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(rug), L"intComs_texturePickerApply"));
    if (!f.valid()) return false;
    f.Set<int32_t>(L"index", 0);
    f.Set<R::FName>(L"pickedfilename", ue_wrap::fname_utils::StringToFName(name));
    return ue_wrap::Call(rug, f);
}

// ---- the rug arm ----

enum class Phase : uint8_t { WaitClient, Rolls, Laid, R1Told, Picked, R2Told, Others, R3Told, Taken, R4Told, Capture,
                             Staged, Joined };

Phase    g_phase = Phase::WaitClient;
uint64_t g_phaseMs = 0;
uint64_t g_polledMs = 0;
int      g_captureSlot = 0;
int      g_laid = 0;            // which of A, B, C is told next
int      g_rugsBefore = 0;      // the counts before the client's own calls
int      g_rollsBefore = 0;

// The rolls A..E (A, B and D plain; C and E custom), the rugs A, B, C and D, and the rolls the take-ups made.
ue_wrap::CachedObjRef g_rolls[5], g_rugs[3], g_rugD, g_rollB, g_rollC;
uint32_t     g_rollEid[3] = {}, g_rugEid[3] = {};
std::wstring g_keyB, g_keyC;

void Enter(Phase p) {
    g_phase = p;
    g_phaseMs = coop::net::NowMs();
}

bool Bounded(uint64_t now, const char* what) {
    if (now - g_phaseMs < kPeerBoundMs) return false;
    End(Outcome::Invalid, "%s within %llu s", what, static_cast<unsigned long long>(kPeerBoundMs / 1000));
    return true;
}

bool ClientSaid(const char* base) {
    std::string text;
    return PS::Peek((std::string(base) + "-1").c_str(), text);
}

// The words beside a mark, written before it is sent, then the mark of `rug` as it stands.
bool SayRug(uint8_t step, uint32_t eid, void* rug, const std::string& words) {
    PS::Mark(SignalName(step, eid).c_str(), words);
    return SayMark(eid, MarkOf(step, rug));
}

// The words and the mark of a rug the host took up: the client holds no copy, and no piece carries its key.
bool SayGone(uint8_t step, uint32_t eid, const std::wstring& key, const std::string& words) {
    PS::Mark(SignalName(step, eid).c_str(), words);
    BS::Mark gone;
    gone.step = step;
    gone.present = false;
    gone.key = key;
    return SayMark(eid, gone);
}

void LayNext() {
    const int i = g_laid;
    ForgetSends();
    std::string why;
    void* const rug = LayOwn(g_rolls[i].Get(), i == 2, why);
    if (!rug) {
        End(Outcome::Invalid, "r1: the host's own lay of roll %d did not work: %s", i, why.c_str());
        return;
    }
    g_rugs[i].Set(rug);
    UE_LOGI("building-state: r1 laid rug %d", i);
    Enter(Phase::Laid);
}

// r3 is over on the client: its calls must have left the host's own world as it was. The client's word is a file and may
// outrun what it sent, so the counts are judged again once its first life is over (HostNoteCaptured). Then r4's take-up of B.
void JudgeHostUntouched() {
    if (!g_rolls[3].Get() || !g_rolls[4].Get() || !g_rugs[1].Get() || !g_rugs[2].Get() || CountRugs() != g_rugsBefore ||
        CountRolls() != g_rollsBefore) {
        End(Outcome::Fail, "r3: a client's own call changed the host's world: %d rugs and %d rolls, from %d and %d",
            CountRugs(), CountRolls(), g_rugsBefore, g_rollsBefore);
        return;
    }
    void* const rug = g_rugs[1].Get();
    g_keyB = ue_wrap::prop::GetInteractableKeyString(rug);
    ForgetSends();
    std::string why;
    void* const roll = TakeOwn(rug, why);
    if (!roll) {
        End(Outcome::Invalid, "r4: the host's own take-up did not work: %s", why.c_str());
        return;
    }
    g_rollB.Set(roll);
    UE_LOGI("building-state: r4 took up rug 1");
    Enter(Phase::Taken);
}

void SayJoin(uint32_t eidA, uint32_t eidD, uint32_t eidRollC) {
    void* const a = g_rugs[0].Get();
    void* const d = g_rugD.Get();
    const int rugs = CountRugs(), rolls = CountRolls();
    if (!a || !d || rugs < 0 || rolls < 0) {
        End(Outcome::Invalid, "r5: the host's first rug or new rug is gone before its mark, or its world could not be walked");
        return;
    }
    if (!SayRug(kStepJoinFirst, eidA, a, "0 " + FactsOf(a))) return;
    if (!SayGone(kStepJoinGone, 0, g_keyC, std::to_string(eidRollC))) return;  // taken up before this session: no id, only its key
    if (!SayRug(kStepJoinNew, eidD, d, "0 " + FactsOf(d) + " " + std::to_string(rugs) + " " + std::to_string(rolls))) return;
    Enter(Phase::Joined);
}

DWORD WINAPI AloneThread(LPVOID) {
    RunAlone();
    return 0;
}

}  // namespace

bool Rugs(std::vector<void*>& out) { return coop::building_enrol::WalkLivePieces(&CollectRug, &out); }

int CountRugs() {
    std::vector<void*> rugs;
    return Rugs(rugs) ? static_cast<int>(rugs.size()) : -1;
}

int CountRolls() {
    std::vector<void*> rolls;
    return Rolls(rolls) ? static_cast<int>(rolls.size()) : -1;
}

void* PropOf(uint32_t eid) {
    return eid ? coop::element::LiveActorOfType(static_cast<coop::element::ElementId>(eid), coop::element::ElementType::Prop)
               : nullptr;
}

bool CallAction(void* piece, uint8_t action) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(piece), L"actionOptionIndex"));
    if (!f.valid() || !f.Set<void*>(L"player", coop::players::Registry::Get().Local()) || !f.Set<uint8_t>(L"action", action))
        return false;
    return ue_wrap::Call(piece, f);
}

std::string HexOf(const std::wstring& name) {
    std::string hex;
    for (wchar_t c : name) {
        char unit[8];
        std::snprintf(unit, sizeof(unit), "%04x", static_cast<unsigned>(c));
        hex += unit;
    }
    return hex;
}

std::string FactsOf(void* rug) {
    static R::InstanceOffset sType(L"type"), sFilename(L"filename");
    int32_t type = 0;
    std::wstring file;
    const bool typed = Int32At(rug, sType, type);
    const bool named = NameAt(rug, sFilename, file);
    const std::string hex = HexOf(file);
    return Narrow(R::ClassNameOf(rug)) + " " + (typed ? std::to_string(type) : std::string("?")) + " " +
           (named && !hex.empty() ? hex : std::string("-"));
}

std::string FactsDiff(void* rug, const std::string& facts) {
    const std::string have = FactsOf(rug);
    std::istringstream a(have), b(facts);
    std::string aClass, aType, aFile, bClass, bType, bFile;
    a >> aClass >> aType >> aFile;
    b >> bClass >> bType >> bFile;
    // The plain rug's class may read back in either case, so the class is compared as the family compares it.
    if (BS::SameClassName(std::wstring(aClass.begin(), aClass.end()), std::wstring(bClass.begin(), bClass.end()).c_str()) &&
        aType == bType && aFile == bFile)
        return std::string();
    return "class, type and file '" + have + "' are not the host's '" + facts + "'";
}

std::string SignalName(uint8_t step, uint32_t eid) {
    return "bsd-rug-" + std::to_string(step) + "-" + std::to_string(eid);
}

bool ShowsCustomPictures() {
    if (coop::dev::rig_asset_folder::CustomContentRule() == 1) return true;
    End(Outcome::Invalid, "the game shows no custom pictures (start the host with new_game_rules=customContent=1)");
    return false;
}

void HostTick(coop::net::Session& session) {
    if (CurrentArm() == Arm::RugAlone) {
        static bool sStarted = false;
        if (!sStarted) {
            sStarted = true;
            if (HANDLE h = ::CreateThread(nullptr, 0, &AloneThread, nullptr, 0, nullptr)) ::CloseHandle(h);
            else End(Outcome::Invalid, "rug_alone: its thread did not start");
        }
        return;
    }
    const uint64_t now = coop::net::NowMs();
    if (g_phaseMs == 0) g_phaseMs = now;
    if (now - g_polledMs < kPollMs) return;
    g_polledMs = now;
    WatchSends();
    switch (g_phase) {
    case Phase::WaitClient:
        if (!session.IsSlotWorldReady(1) || !ClientSaid("bsd-ready")) {
            Bounded(now, "no word that the client's replay settled");
            return;
        }
        if (!ShowsCustomPictures()) return;
        g_rolls[0].Set(SpawnRoll(false, -1, 3, nullptr));
        g_rolls[1].Set(SpawnRoll(false, 0, 7, nullptr));
        g_rolls[2].Set(SpawnRoll(true, 1, 0, nullptr));
        if (!g_rolls[0].Get() || !g_rolls[1].Get() || !g_rolls[2].Get()) {
            End(Outcome::Invalid, "r1: the host could not stand its rolls on the floor");
            return;
        }
        UE_LOGI("building-state: r1 staged two plain rolls and a custom one");
        Enter(Phase::Rolls);
        return;
    case Phase::Rolls:
        for (int i = 0; i < 3; ++i) g_rollEid[i] = EidOf(g_rolls[i].Get());
        if (!g_rollEid[0] || !g_rollEid[1] || !g_rollEid[2]) {
            Bounded(now, "r1: a roll got no element id");
            return;
        }
        LayNext();
        return;
    case Phase::Laid: {
        void* const rug = g_rugs[g_laid].Get();
        g_rugEid[g_laid] = EidOf(rug);
        if (!g_rugEid[g_laid] || !HasSent(N::kBuildingStateBirth, g_rugEid[g_laid])) {
            Bounded(now, "r1: the lane sent no birth of the rug");
            return;
        }
        const std::string words = std::to_string(g_rollEid[g_laid]) + " " + FactsOf(rug);
        if (!SayRug(g_laid == 2 ? kStepLaidLast : kStepLaid, g_rugEid[g_laid], rug, words)) return;
        if (++g_laid < 3) LayNext();
        else Enter(Phase::R1Told);
        return;
    }
    case Phase::R1Told: {
        if (!ClientSaid("bsd-rugok1")) {
            Bounded(now, "r1: no word of the client judging the laid rugs");
            return;
        }
        void* const rug = g_rugs[2].Get();
        static R::InstanceOffset sFilename(L"filename");
        std::wstring file;
        ForgetSends();
        if (!rug || !CallPick(rug, kPickedName) || !NameAt(rug, sFilename, file) || file != kPickedName) {
            End(Outcome::Invalid, "r2: the host's own pick did not reach its rug");
            return;
        }
        UE_LOGI("building-state: r2 picked a picture for rug 2");
        Enter(Phase::Picked);
        return;
    }
    case Phase::Picked: {
        void* const rug = g_rugs[2].Get();
        if (!rug) {
            End(Outcome::Invalid, "r2: the host's painted rug is gone before its mark");
            return;
        }
        if (SayRug(kStepPicked, g_rugEid[2], rug, "0 " + FactsOf(rug))) Enter(Phase::R2Told);
        return;
    }
    case Phase::R2Told:
        if (!ClientSaid("bsd-rugok2")) {
            Bounded(now, "r2: no word of the client judging the picked picture");
            return;
        }
        g_rolls[3].Set(SpawnRoll(false, -2, 5, nullptr));
        g_rolls[4].Set(SpawnRoll(true, 2, 0, nullptr));
        if (!g_rolls[3].Get() || !g_rolls[4].Get()) {
            End(Outcome::Invalid, "r3: the host could not stand the two other rolls");
            return;
        }
        Enter(Phase::Others);
        return;
    case Phase::Others: {
        const uint32_t d = EidOf(g_rolls[3].Get()), e = EidOf(g_rolls[4].Get());
        if (!d || !e) {
            Bounded(now, "r3: a roll got no element id");
            return;
        }
        g_rugsBefore = CountRugs();
        g_rollsBefore = CountRolls();
        const std::string words = std::to_string(d) + " " + std::to_string(e) + " " + std::to_string(g_rugEid[1]) + " " +
                                  std::to_string(g_rugEid[2]);
        void* const b = g_rugs[1].Get();
        if (!b) {
            End(Outcome::Invalid, "r3: the host's rug to take up is gone before the client's calls");
            return;
        }
        if (SayRug(kStepRefuse, g_rugEid[1], b, words)) Enter(Phase::R3Told);
        return;
    }
    case Phase::R3Told:
        if (!ClientSaid("bsd-rugok3")) Bounded(now, "r3: no word of the client judging its own calls");
        else JudgeHostUntouched();
        return;
    case Phase::Taken: {
        const uint32_t roll = EidOf(g_rollB.Get());
        if (!roll || !HasSent(N::kBuildingStateDestroy, g_rugEid[1])) {
            Bounded(now, "r4: the lane sent no destroy of the rug taken up");
            return;
        }
        if (SayGone(kStepTaken, g_rugEid[1], g_keyB, std::to_string(roll))) Enter(Phase::R4Told);
        return;
    }
    case Phase::R4Told: {
        if (!ClientSaid("bsd-rugok4")) {
            Bounded(now, "r4: no word of the client judging the rug taken up");
            return;
        }
        void* const rug = g_rugs[0].Get();
        if (!rug) {
            End(Outcome::Invalid, "r4: the host's first rug is gone before the first life's end");
            return;
        }
        if (SayMark(g_rugEid[0], MarkOf(kStepLife1Done, rug))) {
            Enter(Phase::Capture);
            UE_LOGI("building-state: r1-r4 judged; waiting for the rejoined client's world cut");
        }
        return;
    }
    case Phase::Capture: Bounded(now, "r5: no world cut of a rejoining client"); return;
    case Phase::Staged: {
        // The last guest's leaving dropped the pieces' ids, so the first rug has a new one too.
        const uint32_t a = EidOf(g_rugs[0].Get()), d = EidOf(g_rugD.Get()), c = EidOf(g_rollC.Get());
        if (!nail::SlotReady(session, g_captureSlot) || !a || !d || !c) {
            Bounded(now, "r5: the rejoining client was never ready, or the host's pieces got no element id");
            return;
        }
        SayJoin(a, d, c);
        return;
    }
    case Phase::Joined: {
        std::string text;
        if (PS::Peek("bsd-rug-joined", text)) {
            End(Outcome::Pass, "the host's rugs are laid, painted and taken up on the client and after a rejoin, and a client's "
                               "own lay, take-up and picker are cancelled");
            return;
        }
        Bounded(now, "r5: no word of the rejoined client judging the marks");
        return;
    }
    }
}

// The join's cut is taken: the host takes up C and lays D, so the joiner's save holds C and no rug from D.
void HostNoteCaptured(int slot) {
    if (g_phase != Phase::Capture) return;  // the cuts of the first join are not the rejoin's
    // The first life's guest has left, so everything it sent has been served: one rug taken up is all that changed since r3.
    if (CountRugs() != g_rugsBefore - 1 || CountRolls() != g_rollsBefore + 1) {
        End(Outcome::Fail, "r3: after the client's first life the host's world holds %d rugs and %d rolls, expected %d and %d",
            CountRugs(), CountRolls(), g_rugsBefore - 1, g_rollsBefore + 1);
        return;
    }
    void* const c = g_rugs[2].Get();
    g_keyC = c ? ue_wrap::prop::GetInteractableKeyString(c) : std::wstring();
    std::string why;
    void* const roll = TakeOwn(c, why);
    void* const d = roll ? LayOwn(g_rolls[3].Get(), false, why) : nullptr;
    if (!d) {
        End(Outcome::Invalid, "r5: the host's own acts after slot %d's world cut did not work: %s", slot, why.c_str());
        return;
    }
    g_rollC.Set(roll);
    g_rugD.Set(d);
    g_captureSlot = slot;
    UE_LOGI("building-state: r5 took up rug 2 and laid another after slot %d's world cut", slot);
    Enter(Phase::Staged);
}

// A rug roll lying on the floor. A plain one gets the name `rug_<type>`, the one its type is read from; a custom one keeps
// its own name, and takes `picture` as its file name when one is given.
void* SpawnRoll(bool custom, int lane, int type, const wchar_t* picture) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(custom ? kCustomRollPath : kPlainRollPath);
    ue_wrap::FVector at;
    if (!cls || !FloorSpot(lane, at)) return nullptr;
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const roll = E::BeginDeferredSpawn(cls, at, rot, 1);
    if (!roll) return nullptr;
    if (!custom && !WriteName(roll, L"name", L"rug_" + std::to_wstring(type))) return nullptr;
    if (picture && !WriteName(roll, L"filename", picture)) return nullptr;
    return E::FinishDeferredSpawn(roll, at, rot) ? roll : nullptr;
}

// Both read what the act made off the world before and after it: the mod's own birth watch is off on a host with no guest.
void* LayOwn(void* roll, bool custom, std::string& why) {
    std::vector<void*> rugs, rolls, rugsNow, rollsNow;
    if (!roll || !Rugs(rugs) || !Rolls(rolls)) {
        why = "no roll, or the world could not be walked";
        return nullptr;
    }
    const bool ran = CallAction(roll, kActionLay), walked = Rugs(rugsNow) && Rolls(rollsNow);
    void* const rug = NewOf(rugs, rugsNow);
    if (!ran || !walked || !rug || R::IsLive(roll) ||
        !BS::SameClassName(R::ClassNameOf(rug), custom ? L"rug_c_C" : L"rug_C") || rugsNow.size() != rugs.size() + 1 ||
        rollsNow.size() + 1 != rolls.size()) {
        why = TU::Text("its lay ran=%d, made rug=%d, left the roll %d, and counts %zu rugs %zu rolls from %zu and %zu", ran ? 1 : 0,
                       rug ? 1 : 0, R::IsLive(roll) ? 1 : 0, rugsNow.size(), rollsNow.size(), rugs.size(), rolls.size());
        return nullptr;
    }
    return rug;
}

void* TakeOwn(void* rug, std::string& why) {
    std::vector<void*> rugs, rolls, rugsNow, rollsNow;
    if (!rug || !Rugs(rugs) || !Rolls(rolls)) {
        why = "no rug, or the world could not be walked";
        return nullptr;
    }
    const bool ran = CallAction(rug, kActionTake), walked = Rugs(rugsNow) && Rolls(rollsNow);
    void* const roll = NewOf(rolls, rollsNow);
    if (!ran || !walked || !roll || R::IsLive(rug) || rugsNow.size() + 1 != rugs.size() || rollsNow.size() != rolls.size() + 1) {
        why = TU::Text("its take-up ran=%d, made a roll=%d, left the rug %d, and counts %zu rugs %zu rolls from %zu and %zu",
                       ran ? 1 : 0, roll ? 1 : 0, R::IsLive(rug) ? 1 : 0, rugsNow.size(), rollsNow.size(), rugs.size(), rolls.size());
        return nullptr;
    }
    return roll;
}

}  // namespace coop::dev::building_state_drill::detail::rug
