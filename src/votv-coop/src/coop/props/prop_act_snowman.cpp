// coop/props/prop_act_snowman.cpp -- a snowman is one for every player: its growth, its decorations and its break are the host's.
//
// 0.9.0n. A snowman (snowman_C) is a world actor. Its `stage` (0..2, the body's mesh) and six decorations are shown by its `upd`.
// It grows when a rolling snowball at least twice its scale hits its body (stage + 1, the snowball destroyed), takes a held rock,
// stick, cucumber or tin hat by playerUsedOn at stage 2 (its updDelete destroys the held item and, with all six on, pays the
// achievement), and its `broken` throws its parts as props. On a guest each of those ran on its own copy alone. Now:
//   - the host's `upd` tells the look (stage and decorations) to every player; a joiner gets every snowman's in its snapshot.
//   - a guest's hit of a shared snowball on its copy, its use of a held item on it, and its `broken` by its own blow are asked
//     (HostRun). The host checks its own copy (the stage, the snowball's size and place, its record of the asker's hand, a free
//     decoration), writes the result and runs `upd`, or runs `broken` and destroys the snowman; the parts are the host's births.
//     A granted decoration ends the item asked with, in hand, pocket or put down since, and with all six on pays the asker
//     the achievement. A decoration or a body break is held to the act lane's reach, a break by a prop the asker authors to
//     a container's (container_break). A refused break gets the snowman's birth again, the copy having gone with it; one
//     that could not be asked has the asker bear its copy again.
// A snowman of no element id is that player's own and runs the game's verbs. Game thread.

#include "coop/props/prop_act_snowman.h"

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_break.h"         // Authors, BreakReach
#include "coop/props/container_writer_watch.h"  // TakeObjInFlight
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_key_index.h"          // Resolve: an item put down between an ask and its answer
#include "coop/props/prop_syncer_host.h"        // kSyncerDistanceCm: the widest reach a break has
#include "coop/props/remote_prop.h"  // IsOwnedHere: a prop this player holds or threw
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/profile.h"  // ProgressAchievement
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <wchar.h>

namespace coop::prop_act_snowman {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
namespace GT = ue_wrap::game_thread;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUpd, "prop_act_snowman", L"snowman_C", L"upd", Declared);
UE_FACT_FN(kRowUsedOn, "prop_act_snowman", L"snowman_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowBroken, "prop_act_snowman", L"snowman_C", L"broken", Declared);
UE_FACT_FN(kRowHit, "prop_act_snowman", L"snowman_C",
           L"BndEvt__snowman_body_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowImpact, "prop_act_snowman", L"snowman_C", L"impactDamageCPP", Declared);
constexpr int kTagUpd = 0x534E4D31, kTagUsedOn = 0x534E4D32, kTagBroken = 0x534E4D33, kTagHit = 0x534E4D34;   // "SNM1".."SNM4"
constexpr int kTagImpact = 0x534E4D35;   // "SNM5"

constexpr const wchar_t* kSnowman = L"snowman_C";
constexpr const wchar_t* kRoll = L"prop_snowballRoll_C";
constexpr uint8_t kOpGrow = 1, kOpDecorate = 2, kOpBreak = 3;
constexpr uint8_t kLookKind = 25;   // the look's state kind
constexpr int32_t kTopStage = 2;
constexpr float kRollReachUU = 600.0f;   // how far the host's copy of the snowball may stand from the snowman at a growth
constexpr float kGrowReachUU = 5000.0f;  // how far a growth's asker, whose snowball rolled ahead of it, may stand
constexpr const char* kDead = "a guest's growth, decoration or break of a shared snowman stays on its own copy";

// The decorations, by bit: the field each is, and the held item's row name that puts it on (a rock is the buttons and then
// the face, a stick the right arm and then the left, as playerUsedOn takes them).
struct Deco {
    const wchar_t* field;
    const wchar_t* item;
};
constexpr Deco kDecos[] = {{L"has_hat", L"tinhat"},    {L"has_nose", L"cucumber"}, {L"has_stickr", L"stick"},
                           {L"has_stickl", L"stick"},  {L"has_buttons", L"rock"},  {L"has_face", L"rock"}};
constexpr uint8_t kDecoCount = 6;
constexpr uint8_t kAllDecos = (1u << kDecoCount) - 1u;

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowman_ask_off);
    return s;
}

bool StandingOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowman_standing_off);
    return s;
}

bool SpentKept() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowman_spent_kept);
    return s;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

int32_t StageOf(void* snowman) {
    const int32_t* const s = K::IntAt(snowman, L"stage");
    return s ? *s : -1;
}

uint8_t DecoBits(void* snowman) {
    uint8_t bits = 0;
    for (uint8_t i = 0; i < kDecoCount; ++i)
        if (K::GetBool(snowman, kDecos[i].field)) bits = static_cast<uint8_t>(bits | (1u << i));
    return bits;
}

// The decoration a held item of row `item` puts on now (playerUsedOn's order), or -1 for none: an item it does not take, or
// both of its places taken.
int FreeDeco(void* snowman, const std::wstring& item) {
    for (uint8_t i = 0; i < kDecoCount; ++i)
        if (::_wcsicmp(item.c_str(), kDecos[i].item) == 0 && !K::GetBool(snowman, kDecos[i].field)) return i;
    return -1;
}

// playerUsedOn's growth test: the snowball is at least twice the snowman's scale and the snowman not yet at its top.
bool Grows(void* snowman, void* roll) {
    if (!K::IsKind(roll, kRoll) || StageOf(snowman) < 0 || StageOf(snowman) >= kTopStage) return false;
    return E::GetActorScale3D(roll).X >= E::GetActorScale3D(snowman).X * 2.0f;
}

bool IsHostSnowman(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && !el->IsMirror() && el->GetType() == EL::ElementType::WorldActor;
}

// ---- the guest's half ----

// The items this client's decoration asks carried, oldest first, as the answers come.
struct AskedDeco {
    uint32_t eid = 0;
    uint8_t kind = 0;
    std::wstring key;               // the item's prop key, empty for none
    ue_wrap::CachedObjRef held;     // the item in the hand at the ask
};
std::vector<AskedDeco> g_askedDecos;
// The snowmen whose growth is asked and not yet answered, by when: an ask whose answer never came may be made again.
std::unordered_map<uint32_t, uint64_t> g_growAsked;
constexpr uint64_t kGrowAgainMs = 10000;

bool Shared(void* snowman, EL::ElementId& eid) {
    return K::IsClient() && !AskOff() && PF::SharedTarget(snowman, EL::ElementType::WorldActor, eid);
}

// A bigger shared snowball's hit of the copy's body: asked once until answered, and the copy's own growth never runs.
sg::Verdict PreHit(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!Shared(c.object, eid)) return sg::Verdict::Run;
    void* const roll = K::ObjectParam(c, L"OtherActor");
    const uint32_t rollEid = Grows(c.object, roll) ? EidOf(roll) : 0u;
    if (!rollEid) return sg::Verdict::Cancel;
    const uint64_t now = N::NowMs();
    const auto asked = g_growAsked.find(static_cast<uint32_t>(eid));
    if (asked != g_growAsked.end() && now - asked->second < kGrowAgainMs) return sg::Verdict::Cancel;
    if (K::Ask(c.object, EL::ElementType::WorldActor, N::PropActFamily::Snowman, kOpGrow, &rollEid, sizeof(rollEid)))
        g_growAsked[static_cast<uint32_t>(eid)] = now;
    return sg::Verdict::Cancel;
}

// A held item used on the copy: asked with the item's row, after the hand lane's announce of the hold, on the one ordered lane.
sg::Verdict PreUsedOn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!Shared(c.object, eid)) return sg::Verdict::Run;
    N::Session* const s = K::Linked();
    void* const local = coop::players::Registry::Get().Local();
    std::wstring name;
    void* held = nullptr;
    if (!s || !local || !ue_wrap::miner::ReadHold(local, name, held) || !held || !coop::hand_item::IsLocalHandViewActor(held))
        return sg::Verdict::Run;   // nothing held: the game's own hint
    uint8_t kind = 0;
    for (uint8_t i = 0; i < kDecoCount && !kind; ++i)
        if (::_wcsicmp(name.c_str(), kDecos[i].item) == 0) kind = static_cast<uint8_t>(i + 1);
    if (!kind) return sg::Verdict::Run;   // an item it does not take: nothing happens
    coop::hand_item::AnnounceHeldNow(*s, local, held);
    if (K::Ask(c.object, EL::ElementType::WorldActor, N::PropActFamily::Snowman, kOpDecorate, &kind, 1)) {
        std::wstring key = ue_wrap::prop::GetKeyString(held);
        AskedDeco a{static_cast<uint32_t>(eid), kind, key == L"None" ? std::wstring() : std::move(key), {}};
        a.held.Set(held);
        g_askedDecos.push_back(std::move(a));
    }
    return sg::Verdict::Cancel;
}

// What struck the copy: the impact component's `broken` comes from its ubergraph, whose event frame keeps the striker.
void* StrikerOf(const sg::Call& c) {
    static void* sUber = nullptr;
    static int32_t sOff = -1;
    if (!c.callerFunction || !c.callerLocals) return nullptr;
    if (c.callerFunction != sUber) {
        if (!R::NameStartsWith(R::NameOf(c.callerFunction), L"ExecuteUbergraph_comp_physicsImpact")) return nullptr;
        sUber = c.callerFunction;
        sOff = R::FindPropertyOffset(sUber, L"K2Node_Event_actor");
    }
    void* a = nullptr;
    if (sOff >= 0) std::memcpy(&a, c.callerLocals + sOff, sizeof(a));
    return a;
}

// This player's own blow: its body, or a prop it holds or threw.
bool OwnBlow(void* striker) {
    return striker && (striker == coop::players::Registry::Get().Local() || coop::remote_prop::IsOwnedHere(striker));
}

// A blow on the copy that is not this player's is this machine's physics alone: it neither wears the copy down nor ends it
// (the impact component destroys its owner at a break), and the host's own snowman takes the host's.
sg::Verdict PreImpact(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!Shared(c.object, eid) || OwnBlow(K::ObjectParam(c, L"actor"))) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

bool ReadLook(void* actor, uint8_t* buf, uint8_t& len);              // the look, below
bool WriteLook(void* actor, const uint8_t* buf, uint8_t len, bool join);

// CLIENT: a break that could not be asked. The impact component destroys the copy all the same and the host never hears of
// the blow, so the copy is born again here, with its look, as the host's answer to a refused one would bring it.
void BearAgain(void* copy, EL::ElementId eid) {
    N::WorldActorSpawnPayload birth{};
    for (const wchar_t* c = kSnowman; *c; ++c) birth.className.data[birth.className.len++] = static_cast<char>(*c);
    birth.elementId = static_cast<uint32_t>(eid);
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    uint8_t look[2]{};
    uint8_t len = 0;
    if (!E::TryGetActorLocation(copy, at) || !E::TryGetActorRotation(copy, turn) || !ReadLook(copy, look, len)) {
        UE_LOGW("prop_act_snowman: CLIENT the break of eid %u was not asked and its copy does not read -- it is gone here",
                birth.elementId);
        return;
    }
    const ue_wrap::FVector scale = E::GetActorScale3D(copy);
    birth.locX = at.X; birth.locY = at.Y; birth.locZ = at.Z;
    birth.rotPitch = turn.Pitch; birth.rotYaw = turn.Yaw; birth.rotRoll = turn.Roll;
    birth.scaleX = scale.X; birth.scaleY = scale.Y; birth.scaleZ = scale.Z;
    const uint8_t stage = look[0], bits = look[1];
    GT::Post([birth, stage, bits] {   // after the component's destroy
        if (!K::IsClient()) return;
        coop::world_actor_sync::OnWorldActorSpawn(birth);
        const uint8_t shown[2] = {stage, bits};
        if (void* const man = EL::LiveActorOfType(static_cast<EL::ElementId>(birth.elementId), EL::ElementType::WorldActor))
            WriteLook(man, shown, sizeof(shown), false);
    });
}

// The copy broken by this player's own blow is asked; any other is not.
sg::Verdict PreBroken(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!Shared(c.object, eid)) return sg::Verdict::Run;
    void* const striker = StrikerOf(c);
    if (OwnBlow(striker)) {
        // A blow by a prop names it: the host judges that break's reach by who authors the prop.
        const uint32_t by = striker == coop::players::Registry::Get().Local() ? 0u : EidOf(striker);
        if (!K::Ask(c.object, EL::ElementType::WorldActor, N::PropActFamily::Snowman, kOpBreak, &by, sizeof(by)))
            BearAgain(c.object, eid);
    } else {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGI("prop_act_snowman: CLIENT a blow not of this player's broke a copy -- not asked, the host's snowman "
                    "takes its own (said once)");
        }
    }
    return sg::Verdict::Cancel;
}

// The item a granted decoration spent, ended where it is now: in the hand, in the pocket's record, or in the world.
void EndItem(const AskedDeco& a) {
    void* const hand = coop::hand_item::LocalHandActor();
    if (hand && (hand == a.held.Get() || (!a.key.empty() && ue_wrap::prop::GetKeyString(hand) == a.key))) {
        E::DestroyActor(hand);   // the game's updDelete ends the held item; the host spent the hold
        return;
    }
    if (SpentKept()) return;   // [dev] red: only the item still in the hand ends
    if (!a.key.empty() && ue_wrap::inventory::TakeByKey(a.key)) {
        coop::props::container_writer_watch::TakeObjInFlight();   // a take with no spawn: the extract latch is not for it
        return;
    }
    void* loose = nullptr;
    if (!a.key.empty() && coop::prop_key_index::Resolve(a.key, &loose) == coop::prop_key_index::Read::Hit) {
        E::DestroyActor(loose);   // put down since the ask: this end crosses to the host as any prop this player destroys
        return;
    }
    UE_LOGW("prop_act_snowman: CLIENT the item the snowman took is not in the hand, the pocket or the world -- it stays");
}

// [dev] The drill's hold of one decoration's answer.
struct HeldAnswer {
    uint32_t eid = 0;
    PF::Verb verb{};
    bool granted = false;
};
bool g_holdAnswer = false;
std::optional<HeldAnswer> g_heldAnswer;

void OnReply(uint32_t eid, const PF::Verb& verb, bool granted) {
    if (g_holdAnswer && static_cast<uint8_t>(verb[0]) == kOpDecorate) {
        g_holdAnswer = false;
        HeldAnswer held{eid, {}, granted};
        std::memcpy(held.verb, verb, sizeof(held.verb));
        g_heldAnswer = held;
        return;
    }
    K::OnReply(eid, verb, granted);
    const uint8_t op = static_cast<uint8_t>(verb[0]);
    if (op == kOpGrow) g_growAsked.erase(eid);
    if (op != kOpDecorate) return;
    const uint8_t kind = static_cast<uint8_t>(verb[1]);
    const auto it = std::find_if(g_askedDecos.begin(), g_askedDecos.end(),
                                 [&](const AskedDeco& a) { return a.eid == eid && a.kind == kind; });
    if (it == g_askedDecos.end()) return;
    const AskedDeco asked = std::move(*it);
    g_askedDecos.erase(it);
    if (!granted) return;
    EndItem(asked);
    if (void* const local = coop::players::Registry::Get().Local()) K::Play2D(local, L"foot_snow_cue", 1.0f, 1.5f);
    void* const copy = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
    if (copy && DecoBits(copy) == kAllDecos) ue_wrap::profile::ProgressAchievement(L"snowman");   // the look came before this answer
}

// ---- the host's half ----

// HOST: the snowman's upd follows each change of its look (a growth, a decoration, its load): every peer is told.
void PostUpd(const sg::Call& c) {
    if (K::IsHost() && IsHostSnowman(c.object)) coop::prop_act_state::Changed(c.object, kLookKind);
}

std::unordered_set<uint32_t> g_broken;   // HOST: the snowmen a guest broke, so a second ask throws no second set of parts

bool g_standingEnrolled = false;         // HOST: the snowmen from before the session were enrolled

bool Reaches(N::Session& session, uint8_t slot, void* snowman, float reach) {
    return static_cast<bool>(EL::IntentTarget::ForClientIntent(session, slot, reach).Authorize(snowman));
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!K::IsKind(target, kSnowman)) return Tally::FitFamilyArg;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == kOpGrow) {
        uint32_t rollEid = 0;
        std::memcpy(&rollEid, req.verb + 1, sizeof(rollEid));
        if (!K::ZeroFrom(req.verb, 1 + sizeof(rollEid))) return Tally::FitFamilyArg;
        void* const roll = EL::LiveActorOfType(static_cast<EL::ElementId>(rollEid), EL::ElementType::Prop);
        if (!Grows(target, roll)) return Tally::FitFamilyRule;
        ue_wrap::FVector a{}, b{};
        if (!E::TryGetActorLocation(target, a) || !E::TryGetActorLocation(roll, b)) return Tally::FitFamilyUnread;
        const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
        if (dx * dx + dy * dy + dz * dz > kRollReachUU * kRollReachUU || !Reaches(session, slot, target, kGrowReachUU))
            return Tally::FitFamilyRule;
    } else if (op == kOpDecorate) {
        const uint8_t kind = static_cast<uint8_t>(req.verb[1]);
        if (kind < 1 || kind > kDecoCount || !K::ZeroFrom(req.verb, 2)) return Tally::FitFamilyArg;
        if (StageOf(target) < kTopStage) return Tally::FitFamilyRule;
        coop::hand_item::ApplyOwedNow(session, slot);
        const std::wstring item = coop::hand_item::HeldItem(slot);
        if (coop::hand_item::HeldClass(slot).empty() || ::_wcsicmp(item.c_str(), kDecos[kind - 1].item) != 0)
            return Tally::FitFamilyHand;
        if (FreeDeco(target, item) < 0 || !Reaches(session, slot, target, coop::prop_act_judge::kActReachUU))
            return Tally::FitFamilyRule;
    } else if (op == kOpBreak) {
        uint32_t by = 0;
        std::memcpy(&by, req.verb + 1, sizeof(by));
        if (!K::ZeroFrom(req.verb, 1 + sizeof(by))) return Tally::FitFamilyArg;
        if (g_broken.count(EidOf(target))) return Tally::FitFamilyRule;
        void* const thrown = by ? EL::LiveActorOfType(static_cast<EL::ElementId>(by), EL::ElementType::Prop) : nullptr;
        const bool authored = thrown && coop::props::container_break::Authors(thrown, slot);
        if (!Reaches(session, slot, target,
                     authored ? coop::props::container_break::BreakReach(thrown, slot) : coop::prop_act_judge::kActReachUU))
            return Tally::FitFamilyRule;
    } else {
        return Tally::FitFamilyArg;
    }
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Snowman), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    const uint32_t eid = EidOf(target);
    if (op == kOpGrow) {
        uint32_t rollEid = 0;
        std::memcpy(&rollEid, req.verb + 1, sizeof(rollEid));
        void* const roll = EL::LiveActorOfType(static_cast<EL::ElementId>(rollEid), EL::ElementType::Prop);
        int32_t* const stage = K::IntAt(target, L"stage");
        if (!stage || !Grows(target, roll)) return false;
        ++*stage;
        CC::CallParamlessNamed(target, L"upd");   // its POST tells every peer
        E::DestroyActor(roll);
        UE_LOGI("prop_act_snowman: HOST slot %u's snowball grew eid %u to stage %d", static_cast<unsigned>(slot), eid, *stage);
        return true;
    }
    if (op == kOpDecorate) {
        const std::wstring item = coop::hand_item::HeldItem(slot);
        const int deco = FreeDeco(target, item);
        if (deco < 0 || !coop::hand_spend::Spend(slot, coop::hand_item::HeldClass(slot).c_str(), 1)) return false;
        K::SetBool(target, kDecos[deco].field, true);
        CC::CallParamlessNamed(target, L"upd");
        UE_LOGI("prop_act_snowman: HOST slot %u's %ls put %ls on eid %u", static_cast<unsigned>(slot), item.c_str(),
                kDecos[deco].field, eid);
        return true;
    }
    g_broken.insert(eid);
    CC::CallParamlessNamed(target, L"broken");   // its parts are host births; the snowman's end is the host's destroy
    E::DestroyActor(target);
    UE_LOGI("prop_act_snowman: HOST slot %u's break of eid %u ran", static_cast<unsigned>(slot), eid);
    return true;
}

// HOST: a refused break leaves its asker without the snowman, which its game's impact component destroyed: the birth and
// the look go to it again.
void OnRefused(uint8_t slot, const N::PropActRequestPayload& req, uint8_t /*reason*/) {
    if (static_cast<uint8_t>(req.verb[0]) != kOpBreak) return;
    void* const man = EL::LiveActorOfType(static_cast<EL::ElementId>(req.eid), EL::ElementType::WorldActor);
    if (man && K::IsKind(man, kSnowman) && coop::world_actor_sync::SendBirthToSlot(req.eid, slot))
        coop::prop_act_state::SendStateTo(slot, man, kLookKind);
}

void OnDisconnect() {
    g_standingEnrolled = false;
    g_broken.clear();
    g_growAsked.clear();
    g_askedDecos.clear();
    g_holdAnswer = false;
    g_heldAnswer.reset();
}

// ---- the look: two bytes, the stage and the decorations' bits ----

bool ReadLook(void* actor, uint8_t* buf, uint8_t& len) {
    const int32_t stage = StageOf(actor);
    if (stage < 0 || stage > kTopStage) return false;
    buf[0] = static_cast<uint8_t>(stage);
    buf[1] = DecoBits(actor);
    len = 2;
    return true;
}

// CLIENT: the host's look onto this copy, shown by its own upd.
bool WriteLook(void* actor, const uint8_t* buf, uint8_t len, bool /*join*/) {
    int32_t* const stage = K::IntAt(actor, L"stage");
    if (len != 2 || !stage || !K::IsKind(actor, kSnowman)) return false;
    *stage = buf[0];
    for (uint8_t i = 0; i < kDecoCount; ++i) K::SetBool(actor, kDecos[i].field, (buf[1] >> i) & 1u);
    const bool ok = CC::CallParamlessNamed(actor, L"upd");
    UE_LOGI("prop_act_snowman: CLIENT eid %u shows stage %u, decorations 0x%02x", EidOf(actor), buf[0], buf[1]);
    return ok;
}

bool ValidLook(const uint8_t* buf, uint8_t len) { return len == 2 && buf[0] <= kTopStage && buf[1] <= kAllDecos; }

void SnapshotLook(void (*emit)(void* ctx, void* actor), void* ctx) {
    std::vector<EL::Registry::ActorIdPair> actors;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::WorldActor, actors);
    for (const EL::Registry::ActorIdPair& p : actors)
        if (p.actor && !p.mirror && K::IsKind(p.actor, kSnowman)) emit(ctx, p.actor);
}

// ---- the registry's entries ----

const PF::WatchDef kWatches[] = {{kRowHit, kTagHit, &PreHit, "snowball on a snowman", kDead},
                                 {kRowUsedOn, kTagUsedOn, &PreUsedOn, "an item on a snowman", kDead},
                                 {kRowBroken, kTagBroken, &PreBroken, "snowman break", kDead},
                                 {kRowImpact, kTagImpact, &PreImpact, "a blow on a snowman", kDead},
                                 {kRowUpd, kTagUpd, nullptr, "snowman look", kDead, &PostUpd}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Snowman),
    .name = "snowman",
    .target = EL::ElementType::WorldActor,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .serveBudget = {4.0f, 2.0f},   // the judge's own pace: a faster ask waits in the queue and is not refused
    .applyHostRun = &ApplyHostRun,
    .reachUU = coop::prop_syncer_host::kSyncerDistanceCm,   // the widest, a thrown break's: the judge holds each op to its own
    .ignoresHold = true,
    .onReply = &OnReply,
    .onRefused = &OnRefused,
};
const PF::Registrar kRegister(kFamily);

const PF::Family kLookFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::SnowmanLook),
    .name = "snowman look",
    .target = EL::ElementType::WorldActor,
    .apply = PF::Apply::None,
    .stateKind = kLookKind,
    .read = &ReadLook,
    .write = &WriteLook,
    .valid = &ValidLook,
    .aspect = true,
    .snapshotVisit = &SnapshotLook,
};
const PF::Registrar kRegisterLook(kLookFamily);

}  // namespace

void Tick(N::Session& session) {
    if (g_standingEnrolled || !session.running() || session.role() != N::Role::Host) return;
    // One walk: a world still coming up has not borne all a save load makes. A guest's join capture waits for the same settle.
    if (!coop::world_actor_sync::IsInstalled() || !coop::host_world_settle::Settled()) return;
    g_standingEnrolled = true;
    if (StandingOff()) return;
    int enrolled = 0;
    ue_wrap::world_instances::ForEach(kSnowman, [](void* n, void* snowman) {
        if (EidOf(snowman) == 0 && coop::world_actor_sync::HostEnroll(snowman)) ++*static_cast<int*>(n);
    }, &enrolled);
    if (enrolled) UE_LOGI("prop_act_snowman: HOST %d snowmen from before the session enrolled", enrolled);
}

namespace dev {
bool StandingWalked() { return g_standingEnrolled; }
void HoldAnswer() {
    g_holdAnswer = true;
    g_heldAnswer.reset();
}
bool AnswerHeld() { return g_heldAnswer.has_value(); }
void ReleaseAnswer() {
    if (!g_heldAnswer) return;
    const HeldAnswer held = *g_heldAnswer;
    g_heldAnswer.reset();
    OnReply(held.eid, held.verb, held.granted);
}
}  // namespace dev

}  // namespace coop::prop_act_snowman
