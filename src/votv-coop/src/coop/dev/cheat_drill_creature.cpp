// coop/dev/cheat_drill_creature.cpp -- the cheat drill's `creature` arm, run alone (cheat_drill=creature): a guest's
// creature made by the host where the guest's game chose. The guest presses the mod's menu and the spawn tool with a zombie
// and the menu with a crowbar, fills the creature limit, sends raw requests and presses the tool once more with the right
// taken. The host judges each birth at its first sight, by class and by the horizontal distance to the point the guest said
// through the drill's marker. Reds: cheat_creature_ask_off, cheat_open_check_off, cheat_creature_limit_off,
// cheat_point_check_off. See coop/dev/cheat_drill.h.

#include "cheat_drill_shared.h"
#include "births_drill_internal.h"  // the world reads both drills make: the live instances of a class, the element test
#include "drill_turns.h"            // Heal

#include "coop/cheats/cheat_rights.h"
#include "coop/cheats/cheat_run.h"      // the creature limit
#include "coop/cheats/item_catalog.h"
#include "coop/cheats/menu_click.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/cheat_drill_raw.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/join_progress.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/actors/toolgun.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/desk/dish_writers.h"  // SpawnToolgun
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::cheat_drill::detail {
namespace {

namespace CH = coop::cheats;
namespace DC = coop::dev::drill_chat;
namespace DM = coop::dev::drill_marker;
namespace BD = coop::dev::births_drill::detail;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace G = coop::permissions::grants;
namespace LG = coop::session::local_grants;
namespace SM = ue_wrap::spawn_menu;
namespace sg = ue_wrap::script_gate;
using coop::net::CheatReason;
using ue_wrap::FVector;

constexpr int kSlot = 1;             // the guest
constexpr uint64_t kPollMs = 100;    // a birth is seen before it has walked
constexpr uint64_t kAimMs = 1000;    // the camera follows the control rotation
constexpr uint64_t kSettleMs = 3000; // a second birth, or one that should not be, has come
constexpr float kNearCm = 100.f;     // a birth counts as made at the point
constexpr float kAimFloorCm = 350.f; // a nearer point could not be told from "2 m in front"
constexpr float kAimPitch = -12.f;   // on level ground a point some 7 m ahead
constexpr float kEyeCm = 60.f;       // the eye over the body's middle
constexpr float kLookCm = 1500.f;    // how far the open side is looked for
constexpr float kGroundNormalZ = 0.8f;
constexpr const char* kKerfurRow = "kerfurO_npc";

enum class Press : int { Menu, Gun, Item };
constexpr const char* kPressName[] = {"menu", "gun", "item"};

// The host's steps after the guest is ready, and the guest's after it said so: one name each.
enum class Step : int { Ready, Guest, Menu, Gun, Item, Fill, Free, Raw, Off };

struct Arm {
    uint64_t polledAt = 0;
    // host
    BD::Seen before;                                    // the class watched, as it was at the step's start
    std::vector<std::pair<void*, FVector>> first;       // each new one where it was first seen
    std::vector<void*> crowbarsBefore;
    uint32_t markerBase = 0;
    uint64_t didAt = 0;
    int wisps = 0, insomniacs = 0;
    // guest
    FVector point{};
    bool pinned = false;
    bool faced = false;     // the open side was found: `yaw` faces it and `ground` is where the look meets the ground
    float yaw = 0.f;
    FVector ground{};
    void* gun = nullptr;
    uint64_t hints = 0;
    int crowbars = 0;
};
Arm a;

void Stage(int n) {
    g.stage = n;
    g.stepAt = Now();
    g.sent = false;
}

void Advance(Step s) {
    g.step = static_cast<int>(s);
    g.sub = 0;
    a.didAt = 0;
    Stage(0);
}

uint32_t Bits(float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}
float Unbits(uint32_t u) {
    float f = 0.f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

float Flat(const FVector& x, const FVector& y) {
    const float dx = x.X - y.X, dy = x.Y - y.Y;
    return std::sqrt(dx * dx + dy * dy);
}

std::vector<void*> Actors(const wchar_t* cls) {
    std::vector<void*> out;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.push_back(o);
    return out;
}

// ---- the host ---------------------------------------------------------------------------------------------------

void HostRight(const char* value) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(kSlot);
    if (!row.occupied()) return;
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    const std::string head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    coop::command_sync::Submit(std::strcmp(value, "unset") == 0 ? head + "unset " + node : head + "set " + node + " " + value);
}

void SayGo(const char* step) { DC::Say(std::string("cheatdrill c go ") + step); }
bool Did(const char* step) { return Seen((std::string("cheatdrill c did ") + step).c_str()); }

// The new ones of the step, each with where it was first seen.
std::vector<void*> Sight(const std::vector<void*>& now) {
    for (void* const one : now) {
        bool known = false;
        for (const auto& f : a.first) known = known || f.first == one;
        FVector at{};
        if (!known && BD::At(one, at)) a.first.emplace_back(one, at);
    }
    return now;
}

// One press judged: one more of the class on the host, first seen at the point the guest said.
void HostPress(Press press) {
    const char* const name = kPressName[static_cast<int>(press)];
    const bool item = press == Press::Item;
    if (g.stage == 0) {
        BD::Load(BD::Kind::Zombie);
        a.before = BD::Live(BD::Kind::Zombie);
        a.crowbarsBefore = Actors(L"prop_crowbar_C");
        a.first.clear();
        a.markerBase = DM::Count(DM::Tag::kCheatCreature);
        SayGo(name);
        Stage(1);
        return;
    }
    std::vector<void*> born;
    if (item) {
        for (void* const c : Actors(L"prop_crowbar_C")) {
            bool old = false;
            for (void* const b : a.crowbarsBefore) old = old || b == c;
            if (!old) born.push_back(c);
        }
    } else {
        born = BD::NewSince(BD::Kind::Zombie, a.before);
    }
    Sight(born);
    if (!Did(name) || DM::Count(DM::Tag::kCheatCreature) < a.markerBase + 2) {
        if (Timed(kSyncBoundMs)) Invalid("host", std::string(name) + ": the guest never finished its press");
        return;
    }
    if (a.didAt == 0) a.didAt = Now();
    if (Now() - a.didAt < kSettleMs) return;
    const FVector point{Unbits(DM::TokenAt(DM::Tag::kCheatCreature, a.markerBase)),
                        Unbits(DM::TokenAt(DM::Tag::kCheatCreature, a.markerBase + 1)), 0.f};
    if (a.first.size() != 1) {
        Verdict("host", false, std::string(name) + ": " + std::to_string(a.first.size()) + " " +
                                   (item ? "crowbars" : "zombies") + " came of one press");
        return;
    }
    const float cm = Flat(a.first[0].second, point);
    if (!(cm <= kNearCm)) {
        Verdict("host", false, std::string(name) + ": the birth stands " + std::to_string(static_cast<int>(cm)) +
                                   " cm from the point the guest's game chose");
        return;
    }
    if (!item && !BD::HasElement(born.empty() ? nullptr : born[0])) {
        Verdict("host", false, std::string(name) + ": the host's zombie was not enrolled");
        return;
    }
    UE_LOGI("%s host %s PASS -- one birth, %d cm from the guest's point", kTag, name, static_cast<int>(cm));
    for (void* const one : born) E::DestroyActor(one);
    Advance(static_cast<Step>(g.step + 1));
}

size_t NewKerfurs() { return BD::NewSince(BD::Kind::Kerfur, a.before).size(); }

bool GuestStands() {
    coop::RemotePlayer* const body = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(kSlot));
    return body && body->valid() && body->HasPose();
}

void HostArm(coop::net::Session& s) {
    switch (static_cast<Step>(g.step)) {
    case Step::Ready: {
        CH::item_catalog::RequestRefresh();
        const auto names = CH::item_catalog::Names();
        if (g.stepAt == 0) g.stepAt = Now();
        if (!s.IsSlotWorldReady(kSlot) || !names || names->size() <= 100 || !coop::roster_ledger::Get(kSlot).occupied()) {
            if (Timed(kSyncBoundMs)) Invalid("host", "no client world or item list within the bound");
            return;
        }
        if (g.stage == 0) {
            HostRight("unset");   // what an earlier run of this arm left in the host's permission file
            Stage(1);
            return;
        }
        if (CH::rights::SenderMayCheat(s, kSlot)) {
            if (Timed(kEffectBoundMs)) Invalid("host", "the client starts with the cheats right: the unset did not take it");
            return;
        }
        DM::Enable();
        HostRight("true");
        Advance(Step::Guest);
        return;
    }
    case Step::Guest:
        // An ask at a point is measured from the guest's body, so the first press waits for its first pose.
        if (CH::rights::SenderMayCheat(s, kSlot) && Seen("cheatdrill c ready") && GuestStands()) Advance(Step::Menu);
        else if (Timed(kSyncBoundMs)) Invalid("host", "the client never held the cheats right, never said so, or never sent a pose");
        return;
    case Step::Menu: HostPress(Press::Menu); return;
    case Step::Gun:  HostPress(Press::Gun); return;
    case Step::Item: HostPress(Press::Item); return;
    case Step::Fill:
    case Step::Free: {
        const bool fill = static_cast<Step>(g.step) == Step::Fill;
        const char* const name = fill ? "fill" : "free";
        if (g.stage == 0) {
            if (fill) {
                BD::Load(BD::Kind::Kerfur);
                a.before = BD::Live(BD::Kind::Kerfur);
            }
            SayGo(name);
            Stage(1);
            return;
        }
        if (!Did(name)) {
            if (Timed(kSyncBoundMs)) Invalid("host", std::string(name) + ": the guest never finished");
            return;
        }
        if (a.didAt == 0) a.didAt = Now();
        if (Now() - a.didAt < kSettleMs) return;
        // Sixteen stand: before one is removed, and again after the next was served.
        if (NewKerfurs() != static_cast<size_t>(CH::kGuestCreaturesMax)) {
            Verdict("host", false, std::string(name) + ": " + std::to_string(NewKerfurs()) + " guest creatures stand");
            return;
        }
        const std::vector<void*> kerfurs = BD::NewSince(BD::Kind::Kerfur, a.before);
        if (fill) {
            E::DestroyActor(kerfurs.front());
            UE_LOGI("%s host fill PASS -- sixteen stand, one removed", kTag);
            Advance(Step::Free);
        } else {
            for (void* const k : kerfurs) E::DestroyActor(k);
            UE_LOGI("%s host free PASS -- the next was served", kTag);
            Advance(Step::Raw);
        }
        return;
    }
    case Step::Raw:
        if (g.stage == 0) {
            a.wisps = static_cast<int>(Actors(L"wisp_bl_C").size());
            a.insomniacs = static_cast<int>(Actors(L"insomniac_C").size());
            SayGo("raw");
            Stage(1);
            return;
        }
        if (!Did("raw")) {
            if (Timed(kSyncBoundMs)) Invalid("host", "raw: the guest never finished");
            return;
        }
        if (a.didAt == 0) a.didAt = Now();
        if (Now() - a.didAt < kSettleMs) return;
        if (static_cast<int>(Actors(L"wisp_bl_C").size()) != a.wisps ||
            static_cast<int>(Actors(L"insomniac_C").size()) != a.insomniacs) {
            Verdict("host", false, "raw: the host has a wisp_bl or an insomniac the guest was refused");
            return;
        }
        Advance(Step::Off);
        return;
    case Step::Off:
        if (g.stage == 0) {
            HostRight("false");
            Stage(1);
        } else if (g.stage == 1) {
            if (!CH::rights::SenderMayCheat(s, kSlot)) {
                BD::Load(BD::Kind::Zombie);
                a.before = BD::Live(BD::Kind::Zombie);
                SayGo("off");
                Stage(2);
            } else if (Timed(kEffectBoundMs)) {
                Invalid("host", "off: the right was not taken");
            }
        } else {
            if (!Did("off")) {
                if (Timed(kSyncBoundMs)) Invalid("host", "off: the guest never finished");
                return;
            }
            if (a.didAt == 0) a.didAt = Now();
            if (Now() - a.didAt < kSettleMs) return;
            HostRight("unset");
            if (!BD::NewSince(BD::Kind::Zombie, a.before).empty()) {
                Verdict("host", false, "off: the host has a zombie after the right was taken");
                return;
            }
            DC::Say("cheatdrill done");
            Verdict("host", true, "creature: menu, tool and item at the guest's point, the limit, the raw requests, the right taken");
        }
        return;
    }
}

// ---- the guest --------------------------------------------------------------------------------------------------

// The point the game chose for the menu's click: the verb's own transform, read before anything cancels the call.
sg::Verdict OnMenuVerb(const sg::Call& call) {
    ue_wrap::FTransform pin;
    if (CH::menu_click::FromMenu(call) && CH::menu_click::Pin(call, pin)) {
        a.point = FVector{pin.TX, pin.TY, pin.TZ};
        a.pinned = true;
    }
    return sg::Verdict::Run;
}

UE_FACT_FN(kRowVerb, "cheat_drill", L"mainGamemode_C", L"spawnPropThroughGamemode", Declared);
constexpr int kTagVerb = 0x43485444;  // 'CHTD'

bool Watched() {
    static const bool watched = sg::WatchName(kRowVerb, kTagVerb, &OnMenuVerb, nullptr);
    return watched;
}

bool Told(const char* step) { return Seen((std::string("cheatdrill c go ") + step).c_str()); }
void Done(const char* step) { DC::Say(std::string("cheatdrill c did ") + step); }

// The first side, a twelfth of a turn at a time, on which a look at kAimPitch meets the ground and nothing before it. A
// player can stand with a wall in front of him. False ends the run.
bool FaceOpenGround(const char* step) {
    if (a.faced) return true;
    void* const me = BD::Me();
    void* const controller = me ? E::GetController(me) : nullptr;
    FVector eye{};
    if (!controller || !BD::At(me, eye)) { ClientInvalid(step, "this player has no body or controller"); return false; }
    eye.Z += kEyeCm;
    const float start = E::GetControlRotation(controller).Yaw;
    constexpr float kRad = 3.14159265f / 180.f;
    for (int i = 0; i < 12; ++i) {
        const float yaw = start + 30.f * static_cast<float>(i);
        const float flat = std::cos(kAimPitch * kRad) * kLookCm;
        const FVector end{eye.X + std::cos(yaw * kRad) * flat, eye.Y + std::sin(yaw * kRad) * flat,
                          eye.Z + std::sin(kAimPitch * kRad) * kLookCm};
        ue_wrap::trace::Hit hit{};
        if (!ue_wrap::trace::LineHitStatDyn(me, eye, end, &hit) || !hit.blocked) continue;
        if (hit.normal.Z < kGroundNormalZ || Flat(eye, hit.point) < kAimFloorCm + kNearCm) continue;
        a.faced = true;
        a.yaw = yaw;
        a.ground = hit.point;
        UE_LOGI("[CHEAT-DRILL] client faces open ground: yaw %.0f (side %d), the ground %.0f cm ahead", yaw, i,
                Flat(eye, hit.point));
        return true;
    }
    ClientInvalid(step, "no side of this player has open ground");
    return false;
}

void Aim() {
    void* const me = BD::Me();
    void* const controller = me ? E::GetController(me) : nullptr;
    if (!controller) return;
    ue_wrap::FRotator rot = E::GetControlRotation(controller);
    rot.Pitch = kAimPitch;
    rot.Yaw = a.yaw;
    E::SetControlRotation(controller, rot);
}

// Stand a spawn tool with a zombie picked and held; false ends the run.
bool StandGun(const char* step) {
    namespace CR = ue_wrap::class_resolve;
    void* const tool = CR::ResolveClass(L"tool_spawn_C", CR::AnyFamily(), CR::Load::Immediate).cls;
    CR::ResolveClass(ue_wrap::dish_writers::kToolgunClass, CR::AnyFamily(), CR::Load::Immediate);
    void* const me = BD::Me();
    FVector at{};
    a.gun = BD::At(me, at) && tool ? ue_wrap::dish_writers::SpawnToolgun(FVector{at.X + 100.f, at.Y, at.Z}) : nullptr;
    ue_wrap::ParamFrame hold(a.gun ? R::FindDispatchFunctionCached(R::ClassOf(a.gun), L"playerHoldPre") : nullptr);
    if (!a.gun || !hold.valid() || !hold.Set<void*>(L"player", me) || !ue_wrap::Call(a.gun, hold) ||
        !ue_wrap::toolgun::WritePick(a.gun, tool, L"zombie")) {
        ClientInvalid(step, "no spawn tool could be stood with the pick");
        return false;
    }
    return true;
}

// One press of the stood tool at the open ground, then the tool goes. False ends the run.
bool PressGun(const char* step) {
    void* const me = BD::Me();
    ue_wrap::ParamFrame press(a.gun ? R::FindDispatchFunctionCached(R::ClassOf(a.gun), L"playerHandUse_LMB") : nullptr);
    if (!press.valid() || !press.Set<void*>(L"player", me)) {
        ClientInvalid(step, "the spawn tool's press does not resolve");
        return false;
    }
    a.point = a.ground;
    if (!E::WriteMainPlayerHitResult(me, nullptr, nullptr, a.point) || !ue_wrap::Call(a.gun, press)) {
        ClientInvalid(step, "a press of the spawn tool did not run");
        return false;
    }
    E::DestroyActor(a.gun);
    a.gun = nullptr;
    return true;
}

void GuestPress(coop::net::Session& s, Press press) {
    const char* const name = kPressName[static_cast<int>(press)];
    const bool item = press == Press::Item, gun = press == Press::Gun;
    Result r{};
    switch (g.stage) {
    case 0:
        if (!Told(name)) {
            if (Timed(kSyncBoundMs)) ClientInvalid(name, "the host never asked for the press");
            return;
        }
        if (!FaceOpenGround(name) || (gun && !StandGun(name))) return;
        Stage(1);
        return;
    case 1:  // the tool is held, or the camera aimed at the ground; then the menu is opened
        if (!gun) Aim();
        if (Now() - g.stepAt < kAimMs || !CH::CanAsk(1)) {
            if (Timed(kSyncBoundMs)) ClientInvalid(name, "the request mirror never refilled");
            return;
        }
        if (!gun && !SM::Open(BD::Me())) { ClientInvalid(name, "the spawn menu would not open"); return; }
        Stage(2);
        return;
    case 2:  // the press
        if (!gun && Now() - g.stepAt < kAimMs / 2) return;
        a.before = BD::Live(BD::Kind::Zombie);
        a.crowbars = Crowbars();
        a.hints = BD::HintRefusals();
        a.pinned = false;
        g.resultIdx = g_nResults;
        if (gun) {
            if (!PressGun(name)) return;
        } else {
            const bool ran = SM::SpawnRow(ue_wrap::fname_utils::StringToFName(item ? L"crowbar" : L"zombie"));
            SM::Close(BD::Me());
            if (!ran || !a.pinned) { ClientInvalid(name, "the menu's spawn verb never ran"); return; }
        }
        Stage(3);
        return;
    case 3: {  // what the press did here, and the point said to the host
        if (gun) {
            if (BD::HintRefusals() != a.hints) {
                ClientFail(name, "this player was told only the host can make creatures; nothing was asked");
                return;
            }
            // The host's copy may stand here already: it carries the host's element, a body of this player's own does not.
            for (void* const z : BD::NewSince(BD::Kind::Zombie, a.before)) {
                if (BD::HasElement(z)) continue;
                ClientFail(name, "this player bore his own zombie");
                return;
            }
        } else {
            FVector me{};
            if (!BD::At(BD::Me(), me) || Flat(me, a.point) < kAimFloorCm) {
                ClientInvalid(name, "the aim met something too near to tell the point from the place in front");
                return;
            }
        }
        if (!DM::Send(s, DM::Tag::kCheatCreature, Bits(a.point.X)) || !DM::Send(s, DM::Tag::kCheatCreature, Bits(a.point.Y))) {
            ClientInvalid(name, "the session refused the point's marker");
            return;
        }
        Stage(4);
        return;
    }
    case 4:  // the host's answer
        if (g_nResults <= g.resultIdx) {
            if (Timed(kEffectBoundMs)) ClientInvalid(name, "the host's answer to the press never came");
            return;
        }
        r = g_results[g.resultIdx];
        if (r.reason != static_cast<uint8_t>(CheatReason::Ok)) {
            ClientFail(name, "the press was answered " + std::to_string(r.reason) + ", not Ok");
            return;
        }
        Stage(5);
        return;
    default: {  // the copy of what the host made
        bool copied = false;
        if (item) copied = Crowbars() == a.crowbars + 1;
        else
            for (void* const z : BD::NewSince(BD::Kind::Zombie, a.before)) copied = copied || BD::HasElement(z);
        if (!copied) {
            if (Timed(kEffectBoundMs)) ClientInvalid(name, "the wait for a copy of the host's birth ran out");
            return;
        }
        UE_LOGI("%s client %s PASS -- asked, made by the host and copied here", kTag, name);
        Done(name);
        Advance(static_cast<Step>(g.step + 1));
        return;
    }
    }
}

// One request through the panel or raw, and the reason it must be answered with. True once answered so.
template <class SendFn>
bool Answered(const char* step, SendFn send, CheatReason want, int done, const std::string& what) {
    Result r{};
    if (!Ask(send, &r, step)) return false;
    if (r.reason != static_cast<uint8_t>(want) || (want == CheatReason::Ok && r.done != done)) {
        ClientFail(step, what + " was answered " + std::to_string(r.reason) + " with " + std::to_string(r.done) +
                             " made, not " + std::to_string(static_cast<int>(want)));
        return false;
    }
    g.sent = false;
    return true;
}

// Whether the next request of `cost` may go now; the step's bound starts with the wait for it.
bool Allowed(const char* step, int cost) {
    if (g.sent || CH::CanAsk(cost)) return true;
    if (Timed(kSyncBoundMs)) ClientInvalid(step, "the request mirror never refilled");
    return false;
}

struct Kerfurs { int count; CheatReason want; };
constexpr Kerfurs kFill[] = {{10, CheatReason::Ok}, {6, CheatReason::Ok}, {1, CheatReason::TooMany}};

void GuestLimit(bool fill) {
    const char* const name = fill ? "fill" : "free";
    if (g.stage == 0) {
        if (!Told(name)) {
            if (Timed(kSyncBoundMs)) ClientInvalid(name, "the host never asked for it");
            return;
        }
        Stage(1);
        return;
    }
    const size_t n = fill ? sizeof(kFill) / sizeof(kFill[0]) : 1;
    if (static_cast<size_t>(g.sub) < n) {
        const Kerfurs k = fill ? kFill[g.sub] : Kerfurs{1, CheatReason::Ok};
        if (!Allowed(name, k.count)) return;
        if (Answered(name, [&] { CH::SpawnItem(kKerfurRow, k.count, coop::net::kCheatInFront); }, k.want, k.count,
                     std::to_string(k.count) + " kerfurs, ask " + std::to_string(g.sub + 1))) {
            ++g.sub;
            g.stepAt = Now();
        }
        return;
    }
    Done(name);
    Advance(static_cast<Step>(g.step + 1));
}

// The raw requests, each from this player's own place: a point is its offset from him, cm.
struct Raw { const char* name; int count; float dx; CheatReason want; const char* what; };
constexpr Raw kRaws[] = {
    {"crowbar", 1, 200000.f, CheatReason::BadRequest, "a point 2 km off"},
    {"crowbar", 1, std::numeric_limits<float>::quiet_NaN(), CheatReason::BadRequest, "a point that is no number"},
    {"crowbar", 2, 500.f, CheatReason::BadRequest, "two at a point"},
    {"wisp_bl", 1, 80000.f, CheatReason::Refused, "a wisp that ends the game"},
    {"insomniac", 1, 80000.f, CheatReason::Refused, "a character no lane shows"},
};

void GuestRaw(coop::net::Session& s) {
    if (g.stage == 0) {
        if (!Told("raw")) {
            if (Timed(kSyncBoundMs)) ClientInvalid("raw", "the host never asked for it");
            return;
        }
        Stage(1);
        return;
    }
    if (static_cast<size_t>(g.sub) < sizeof(kRaws) / sizeof(kRaws[0])) {
        const Raw& raw = kRaws[g.sub];
        if (!Allowed("raw", 1)) return;
        FVector me{};
        if (!BD::At(BD::Me(), me)) return;
        const auto p = RawSpawnAt(0x80002000u + static_cast<uint32_t>(g.sub), raw.name, raw.count, me.X + raw.dx, me.Y, me.Z);
        if (Answered("raw", [&] { SendRawForDrill(s, p); CH::ChargeMirrorForDrill(1.f); }, raw.want, 0, raw.what)) {
            ++g.sub;
            g.stepAt = Now();
        }
        return;
    }
    Done("raw");
    Advance(Step::Off);
}

void GuestOff() {
    switch (g.stage) {
    case 0:
        if (!Told("off")) {
            if (Timed(kSyncBoundMs)) ClientInvalid("off", "the host never asked for it");
            return;
        }
        Stage(1);
        return;
    case 1:
        if (LG::Has(G::Projected::Cheats)) {
            if (Timed(kEffectBoundMs)) ClientInvalid("off", "the right never left this player");
            return;
        }
        if (!StandGun("off")) return;
        Stage(2);
        return;
    case 2:
        if (Now() - g.stepAt < kAimMs) return;
        a.before = BD::Live(BD::Kind::Zombie);
        a.hints = BD::HintRefusals();
        g.resultIdx = g_nResults;
        if (!PressGun("off")) return;
        Stage(3);
        return;
    default:
        if (Now() - g.stepAt < kSettleMs) return;
        if (BD::HintRefusals() == a.hints) { ClientFail("off", "the press without the right said nothing"); return; }
        if (!BD::NewSince(BD::Kind::Zombie, a.before).empty()) { ClientFail("off", "a zombie was born without the right"); return; }
        if (g_nResults != g.resultIdx) { ClientFail("off", "the press without the right was asked of the host"); return; }
        Done("off");
        Advance(static_cast<Step>(static_cast<int>(Step::Off) + 1));
        return;
    }
}

void ClientArm(coop::net::Session& s) {
    switch (static_cast<Step>(g.step)) {
    case Step::Ready: {
        CH::item_catalog::RequestRefresh();
        const auto names = CH::item_catalog::Names();
        if (g.stepAt == 0) g.stepAt = Now();
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !names || names->size() <= 100) {
            if (Timed(kSyncBoundMs)) Invalid("client", "no world or item list within the bound");
            return;
        }
        if (!Watched()) { Invalid("client", "the menu's spawn verb cannot be watched"); return; }
        DM::Enable();
        ObserveResults();
        BD::Load(BD::Kind::Zombie);
        Advance(Step::Guest);
        return;
    }
    case Step::Guest:
        if (LG::Has(G::Projected::Cheats) && LG::Has(G::Projected::SandboxMenu)) {
            DC::Say("cheatdrill c ready");
            Advance(Step::Menu);
        } else if (Timed(kSyncBoundMs)) {
            Invalid("client", "the host's grant of the cheats right never arrived");
        }
        return;
    case Step::Menu: GuestPress(s, Press::Menu); return;
    case Step::Gun:  GuestPress(s, Press::Gun); return;
    case Step::Item: GuestPress(s, Press::Item); return;
    case Step::Fill: GuestLimit(true); return;
    case Step::Free: GuestLimit(false); return;
    case Step::Raw:  GuestRaw(s); return;
    case Step::Off:  GuestOff(); return;
    default:
        if (Seen("cheatdrill done")) Verdict("client", true, "every press and request was answered as due");
        else if (Timed(kSyncBoundMs)) Invalid("client", "the host never said it was done");
        return;
    }
}

}  // namespace

void CreatureArm(coop::net::Session& s) {
    const bool host = s.role() == coop::net::Role::Host;
    // The peer's verdict ends this one's: it runs no later step.
    if (Seen(host ? "cheatdrill FAIL client" : "cheatdrill FAIL host")) {
        Verdict(host ? "host" : "client", false, "the other peer reported a failed arm (its own line has why)");
        return;
    }
    if (Seen(host ? "cheatdrill INVALID client" : "cheatdrill INVALID host")) {
        Invalid(host ? "host" : "client", "the other peer ended the run INVALID (its own line has why)");
        return;
    }
    if (Now() - a.polledAt < kPollMs) return;
    a.polledAt = Now();
    coop::dev::drill_turns::Heal();  // the zombies of the presses walk at both players
    if (host) HostArm(s);
    else ClientArm(s);
}

void ResetCreatureArm() { a = Arm{}; }

}  // namespace coop::dev::cheat_drill::detail
