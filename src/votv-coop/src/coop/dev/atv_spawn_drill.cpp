// coop/dev/atv_spawn_drill.cpp -- see coop/dev/atv_spawn_drill.h.

#include "coop/dev/atv_spawn_drill.h"

#include "coop/cheats/cheat_request.h"  // PlayersMayCheat, ReadClientRights
#include "coop/commands/command_sync.h"  // Submit
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_chat.h"
#include "coop/interactables/atv_spawn_ask.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/save/save_transfer.h"  // WorldTakenFor
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/votv_lib.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::atv_spawn_drill {
namespace {

namespace E = ue_wrap::engine;
namespace A = ue_wrap::atv;
namespace R = ue_wrap::reflection;

constexpr float    kAheadCm       = 600.f;   // in front of the host's player, clear of it
constexpr float    kLiftCm        = 50.f;
constexpr uint64_t kCheckEveryMs  = 250;
constexpr int      kSlot          = 1;       // HOST: the joiner the drill serves
constexpr float    kAimAheadCm    = 300.f;   // CLIENT, menu: the ground it looks at, in front of its player
constexpr float    kHalfHeightCm  = 85.f;    // the player capsule's half height: its feet
constexpr const char* kMenuHostReady = "ATV-SPAWN-DRILL host holds the client body";
// nocheat: what the client's press came to, said to the host (which judges the arm: it holds the host's ATVs and the lane's
// counts). The press was refused on the client with the cheat hint, or the host was asked.
constexpr const char* kNoCheatRefusedHere = "ATV-SPAWN-DRILL nocheat client refused its own press";
constexpr const char* kNoCheatAsked = "ATV-SPAWN-DRILL nocheat client asked the host";
constexpr uint64_t kRightsBoundMs = 60000;  // CLIENT, menu: the host's cheat setting reaches this client by the replication
constexpr int      kReads         = 5;       // CLIENT: reads in a row a verdict must hold: a second at 4 Hz
// witch: the menu's row that spawns the broom (list_props: spawnAsObject car1_witch_C; the row `witch_broom` beside it
// names no class), and the bounds past which the drill says INVALID (never a verdict): the host waits for the client's
// ask, the client for the broom's mirror.
constexpr const wchar_t* kWitchRow     = L"witch_broom_0";
constexpr const wchar_t* kWitchCls     = L"car1_witch_C";
constexpr uint64_t kWitchHostBoundMs   = 240000;
constexpr uint64_t kWitchClientBoundMs = 90000;

// Arm, Key, Destroy, Count: the host's steps (the menu arm spawns nothing here: it waits for the client's ask); Menu,
// Judge: the client's, from its world-ready announce (the menu arm takes the ATV from its spawn menu at Menu).
enum class Step : uint8_t { Arm, Key, Destroy, Count, Menu, Judge, Done };
Step     g_step = Step::Arm;
uint64_t g_nextCheckMs = 0;
int      g_session = 1;
ue_wrap::CachedObjRef g_atv;   // HOST: the ATV the drill spawned
bool     g_destroyed = false;  // HOST, divergence: the stream's end destroyed it
int      g_readyReads = 0;     // CLIENT: reads in a row with the arm's evidence and no ghost
int      g_ghostReads = 0;     // CLIENT: reads in a row with a ghost
int      g_respawnReads = 0;   // CLIENT, join: reads in a row after a mirror was spawned for a copy the save held
uint32_t g_spawnedBefore = 0;  // CLIENT, menu: the mirrors spawned before the menu took the ATV
bool     g_hostReadySaid = false;  // HOST, menu: it said it holds a body for the client
bool     g_hostReadySeen = false;  // CLIENT, menu: it read that line
bool     g_hostCheatsAsked = false;  // HOST, menu and nocheat: it set the cheat setting the arm needs
size_t   g_hostAtvBase = 0;          // HOST, nocheat: the ATVs standing when it said it holds the client's body
uint64_t g_rightsSince = 0;        // CLIENT, menu: when it began to wait for its right to cheat

// The ATV family's actors by class, exact: the witch broom (car1_witch_C), the plain ATV_C, and any other subclass.
struct Census {
    size_t witch = 0, atv = 0, other = 0, loading = 0;
    size_t notBroom() const { return atv + other; }
};
Census   g_base;               // HOST (witch): the census when it said it holds the client's body; CLIENT: before the press
uint64_t g_boundSince = 0;     // witch: when this peer began to wait for the other's step (the INVALID bound)

// The mode and isHalloween as this peer found them, while the witch arm's own are in force.
struct Env {
    bool held = false;
    int  mode = -1;
    bool halloween = false;
};
Env g_env;
const char* g_envMissing = "the game instance";   // what HoldEnv last found missing
constexpr uint64_t kWitchEnvBoundMs = 60000;       // witch: how long a peer waits for the state to be put in force

const std::string& Mode() {
    static const std::string s = coop::config::ResolveString(::coop::config_registry::rows::atv_spawn_drill);
    return s;
}
bool NoCheat() { return Mode() == "nocheat"; }
bool Witch() { return Mode() == "witch"; }
// The arms in which the client takes the ATV from its spawn menu: menu and witch (cheats on) and nocheat (cheats off).
bool MenuArm() { return Mode() == "menu" || Mode() == "witch" || NoCheat(); }
bool Enabled() {
    return Mode() == "run" || Mode() == "join" || Mode() == "park" || Mode() == "divergence" || MenuArm();
}
// The arms whose ATV must be in the world the host takes for the joiner.
bool Taking() { return Mode() == "join" || Mode() == "divergence"; }
void Fail(const char* what) {
    UE_LOGW("[ATV-SPAWN-DRILL] FAIL in session %d: %s", g_session, what);
    g_step = Step::Done;
}
void FailKey(const char* fmt, const std::wstring& key) {
    char why[160];
    std::snprintf(why, sizeof(why), fmt, key.c_str());
    Fail(why);
}
void Abandon(const char* why) {
    UE_LOGW("[ATV-SPAWN-DRILL] ABANDONED in session %d: %s", g_session, why);
    g_step = Step::Done;
}
bool Due() {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextCheckMs) return false;
    g_nextCheckMs = now + kCheckEveryMs;
    return true;
}

// The live ATV actors by key, from the lane's own walk.
struct Seen {
    std::unordered_map<std::wstring, int> perKey;
    size_t actors = 0;
};
Seen ReadAtvs() {
    Seen seen;
    coop::atv_sync::ForEachAnnounceableAtv([](void* ctx, void*, const std::wstring& key) {
        auto* s = static_cast<Seen*>(ctx);
        ++s->perKey[key];
        ++s->actors;
    }, &seen);
    return seen;
}

size_t CountAllAtvs() {
    size_t n = 0;
    A::ForEachAtv([](void* ctx, void*, int32_t) { ++*static_cast<size_t*>(ctx); }, &n);
    return n;
}

Census CountClasses() {
    Census c;
    c.loading = A::ForEachAtv([](void* ctx, void* actor, int32_t) {
        Census* const n = static_cast<Census*>(ctx);
        const std::wstring cls = R::ClassNameOf(actor);
        if (cls == kWitchCls) ++n->witch;
        else if (cls == L"ATV_C") ++n->atv;
        else ++n->other;
    }, &c);
    return c;
}

// The broom ends itself at begin play in the story mode or outside Halloween (car1_witch's ubergraph, a refund), each
// peer on its own state, so both peers put the sandbox mode and isHalloween in force before the broom exists on them
// (the shape of coop/dev/explosion_drill_witch) and put them back when the drill is done. False until they hold.
bool HoldEnv() {
    if (g_env.held) return true;
    void* const gi = ue_wrap::world_singleton::GameInstance();
    void* const gm = ue_wrap::world_singleton::Gamemode();
    int32_t off = -1;
    uint8_t mask = 0;
    g_envMissing = !gi ? "the game instance" : !gm || !R::IsLive(gm) ? "the gamemode" : nullptr;
    if (g_envMissing) return false;
    if (!R::FindBoolProperty(R::ClassOf(gm), L"isHalloween", off, mask)) {
        g_envMissing = "the gamemode's isHalloween property";
        return false;
    }
    const int mode = ue_wrap::game_mode::ReadFrom(gi);
    if (mode < 0) { g_envMissing = "the game instance's mode"; return false; }
    uint8_t* const b = static_cast<uint8_t*>(gm) + off;
    g_env = Env{true, mode, (*b & mask) != 0};
    ue_wrap::game_mode::WriteTo(gi, ue_wrap::game_mode::kSandbox);
    *b = static_cast<uint8_t>(*b | mask);
    UE_LOGI("[ATV-SPAWN-DRILL] witch: mode %d and isHalloween %d put in force (sandbox, true)", mode, g_env.halloween ? 1 : 0);
    return true;
}

void PutEnv() {
    if (!g_env.held) return;
    void* const gi = ue_wrap::world_singleton::GameInstance();
    void* const gm = ue_wrap::world_singleton::Gamemode();
    int32_t off = -1;
    uint8_t mask = 0;
    if (gi) ue_wrap::game_mode::WriteTo(gi, g_env.mode);
    if (gm && R::IsLive(gm) && R::FindBoolProperty(R::ClassOf(gm), L"isHalloween", off, mask)) {
        uint8_t* const b = static_cast<uint8_t*>(gm) + off;
        *b = g_env.halloween ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    }
    UE_LOGI("[ATV-SPAWN-DRILL] witch: mode and isHalloween put back (%d, %d)", g_env.mode, g_env.halloween ? 1 : 0);
    g_env = Env{};
}

// The witch arm's first step on either peer: HoldEnv, bounded from this peer's first try. A piece that stays missing past
// the bound is the drill unable to do its part: ABANDONED (INVALID), naming the piece, never a verdict.
bool EnvHeld() {
    const uint64_t now = ::GetTickCount64();
    if (!g_boundSince) g_boundSince = now;
    if (HoldEnv()) return true;
    if (now - g_boundSince > kWitchEnvBoundMs) {
        char why[160];
        std::snprintf(why, sizeof(why), "within 60 s (a bound, not a verdict) %s was not available to put the sandbox mode "
                      "and isHalloween in force", g_envMissing);
        Abandon(why);
    }
    return false;
}

// The camera's forward lies within five degrees of the direction to `at`: the control rotation written has reached the view.
bool ViewOn(const ue_wrap::FVector& at) {
    const ue_wrap::FVector cam = E::GetCameraLocation();
    const float dx = at.X - cam.X, dy = at.Y - cam.Y, dz = at.Z - cam.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 1.f)) return true;
    const ue_wrap::FRotator r = E::GetCameraRotation();
    const float p = r.Pitch * 0.01745329252f, y = r.Yaw * 0.01745329252f;
    const float dot = (std::cos(p) * std::cos(y) * dx + std::cos(p) * std::sin(y) * dy + std::sin(p) * dz) / len;
    return dot >= 0.99619469809f;  // cos 5 degrees
}

// CLIENT, menu: the player takes the ATV from its spawn menu, through the menu's own spawn(name). The game's spawn is
// cancelled at its verb and the ask goes to the host, so this client holds no ATV of its own once the call returns:
// one more here than before is the verdict, decided at that call. A world not yet able to take the row waits.
void MenuTake() {
    if (coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !ue_wrap::spawn_menu::SpawnReady() ||
        !ue_wrap::fname_utils::Resolved())
        return;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* atvCls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!gamemode || !atvCls) return;
    const R::FName row = ue_wrap::fname_utils::StringToFName(Witch() ? kWitchRow : L"atv");
    ue_wrap::votv_lib::PropObject obj;
    if (!ue_wrap::votv_lib::PropToObject(row, gamemode, obj) || !obj.objectClass ||
        !R::IsDescendantOfAny(obj.objectClass, &atvCls, 1)) {
        Abandon("the spawn menu's row does not name an ATV class in this game");
        return;
    }
    if (Witch() && R::ToString(R::NameOf(obj.objectClass)) != kWitchCls) {
        Abandon("the spawn menu's witch row does not name car1_witch_C in this game");
        return;
    }
    // A player presses the menu after the host holds its body, and looks at the ground near it, not at the horizon: the
    // spawn traces 100 m from the camera, and the host places within 20 m. The aim is written until the view is on it.
    if (!g_hostReadySeen && !(g_hostReadySeen = coop::dev::drill_chat::SeenHas(kMenuHostReady))) return;
    // The menu is a cheat tool: the player presses it once the host's setting and its own right have reached this machine
    // (the same read the client's refusal makes). The host said its line after turning the setting on.
    if (!NoCheat() && !coop::cheats::ReadClientRights().Open()) {
        const uint64_t now = ::GetTickCount64();
        if (!g_rightsSince) g_rightsSince = now;
        if (now - g_rightsSince > kRightsBoundMs)
            Abandon("within 60 s (a bound, not a verdict) the host's cheat setting and this player's right did not reach this client");
        return;
    }
    void* const player = coop::players::Registry::Get().Local();
    void* const ctrl = player ? E::GetController(player) : nullptr;
    ue_wrap::FVector at{};
    if (!ctrl || !E::TryGetActorLocation(player, at)) return;
    const float yaw = E::GetControlRotation(ctrl).Yaw * 0.01745329252f;
    const ue_wrap::FVector ground{at.X + std::cos(yaw) * kAimAheadCm, at.Y + std::sin(yaw) * kAimAheadCm, at.Z - kHalfHeightCm};
    if (!ViewOn(ground)) {
        E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), ground));
        return;
    }
    const size_t before = CountAllAtvs();
    g_base = CountClasses();
    const uint32_t asked = coop::atv_spawn_ask::Asked();
    const uint32_t refusedHere = coop::atv_spawn_ask::RefusedHere();
    const uint32_t refusedCheat = coop::atv_spawn_ask::RefusedHereCheat();
    g_spawnedBefore = coop::atv_sync::SpawnedEver();
    if (!ue_wrap::spawn_menu::SpawnRow(row)) {
        Abandon("the spawn menu's own spawn() could not be driven");
        return;
    }
    const size_t after = CountAllAtvs();
    if (after > before) {
        Fail("an ATV or broom stands on this client that the host did not make: the spawn menu's own spawn ran here");
        return;
    }
    if (NoCheat()) {
        if (coop::atv_spawn_ask::Asked() != asked) {
            UE_LOGW("[ATV-SPAWN-DRILL] client (nocheat): the press was asked of the host although the host has not let its "
                    "players cheat -- the host's own check must answer");
            coop::dev::drill_chat::Say(kNoCheatAsked);
        } else if (coop::atv_spawn_ask::RefusedHereCheat() > refusedCheat) {
            UE_LOGI("[ATV-SPAWN-DRILL] client (nocheat): the press was refused here for the cheat setting, with the game's "
                    "hint, and no ATV stands here (%zu before and after)", before);
            coop::dev::drill_chat::Say(kNoCheatRefusedHere);
        } else {
            Abandon("the press was neither asked nor refused for cheats (the lane's own line says why)");
            return;
        }
        g_step = Step::Done;
        return;
    }
    if (coop::atv_spawn_ask::Asked() == asked) {
        // The client refused its own aim with a hint (out of reach, too soon, not ready): the host was not asked.
        Abandon(coop::atv_spawn_ask::RefusedHere() > refusedHere
                    ? "the menu's aim was refused on this client with a hint (out of reach, too soon or not ready): no ask"
                    : "the menu's spawn did not reach the ATV seam: no ask was made");
        return;
    }
    UE_LOGI("[ATV-SPAWN-DRILL] client (%s): the spawn menu took %s, this client's own spawn did not run (%zu ATV "
            "actor(s) here before and after), the host is asked", Mode().c_str(), Witch() ? "the witch broom" : "an ATV",
            before);
    g_boundSince = ::GetTickCount64();
    g_step = Step::Judge;
}

// HOST, nocheat: an ATV standing here, or an ask the lane made into one, is the FAIL, at once. The client's press ended
// either refused on the client (nothing was asked, so nothing can follow) or asked of the host, whose own cheat check must
// then refuse it with a counted refusal: both end the arm, once no ATV stands.
void HostNoCheat() {
    if (CountAllAtvs() > g_hostAtvBase || coop::atv_spawn_ask::Granted() > 0) {
        Fail("an ATV stands on the host: the client's menu ATV was made although the host has not let its players cheat");
        return;
    }
    if (coop::dev::drill_chat::SeenHas(kNoCheatRefusedHere)) {
        UE_LOGI("[ATV-SPAWN-DRILL] host DONE (nocheat): the client refused its own press for the cheat setting, and no ATV "
                "stands here (%zu) -- PASS", g_hostAtvBase);
        g_step = Step::Done;
        return;
    }
    if (!coop::dev::drill_chat::SeenHas(kNoCheatAsked)) return;
    if (coop::atv_spawn_ask::RefusedCheat() == 0) {
        if (coop::atv_spawn_ask::Refused() > 0) Abandon("the host refused the client's ask for another reason than cheats");
        return;
    }
    UE_LOGI("[ATV-SPAWN-DRILL] host DONE (nocheat): the client asked and the host's own check refused it for cheats, and no "
            "ATV stands here (%zu) -- PASS", g_hostAtvBase);
    g_step = Step::Done;
}

// HOST, witch: the client's ask was granted, and what stands now against what stood when the host said it held the
// client's body decides the arm at that event: a car1_witch_C and no other ATV is the PASS, an ATV_C (or any ATV other
// than the broom) is the FAIL "the host made an ATV for a broom". Only a bound that passes first says INVALID.
void HostWitch() {
    if (coop::atv_spawn_ask::Refused() > 0) { Abandon("the host refused the client's ask (its atv_spawn_ask line says why)"); return; }
    if (coop::atv_spawn_ask::Granted() == 0) {
        if (::GetTickCount64() - g_boundSince > kWitchHostBoundMs)
            Abandon("within 240 s (a bound, not a verdict) the client's ask for the broom did not reach the host");
        return;
    }
    const Census now = CountClasses();
    if (now.loading > 0) return;   // the actor the ask made is not yet readable: the next read decides
    const bool broom = now.witch > g_base.witch;
    const bool notBroom = now.notBroom() > g_base.notBroom();
    if (notBroom) {
        Fail(broom ? "the host made an ATV beside the broom the client asked for"
                   : "the host made an ATV for a broom: an ATV_C stands here and no car1_witch_C");
        return;
    }
    if (!broom) { Fail("the client's ask for the broom was granted and no car1_witch_C stands on the host"); return; }
    UE_LOGI("[ATV-SPAWN-DRILL] host DONE (witch): the client's ask made a car1_witch_C here and no other ATV (%zu broom(s), "
            "%zu other) -- PASS", now.witch, now.notBroom());
    UE_LOGI("[ATV-SPAWN-DRILL] host count atvs=%zu", ReadAtvs().actors);
    g_step = Step::Done;
}

void HostTick(coop::net::Session* s) {
    if (g_step == Step::Done || !Due()) return;
    if (MenuArm()) {
        // The client's spawn menu asks; nothing is spawned here. The host first says it holds the client's body, the read
        // its judge makes (an ask before that is refused for no body); the client presses once it has read the line.
        // A refusal after that is the aim's, not the lane's (the lane says which, once): the drill could not do its part.
        if (!g_hostReadySaid) {
            if (Witch() && !EnvHeld()) return;
            // The host lets its players cheat first: the spawn menu is a cheat tool, and the host refuses an ask from a
            // player it has not let. The setting is the same one the host's panel sets, put on by the same line.
            if (coop::cheats::PlayersMayCheat() == NoCheat()) {
                if (!g_hostCheatsAsked) {
                    g_hostCheatsAsked = true;
                    coop::command_sync::Submit(NoCheat() ? "set net.allow_player_cheats 0" : "set net.allow_player_cheats 1");
                }
                return;
            }
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(kSlot));
            void* const body = rp && rp->valid() ? rp->actor() : nullptr;
            ue_wrap::FVector at{};
            if (!s->IsSlotWorldReady(kSlot) || !body || !E::TryGetActorLocation(body, at)) return;
            g_hostReadySaid = true;
            g_hostAtvBase = CountAllAtvs();
            g_base = CountClasses();
            g_boundSince = ::GetTickCount64();
            coop::dev::drill_chat::Say(kMenuHostReady);
            UE_LOGI("[ATV-SPAWN-DRILL] host (menu): holds the client's body at (%.0f, %.0f, %.0f) -- said so", at.X, at.Y, at.Z);
            return;
        }
        if (NoCheat()) { HostNoCheat(); return; }
        if (Witch()) { HostWitch(); return; }
        if (coop::atv_spawn_ask::Refused() > 0) { Abandon("the host refused the client's ask (its atv_spawn_ask line says why)"); return; }
        if (coop::atv_spawn_ask::Granted() == 0) return;
        UE_LOGI("[ATV-SPAWN-DRILL] host (menu): the client's ask was granted -- an ATV made here");
        UE_LOGI("[ATV-SPAWN-DRILL] host count atvs=%zu", ReadAtvs().actors);
        g_step = Step::Done;
        return;
    }
    if (g_step == Step::Arm) {
        // join, divergence: the ATV must be in the world the host takes for the slot, so a slot whose world was
        // taken already is a window missed, the drill unable to do its part.
        if (Taking() && coop::save_transfer::WorldTakenFor(kSlot)) { Abandon("the capture preceded the spawn"); return; }
        if (!(Taking() ? s->IsSlotReady(kSlot) : s->IsSlotWorldReady(kSlot))) return;
        void* me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        void* cls = ue_wrap::object_index::ClassByName(L"ATV_C");
        if (!cls) { Abandon("the ATV's class is not loaded"); return; }
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        void* spawned = E::SpawnActor(cls, {at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + kLiftCm});
        if (!spawned) { Abandon("the ATV did not spawn"); return; }
        g_atv.Set(spawned);
        UE_LOGI("[ATV-SPAWN-DRILL] host (%s): an ATV spawned in front of this player", Mode().c_str());
        g_step = Step::Key;
        return;
    }
    if (g_step == Step::Key) {
        void* atv = g_atv.Get();
        if (!atv) { Abandon("the drill's ATV is gone before it had a key"); return; }
        if (coop::atv_sync::AnnounceableAtvKey(A::GetKeyString(atv))) {
            g_step = Mode() == "divergence" ? Step::Destroy : Step::Count;
            return;
        }
        if (Taking() && coop::save_transfer::WorldTakenFor(kSlot)) Abandon("the ATV had no key at the capture");
        return;
    }
    if (g_step == Step::Destroy) {
        if (g_destroyed) g_step = Step::Count;   // the stream's end destroyed it (OnSlotStreamComplete)
        return;
    }
    UE_LOGI("[ATV-SPAWN-DRILL] host count atvs=%zu", ReadAtvs().actors);
    g_step = Step::Done;
}

void ClientTick() {
    if (g_step == Step::Done) return;
    if (g_step == Step::Arm) {
        // The chat's history starts at the first read, so the menu arm reads from the first tick.
        if (MenuArm() && !g_hostReadySeen) g_hostReadySeen = coop::dev::drill_chat::SeenHas(kMenuHostReady);
        if (coop::net_pump::HasAnnouncedWorldReady()) g_step = MenuArm() ? Step::Menu : Step::Judge;
        return;
    }
    if (!Due()) return;
    if (g_step == Step::Menu) {
        if (Witch() && !EnvHeld()) return;
        MenuTake();
        return;
    }
    if (Witch() && ::GetTickCount64() - g_boundSince > kWitchClientBoundMs) {
        Abandon("within 90 s (a bound, not a verdict) the host's broom was not mirrored on this client");
        return;
    }
    const Seen seen = ReadAtvs();
    for (const auto& kv : seen.perKey)
        if (kv.second > 1) { FailKey("two actors for key '%ls'", kv.first); return; }
    // The judged state: the host's set applied, the join over, nothing waiting in the park. Only in it can an
    // ATV the host never announced be called a ghost, and only in it is the arm's evidence final.
    const bool judged = coop::atv_sync::SetEdgesApplied() >= 1 &&
                        coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
                        coop::atv_sync::ParkPending() == 0;
    const std::vector<std::wstring> named = coop::atv_sync::ReceivedSpawnKeys();
    std::wstring ghost;
    for (const auto& kv : seen.perKey)
        if (std::find(named.begin(), named.end(), kv.first) == named.end()) { ghost = kv.first; break; }
    const bool haveGhost = judged && !ghost.empty();
    const uint32_t adopted = coop::atv_sync::AdoptedEver(), spawned = coop::atv_sync::SpawnedEver();
    const std::string& mode = Mode();
    // witch: once a mirror was spawned for the broom, the classes standing here decide at that event (read when none is
    // still loading): an ATV_C beside the broom, or in its place, is the FAIL; the broom standing is the arm's evidence.
    Census cw;
    if (Witch() && spawned > g_spawnedBefore) {
        cw = CountClasses();
        if (cw.loading == 0 && cw.notBroom() > g_base.notBroom()) {
            Fail(cw.witch > g_base.witch ? "an ATV was mirrored here beside the broom the host made"
                                         : "an ATV was mirrored here for a broom: an ATV_C stands and no car1_witch_C");
            return;
        }
    }
    // The arm's own evidence: the drill's ATV is the only one a run needs a mirror for.
    const bool armOk = mode == "run"        ? spawned >= 1
                       : mode == "menu"     ? spawned > g_spawnedBefore
                       : mode == "witch"    ? spawned > g_spawnedBefore && cw.loading == 0 && cw.witch > g_base.witch
                       : mode == "park"     ? spawned >= 1 && coop::atv_sync::DeliberateParks() >= 1
                       : mode == "join"     ? spawned == 0 && adopted >= 1
                                            : coop::atv_sync::DestroysApplied() >= 1;
    g_ghostReads = haveGhost ? g_ghostReads + 1 : 0;
    if (g_ghostReads >= kReads) { FailKey("a ghost ATV '%ls' the host does not hold", ghost); return; }
    g_respawnReads = mode == "join" && spawned > 0 ? g_respawnReads + 1 : 0;
    if (g_respawnReads >= kReads) { Fail("an ATV the save held was spawned again"); return; }
    g_readyReads = judged && !haveGhost && armOk ? g_readyReads + 1 : 0;
    if (g_readyReads < kReads) return;
    UE_LOGI("[ATV-SPAWN-DRILL] client DONE in session %d (%s): %zu ATV key(s), one actor each (adopted %u, spawned %u) -- PASS",
            g_session, mode.c_str(), seen.perKey.size(), adopted, spawned);
    UE_LOGI("[ATV-SPAWN-DRILL] client count atvs=%zu", seen.actors);
    g_step = Step::Done;
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!Enabled() || !s) return;
    if (g_step == Step::Done && g_env.held) PutEnv();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick();
}

void OnSlotStreamComplete(int slot) {
    if (slot != kSlot || Mode() != "divergence" || g_step == Step::Done) return;
    if (g_step != Step::Destroy) { Abandon("the stream completed before the ATV had a key"); return; }
    void* atv = g_atv.Get();
    if (!atv || !A::DestroyMirror(atv)) { Abandon("the drill's ATV could not be destroyed at the stream's end"); return; }
    g_destroyed = true;
}

void OnDisconnect() {
    if (!Enabled()) return;
    PutEnv();
    ++g_session;
    g_step = Step::Arm;
    g_nextCheckMs = 0;
    g_atv.Reset();
    g_destroyed = false;
    g_readyReads = g_ghostReads = g_respawnReads = 0;
    g_spawnedBefore = 0;
    g_hostReadySaid = g_hostReadySeen = false;
    g_base = Census{};
    g_boundSince = 0;
}

}  // namespace coop::dev::atv_spawn_drill
