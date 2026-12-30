// coop/dev/rows_drill_follow.cpp -- the follower step of the creature rows' drill: the guest's turns, and the
// readings both sides log. The guest judges what it alone can see: the hits on its own player, its copy of what the
// follower carries, the meows over it, and what a player who joins again has of it. The host's parts are
// rows_drill_rob.cpp's. A copy that hits this player is said by every answer. See coop/dev/rows_drill.h.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"  // the cues
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_key_index.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

UE_FACT_FN(kRowPlayAt, "rows_drill", L"GameplayStatics", L"PlaySoundAtLocation", Declared);

namespace coop::dev::rows_drill::detail {

namespace H  = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PD = coop::player_damage;
namespace PH = coop::player_hit;
namespace NB = coop::npc_mirror_brain;
namespace EL = coop::element;
namespace AF = ue_wrap::arir_follower;
namespace CP = ue_wrap::creature_presenter;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
using ue_wrap::FVector;

std::vector<void*> InstancesOf(const wchar_t* cls) {
    std::vector<void*> out;
    OI::DrainAll();
    if (void* const c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &out);
    return out;
}

float Cm(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return std::sqrt(x * x + y * y + z * z);
}

bool IsThing(void* obj, const wchar_t* cls, const wchar_t* item) {
    return obj && R::IsLive(obj) && R::ClassNameOf(obj) == cls &&
           _wcsicmp(ue_wrap::prop::GetPropNameString(obj).c_str(), item) == 0;
}

bool IsMeow(void* sound) {
    return sound && ue_wrap::object_path::Of(sound).find(L"kerfur2meow") != std::wstring::npos;
}

void* WatchCalls(const ue_wrap::facts::Function& row, H::PreNativeCallback hook) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(row);
    if (!fn || !H::InstallPreHook(fn, hook, /*armed=*/true) || !H::SetArmed(fn.Fn(), hook, true)) return nullptr;
    return fn.Fn();
}

namespace {

void* NearestTo(const std::vector<void*>& all, const FVector& from) {
    void* nearest = nullptr;
    float best = 0.f;
    for (void* const actor : all) {
        FVector at{};
        if (!E::TryGetActorLocation(actor, at)) continue;
        const float d = Cm(at, from);
        if (!nearest || d < best) {
            nearest = actor;
            best = d;
        }
    }
    return nearest;
}

std::string ClassText(void* obj) {
    return obj && R::IsLive(obj) ? TU::Text("%ls", R::ClassNameOf(obj).c_str()) : std::string("none");
}

std::string MontageText(void* mesh) {
    CP::PlayingMontage playing{};
    if (!mesh || !CP::ActiveMontage(mesh, playing) || !playing.montage) return "none";
    return TU::Text("%ls:%ls", R::ToString(R::NameOf(playing.montage)).c_str(), R::ToString(playing.section).c_str());
}

E::MainPlayerGrabState GrabOf(void* player) {
    E::MainPlayerGrabState state{};
    if (player) E::ReadMainPlayerGrabState(player, state);
    return state;
}

// A reading's fields, and apart from them those that are not numbers.
struct Reading {
    std::string line, words;
};

void Number(Reading& r, const std::string& field) { r.line += " " + field; }

void Word(Reading& r, const char* name, const std::string& value) {
    const std::string field = std::string(" ") + name + "=" + value;
    r.line += field;
    r.words += field;
}

// This machine's world now. On the host `body` is the follower the part stood; on the guest the live one nearest this
// player is described. Game thread.
Reading Read(bool host, const Body& body) {
    void* const me = Me();
    void* const guest = host ? ST::Puppet() : me;
    const std::vector<void*> all = InstancesOf(kFollower);
    FVector guestAt{}, at{}, handAt{};
    const bool haveGuest = guest && E::TryGetActorLocation(guest, guestAt);
    void* const ariral = host ? Live(body) : NearestTo(all, guestAt);
    const bool known =
        ariral && (EL::Registry::Get().EidForActor(ariral) != EL::kInvalidId || NB::IsMarkedMirror(ariral));
    void* const prop = Property(ariral, L"throwingProp");
    void* const hands = Property(ariral, L"throwHands");
    const float dist = haveGuest && ariral && E::TryGetActorLocation(ariral, at) ? Cm(at, guestAt) : -1.f;
    const float atHand = prop && hands && E::TryGetActorLocation(prop, at) && E::TryGetComponentLocation(hands, handAt)
                             ? Cm(at, handAt)
                             : -1.f;

    Reading r;
    Number(r, TU::Text("ariral=%u/%d", static_cast<uint32_t>(all.size()), known ? 1 : 0));
    Number(r, TU::Text("dist=%.0f", dist));
    Number(r, TU::Text("health=%.1f", Health()));
    Number(r, TU::Text("hits=%u", PH::AppliedCount()));
    Number(r, TU::Text("mirrorhits=%u", PD::MirrorHitCount()));
    bool slapped = false;
    int32_t fed = -1;
    int32_t failedMoves = -1;  // the graph's count of moves that failed in a row: at 60 the Ariral runs away
    if (ariral) ReadBool(ariral, L"slapped", slapped);
    if (ariral) ReadInt(ariral, L"fed", fed);
    if (ariral) ReadInt(ariral, L"safeErrors", failedMoves);
    Word(r, "slapped", slapped ? "1" : "0");
    Number(r, TU::Text("fed=%d", fed));
    Number(r, TU::Text("failed_moves=%d", failedMoves));
    Word(r, "held", ClassText(prop));
    Number(r, TU::Text("held_at_hand=%.0f", atHand));
    Word(r, "hands", MontageText(hands));
    Word(r, "body", MontageText(Property(ariral, L"Mesh")));
    Word(r, "holding", ClassText(GrabOf(me).holdingActor));
    Number(r, TU::Text("foods=%u", Count(kFoodCls)));
    if (!host) return r;

    const E::MainPlayerGrabState theirs = GrabOf(guest);
    Word(r, "puppet_holding", ClassText(theirs.holdingActor));
    Word(r, "puppet_dropped", ClassText(guest ? E::ReadMainPlayerDroppedItem(guest) : nullptr));
    Word(r, "puppet_grab", ClassText(theirs.grabbingActor));
    Word(r, "mirror", ClassText(coop::hand_item::MirrorActorForSlot(1)));
    const std::wstring item = coop::hand_item::HeldItem(1);
    Word(r, "held_item", item.empty() ? std::string("none") : TU::Text("%ls", item.c_str()));
    return r;
}

void Write(bool host, const char* part, const Reading& r) {
    UE_LOGI("rows: follow %hs %hs%hs", host ? "host" : "guest", part, r.line.c_str());
}

// ---- the guest's turns ----

// What the guest's last watch of a held thing was about, for the commands that come after it.
std::wstring g_thingKey;
uint64_t g_since = 0;

// `judge` on the game thread every `stepMs` until it answers: empty keeps waiting. A copy that hit this player answers
// at once; the bound only says INVALID.
template <class Judge>
std::string Until(const char* missing, const char* part, int seconds, int stepMs, Judge judge) {
    const uint64_t end = ::GetTickCount64() + static_cast<uint64_t>(seconds) * 1000;
    while (::GetTickCount64() < end) {
        std::string out;
        if (!TU::OnGT([&] {
                out = PD::MirrorHitCount() != 0 ? std::string("FAIL the guest was hit by a copy") : judge();
                Trace(false, part, Body{});
                if (!out.empty() && out != "ok") Show(false, part, Body{});
            }))
            return "INVALID a read task faulted";
        if (!out.empty()) return out;
        ::Sleep(stepMs);
    }
    return std::string("INVALID ") + missing;
}

void Watching(int n) { PS::Mark(WatchingName(n).c_str()); }

std::string Stand() {
    if (!OnFeet()) return "INVALID this player never stood up";
    const std::string fault = GroundFault();
    if (!fault.empty()) return "INVALID " + fault;
    return TU::OnGT([] { TU::Heal(); }) ? "ok" : "INVALID the heal task faulted";
}

// This player's hand takes `item` and holds an actor of `cls` after it; with L"None" and no class it holds nothing.
bool TakeHere(const wchar_t* item, const wchar_t* cls) {
    bool wrote = false;
    TU::OnGT([&] { wrote = coop::dev::drill_hand::TakeIntoHandNow(item, cls); });
    return wrote && TU::Poll("this player's hand to change", 30, [cls] {
        void* const held = GrabOf(Me()).holdingActor;
        const bool full = held && R::IsLive(held);
        return cls ? full && R::ClassNameOf(held) == cls : !full;
    });
}

std::string Take(const std::string& what) {
    bool took = false;
    if (what == "food")
        took = TakeHere(kFoodItem, kFoodCls);
    else if (what == "thing")
        took = TakeHere(kThingItem, kThingCls);
    else if (what == "none")
        took = TakeHere(L"None", nullptr);
    return took ? "ok" : "INVALID this player's hand did not take: " + what;
}

// The copy beside this player runs its own rob pass, the one its own timer would run. A parked copy has it refused; a
// copy that kept its brain robs or punches here, before the host's follower is let punch.
std::string CopysTurn() {
    return Until("no copy of the follower came beside this player", "copy", 60, 100, [] {
        FVector mine{}, at{};
        if (!E::TryGetActorLocation(Me(), mine)) return std::string();
        void* const copy = NearestTo(InstancesOf(kFollower), mine);
        if (!copy || !NB::IsMarkedMirror(copy) || !E::TryGetActorLocation(copy, at) || Cm(at, mine) > 100.f)
            return std::string();
        const uint32_t refused = NB::RefusedRuns(kFollower);
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(copy), L"ExecuteUbergraph_npc_arirFollower"));
        if (!f.valid() || !f.Set<int32_t>(L"EntryPoint", AF::kEntryRob) || !ue_wrap::Call(copy, f))
            return std::string("INVALID the copy's rob pass did not run");
        if (PD::MirrorHitCount() != 0) return std::string("FAIL the guest was hit by a copy");
        if (NB::RefusedRuns(kFollower) == refused) return std::string("INVALID the copy's rob pass ran and hit nobody");
        return std::string("ok");
    });
}

// One punch of the host's follower on this player, with its slap.
std::string Punched(int n) {
    uint32_t applied = 0, played = 0;
    TU::OnGT([&] {
        applied = PH::AppliedCount();
        played = PH::CuePlayedCount(coop::net::kPlayerHitCueSlapPlain);
    });
    Watching(n);
    return Until("no punch reached the guest", "punch", 60, 100, [&] {
        const uint32_t now = PH::AppliedCount();
        if (now == applied) return std::string();
        if (now != applied + 1) return TU::Text("FAIL the guest was punched %u times", now - applied);
        if (PH::CuePlayedCount(coop::net::kPlayerHitCueSlapPlain) != played + 1)
            return std::string("FAIL the slap did not sound on the guest");
        return std::string("ok");
    });
}

// The punch laid this player down and a second follower is brought beside them: no hit until they have stood up, then
// one. Read every 10 ms, so that a stand is seen before the hit that follows it over the network. That the follower met
// them lying is the host's to count.
std::string Lying(int n) {
    uint32_t applied = 0;
    bool down = false, dead = false, read = false;
    TU::OnGT([&] {
        applied = PH::AppliedCount();
        read = E::ReadMainPlayerRagdollState(Me(), down, dead);
    });
    Watching(n);
    if (!read || !down) return "INVALID the punch did not lay the guest down";
    bool stood = false;
    return Until("no second punch came after the guest stood up", "lying", 90, 10, [&] {
        if (PH::AppliedCount() != applied)
            return std::string(stood ? "ok" : "FAIL a guest lying down was hit");
        bool lies = true, gone = false;
        if (E::ReadMainPlayerRagdollState(Me(), lies, gone) && !lies) stood = true;
        return std::string();
    });
}

// The key of the thing in this player's hand, and the hits so far.
bool NoteHeld(const wchar_t* cls, const wchar_t* item, uint32_t& applied) {
    bool noted = false;
    TU::OnGT([&] {
        void* const held = GrabOf(Me()).holdingActor;
        if (!IsThing(held, cls, item)) return;
        g_thingKey = ue_wrap::prop::GetKeyString(held);
        g_since = ::GetTickCount64();
        applied = PH::AppliedCount();
        noted = !g_thingKey.empty() && g_thingKey != L"None";
    });
    return noted;
}

// The host's follower takes the brick and holds it `spot`, away from where it was dropped: this player's copy of it
// must be there with this player's copy of the follower. `inHand`: this player holds it; else it lies on the
// ground, the brick of the turn before.
std::string Robbed(int n, std::istringstream& args, bool inHand) {
    FVector spot{};
    if (!(args >> spot.X >> spot.Y >> spot.Z)) return "INVALID the spot does not parse";
    uint32_t applied = 0;
    if (!inHand)
        TU::OnGT([&] { applied = PH::AppliedCount(); });
    else if (!NoteHeld(kThingCls, kThingItem, applied))
        return "INVALID this player holds no brick with a key";
    Watching(n);
    // Seen three reads in a row, the host's word that it was thrown read first: a thrown thing is not one carried.
    int seen = 0;
    return Until("the guest never saw the follower take the thing", "rob", 90, 100, [&] {
        if (PH::AppliedCount() != applied)
            return std::string(inHand ? "FAIL the punch fell on a guest who holds"
                                      : "FAIL a spent follower punched the guest");
        std::string aborted;
        if (PS::Peek(TU::AbortName(n).c_str(), aborted)) return std::string("GONE");
        void* const copy = coop::prop_key_index::Find(g_thingKey);
        void* const follower = NearestTo(InstancesOf(kFollower), spot);
        FVector at{}, its{};
        const bool there = copy && follower && E::TryGetActorLocation(follower, its) && Cm(its, spot) <= 150.f &&
                           E::TryGetActorLocation(copy, at) && Cm(at, its) <= 150.f;
        seen = there ? seen + 1 : 0;
        if (seen < 3) return std::string();
        UE_LOGI("rows: the guest sees the carried thing %.0f cm from its follower", Cm(at, its));
        return std::string("ok");
    });
}

// The thrown thing at rest here, the host's End applied, against where it rests on the host.
std::string Rest(std::istringstream& args) {
    FVector host{};
    if (!(args >> host.X >> host.Y >> host.Z)) return "INVALID the host's place does not parse";
    return Until("the guest's copy never came to rest", "rest", 60, 100, [&] {
        namespace DS = coop::prop_drive_stream;
        void* const copy = coop::prop_key_index::Find(g_thingKey);
        if (!copy || DS::IsParked(copy) || E::ReadActorRootBodyAwake(copy) != 0) return std::string();
        const auto eid = static_cast<uint32_t>(EL::Registry::Get().EidForActor(copy));
        DS::AppliedEnd ends[DS::kRecentEnds];
        const size_t count = DS::RecentEnds(ends, DS::kRecentEnds);
        bool ended = false;
        for (size_t i = 0; i < count; ++i) ended = ended || (ends[i].eid == eid && ends[i].atMs >= g_since);
        FVector at{};
        if (!ended || !E::TryGetActorLocation(copy, at)) return std::string();
        UE_LOGI("rows: the thing rests %.1f cm from the host's", Cm(at, host));
        if (Cm(at, host) > 10.f) return TU::Text("FAIL the thing rests apart (%.0f cm)", Cm(at, host));
        return std::string("ok");
    });
}

// The host's follower takes the food and eats it: this player is not hit, and its copy of the food goes.
std::string Fed(int n) {
    uint32_t applied = 0;
    if (!NoteHeld(kFoodCls, kFoodItem, applied)) return "INVALID this player holds no food with a key";
    Watching(n);
    bool seen = false;
    return Until("the guest's copy of the food never went", "feed", 90, 100, [&] {
        if (PH::AppliedCount() != applied) return std::string("FAIL the punch fell on a guest who holds");
        void* copy = nullptr;
        const auto read = coop::prop_key_index::Resolve(g_thingKey, &copy);
        seen = seen || read == coop::prop_key_index::Read::Hit;
        return std::string(seen && read == coop::prop_key_index::Read::Miss ? "ok" : "");
    });
}

// The meows this player hears: all of them, and those over its own copy of the carried thing. Game thread.
uint32_t g_meows = 0, g_meowsAtThing = 0;
int32_t  g_meowSound = -1, g_meowPlace = -1;

sg::Verdict OnMeow(void* /*context*/, void* /*sourceObject*/, const uint8_t* parms) {
    if (!IsMeow(H::ReadParam<void*>(parms, g_meowSound, nullptr))) return sg::Verdict::Run;
    ++g_meows;
    void* const copy = coop::prop_key_index::Find(g_thingKey);
    FVector at{};
    if (copy && E::TryGetActorLocation(copy, at) && Cm(at, H::ReadParam<FVector>(parms, g_meowPlace, {})) <= 150.f)
        ++g_meowsAtThing;
    return sg::Verdict::Run;
}

// The host's follower makes off with a kerfur, its key the host's word: three meows over this player's copy of it
// answer. A silence is the host's to judge, and ends the wait by its word.
std::string Meowed(int n, std::istringstream& args) {
    std::string key;
    if (!(args >> key)) return "INVALID the kerfur's key does not parse";
    // The host counts from here on, so this player's copy stands first: without it a silence would say nothing.
    const std::wstring thing(key.begin(), key.end());
    if (!TU::Poll("this player's copy of the kerfur", 60, [&] { return coop::prop_key_index::Find(thing) != nullptr; }))
        return "INVALID this player never had a copy of the kerfur";
    void* hook = nullptr;
    TU::OnGT([&] {
        g_thingKey = thing;
        g_meows = g_meowsAtThing = 0;
        hook = WatchCalls(kRowPlayAt, &OnMeow);
        if (!hook) return;
        g_meowSound = R::FindParamOffset(hook, L"Sound");
        g_meowPlace = R::FindParamOffset(hook, L"Location");
    });
    if (!hook) return "INVALID the guest's watch on sounds is not in";
    Watching(n);
    const std::string answer = Until("too few meows came over the guest's kerfur", "meow", 90, 100, [n] {
        std::string aborted;
        if (PS::Peek(TU::AbortName(n).c_str(), aborted)) return std::string("GONE");
        return std::string(g_meowsAtThing >= 3 ? "ok" : "");
    });
    TU::OnGT([hook] {
        H::SetArmed(hook, &OnMeow, false);
        UE_LOGI("rows: the guest heard %u meow(s), %u of them over its kerfur", g_meows, g_meowsAtThing);
    });
    return answer;
}

// What this player has of the host's two after joining again. The turns are taken once the join's ghost sweep is done
// (RunGuest), so every mirror of the join is here and one reading decides.
std::string Rejoined() {
    const std::string fault = GroundFault();
    std::string out = "INVALID the read task faulted";
    TU::OnGT([&] {
        const std::vector<void*> followers = InstancesOf(kFollower);
        Show(false, "join", Body{});
        if (PD::MirrorHitCount() != 0)
            out = "FAIL the guest was hit by a copy";
        else if (!InstancesOf(kSlapper).empty())
            out = "FAIL a guest got the host's own slapper";
        else if (followers.size() != 1 || !NB::IsMarkedMirror(followers[0]) ||
                 Property(followers[0], L"throwingProp"))
            out = "FAIL the guest's follower is no copy of the host's";
        else
            out = fault.empty() ? std::string("ok") : "INVALID " + fault;
    });
    return out;
}

std::string Turn(int n, const std::string& what, std::istringstream& args) {
    if (what == "stand") return Stand();
    if (what == "take") {
        std::string item;
        args >> item;
        return Take(item);
    }
    if (what == "copy") return CopysTurn();
    if (what == "punch") return Punched(n);
    if (what == "lying") return Lying(n);
    if (what == "rob") return Robbed(n, args, true);
    if (what == "lift") return Robbed(n, args, false);
    if (what == "rest") return Rest(args);
    if (what == "meow") return Meowed(n, args);
    if (what == "feed") return Fed(n);
    if (what == "joined") return Rejoined();
    const std::string pair = PairGuest(what, args);
    return pair.empty() ? "INVALID no such follow command: " + what : pair;
}

}  // namespace

void Show(bool host, const char* part, const Body& body) { Write(host, part, Read(host, body)); }

void Trace(bool host, const char* part, const Body& body) {
    static uint64_t s_read = 0, s_written = 0;
    static std::string s_words;
    const uint64_t now = ::GetTickCount64();
    if (now - s_read < 200) return;
    s_read = now;
    const Reading r = Read(host, body);
    if (r.words == s_words && now - s_written < 2000) return;
    s_words = r.words;
    s_written = now;
    Write(host, part, r);
}

std::string FollowGuest(int n, const std::string& verb, std::istringstream& args) {
    if (verb != "follow") return {};
    std::string what;
    args >> what;
    const std::string answer = Turn(n, what, args);
    // A copy that hit this player is the verdict, whatever the turn was about.
    return PD::MirrorHitCount() != 0 ? std::string("FAIL the guest was hit by a copy") : answer;
}

}  // namespace coop::dev::rows_drill::detail
