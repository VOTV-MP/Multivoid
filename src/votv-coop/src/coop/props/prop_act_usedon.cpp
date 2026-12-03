// coop/props/prop_act_usedon.cpp -- the used-on family (12): a client's held item used on a world prop that turns it into
// another, done by the host so the result is the host's and every player has it.
//
// 0.9.0n: a baking tray's playerUsedOn with `cookiedough` held runs lib.replaceProp(self, "bakingtray_raw", delete) and destroys
// the held dough; a bread mold's with `doughball` held spawns the `bmold_0` prop at its own transform and destroys the held dough
// and itself; a meatball's with a held prop named `french_sl` destroys the held fries and spawns `streamerbait` 50 cm above its
// centre of mass, and stays. On a client each result was born there alone (no player spawn verb authored it), while the tray's
// and the mold's destroy crossed: everyone else lost the item. Now a client's use is cancelled and asked of the host
// (coop/props/prop_act_families); granted, the client's replay destroys its own held item, as the game's verb does, and commits;
// at the commit the host spends the hold (coop/player/hand_spend) and makes the result on its copy, the gamemode's own spawn by
// row name or the library's replace, so the result and the end of the old prop reach every player. Game thread.

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <optional>
#include <string>

#include <wchar.h>

namespace coop::prop_act_usedon {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTray, "prop_act_usedon", L"prop_bakingtray_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowMold, "prop_act_usedon", L"prop_breadmold_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowMeatball, "prop_act_usedon", L"prop_meatball_C", L"playerUsedOn", Declared);
constexpr int kTagTray = 0x50555330, kTagMold = 0x50555331, kTagMeatball = 0x50555332;   // "PUS0".."PUS2"
constexpr const char* kDead =
    "a client's held item used on a baking tray, a bread mold or a meatball makes its result on that client alone";

// The conversions, by the verb's kind byte: the target's class, the held item's name the game asks for, and what the host makes.
enum Kind : uint8_t { kTray = 1, kMold = 2, kMeatball = 3 };
struct Conversion {
    const wchar_t* targetClass;
    const wchar_t* heldName;
    const char* what;
};
const Conversion kConversions[] = {
    {nullptr, nullptr, ""},
    {L"prop_bakingtray_C", L"cookiedough", "a baking tray filled with cookie dough"},
    {L"prop_breadmold_C", L"doughball", "a bread mold filled with dough"},
    {L"prop_meatball_C", L"french_sl", "a meatball with fries"},
};

bool SameName(const std::wstring& a, const wchar_t* b) { return ::_wcsicmp(a.c_str(), b) == 0; }
bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }
bool IsClass(void* o, const wchar_t* cls) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls); }
uint8_t KindOf(void* target) {
    for (uint8_t k = kTray; k <= kMeatball; ++k)
        if (IsClass(target, kConversions[k].targetClass)) return k;
    return 0;
}
bool KindByte(const PF::Verb& v, uint8_t& out) {
    for (size_t i = 1; i < sizeof(PF::Verb); ++i)
        if (v[i] != 0) return false;
    out = static_cast<uint8_t>(v[0]);
    return out >= kTray && out <= kMeatball;
}

// ---- the client's half ----

// Why a PRE let the game's own verb run on a shared copy, said once each per session.
bool g_unaskedSaid[3] = {};
sg::Verdict RunUnasked(int why) {
    static const char* const kText[] = {"the player's hold cannot be read", "the hold is not the hand view's actor",
                                        "the target's kind is not known"};
    if (!g_unaskedSaid[why]) {
        g_unaskedSaid[why] = true;
        UE_LOGW("prop_act: a client's held item on a shared tray, mold or meatball ran the game's own verb, unasked (%s)", kText[why]);
    }
    return sg::Verdict::Run;
}

sg::Verdict PreUsedOn(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const uint8_t kind = KindOf(c.object);
    if (!kind) return RunUnasked(2);
    void* const local = coop::players::Registry::Get().Local();
    std::wstring name;
    void* held = nullptr;
    if (!local || !ue_wrap::miner::ReadHold(local, name, held)) return RunUnasked(0);
    // Another held item does nothing in the game's verb: it runs as it would (nothing happens).
    if (!held || !SameName(name, kConversions[kind].heldName)) return sg::Verdict::Run;
    if (!coop::hand_item::IsLocalHandViewActor(held)) return RunUnasked(1);
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(kind);
    coop::hand_item::AnnounceHeldNow(*s, local, held);   // the hold goes ahead of the ask on the one ordered lane
    RQ::Ask(p, N::PropActFamily::UsedOn);
    return sg::Verdict::Cancel;
}

// The held item the replay destroyed, kept to its commit word.
ue_wrap::CachedObjRef g_replayHeld;

// The client's replay: its own held item destroyed, as the game's verb ends; the result is the host's to make.
bool RunUsedOn(void* target, void* local, const PF::Verb& verb) {
    uint8_t kind = 0;
    std::wstring name;
    void* held = nullptr;
    if (!KindByte(verb, kind) || KindOf(target) != kind || !ue_wrap::miner::ReadHold(local, name, held) || !held ||
        !SameName(name, kConversions[kind].heldName))
        return false;
    g_replayHeld.Set(held);
    return E::DestroyActor(held);
}

uint8_t SpentCommit(void*, const PF::Verb&) { return g_replayHeld.Alive() ? 0 : 1; }

// ---- the host's half ----

struct Judged {
    bool valid = false;
    uint8_t kind = 0;
    std::wstring cls;
};
Judged g_judged[N::kMaxPeers];

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    uint8_t kind = 0;
    if (!KindByte(req.verb, kind) || KindOf(target) != kind) return Tally::FitFamilyArg;
    coop::hand_item::ApplyOwedNow(session, slot);
    const std::wstring item = coop::hand_item::HeldItem(slot);
    const std::wstring cls = coop::hand_item::HeldClass(slot);
    if (cls.empty() || !SameName(item, kConversions[kind].heldName)) return Tally::FitFamilyHand;
    g_judged[slot] = Judged{true, kind, cls};
    return std::nullopt;
}

// The gamemode's own spawn of a prop row at `at`, as the spawn menu makes one: the host's, so it reaches every player.
void* SpawnRow(const wchar_t* row, const ue_wrap::FVector& at) {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* const fn = gamemode ? R::FindFunction(R::ClassOf(gamemode), L"spawnPropThroughGamemode") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const R::FName name = ue_wrap::fname_utils::StringToFName(row);
    const ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    if (!f.valid() || !f.SetRaw(L"prop", &name, sizeof(name)) || !f.SetRaw(L"InputPin", &xform, sizeof(xform)) ||
        !f.Set<int32_t>(L"Amount", 1) || !ue_wrap::Call(gamemode, f))
        return nullptr;
    return f.Get<void*>(L"actor ");
}

// A commit of 1: the hold spent, the result made on the host's copy and the old prop ended where the game ends it.
std::optional<Tally> Apply(uint8_t slot, void* target) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    if (KindOf(target) != j.kind) return Tally::FitFamilyRule;
    if (!coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return Tally::FitFamilyHand;
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
    void* made = nullptr;
    switch (j.kind) {
    case kTray:
        made = ue_wrap::bucket::ReplaceProp(target, L"bakingtray_raw", target);
        if (made) E::DestroyActor(target);
        break;
    case kMold:
        made = SpawnRow(L"bmold_0", at);
        if (made) E::DestroyActor(target);
        break;
    case kMeatball:
        made = SpawnRow(L"streamerbait", ue_wrap::FVector{at.X, at.Y, at.Z + 50.f});
        break;
    default: break;
    }
    UE_LOGI("prop_act: slot %u's use made %s on the host (ok=%d)", static_cast<unsigned>(slot), kConversions[j.kind].what,
            made ? 1 : 0);
    return made ? std::nullopt : std::optional<Tally>(Tally::FitFamilyUnread);
}

// An abort changed nothing on the asker's copy: its target stands as the host's does.
void NoteAborted(uint8_t, void*) {}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    for (bool& b : g_unaskedSaid) b = false;
    g_replayHeld.Set(nullptr);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowTray, kTagTray, &PreUsedOn, "dough on a baking tray", kDead},
                                 {kRowMold, kTagMold, &PreUsedOn, "dough on a bread mold", kDead},
                                 {kRowMeatball, kTagMeatball, &PreUsedOn, "fries on a meatball", kDead}};
const PF::Family kUsedOn = {
    static_cast<uint8_t>(N::PropActFamily::UsedOn), "used on", EL::ElementType::Prop, PF::Apply::AtCommit, kWatches, 3,
    &RunUsedOn, &SpentCommit, &Judge, nullptr, &Apply, &NoteAborted, &OnRelease, &OnPeerGone, &OnDisconnect};
const PF::Registrar kRegister(kUsedOn);

}  // namespace
}  // namespace coop::prop_act_usedon
