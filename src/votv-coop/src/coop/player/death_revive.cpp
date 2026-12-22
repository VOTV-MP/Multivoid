// coop/player/death_revive.cpp -- the coop run-ending: the native ending runs to completion, the
// travel it ends in is cancelled by coop/player/run_end_travel, and the player is revived in
// place. The design and the bounds are in the header.

#include "coop/player/death_revive.h"

#include "coop/config/config.h"
#include "coop/net/session.h"
#include "coop/player/local_death_edge.h"
#include "coop/player/revive_protection.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/net_pump.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/screen_state.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::death_revive {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace P = ue_wrap::profile;
namespace V = ue_wrap::vitals;

// The widget the death chain adds at +5 s. It has no function or ubergraph export; the level
// travel is what disposes of it, so a cancelled travel keeps a permanent black screen unless it
// is removed. RemoveFromParent detaches rather than destroys, so the completion test is
// IsInViewport, never findability.
constexpr const wchar_t* kBlackScreenClass = ue_wrap::profile::name::BlackScreenWidgetClass;

// ESlateVisibility::Collapsed: ui_damageIndicator_C authors dmg_full Collapsed and only the
// death branch of its Tick ever writes Visible, so the restore value is a constant off the asset.
constexpr uint8_t kSlateCollapsed = 1;

// How close to the chosen target the player must land for the reposition to count. The teleport
// either lands or falls through its tiers, so this is an assertion, not a drift tolerance.
constexpr float kAtTargetToleranceCm = 300.f;

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<int32_t>  g_deadByte{-1};
std::atomic<uint8_t>  g_deadMask{0};
std::atomic<bool>     g_armed{false};          // this death is ours to answer
std::atomic<bool>     g_revivePending{false};  // the seam cancelled a travel; the pump owes a revive
std::atomic<uint32_t> g_screenCleanupsEnded{0};  // revives whose screen cleanup ended, cleared or given up
std::atomic<uint64_t> g_screenCensusAtMs{0};  // when the second census after a revive's cleanup is due, or 0
std::atomic<uint64_t> g_cancelAtMsAtomic{0};   // when it cancelled -- stamped AT the cancel (see Watchdog)
std::atomic<bool>     g_verbsResolved{false};  // ResolveVerbs succeeded (read off the game thread)
std::atomic<bool>     g_seamReady{false};      // run_end_travel can cancel a run-ending travel

// The ending that asked to travel, for the revive's line. Written at the cancel and read on the
// next pump task, both on the game thread.
std::wstring g_pendingAuthorClass;
bool         g_pendingAuthorIsLocalPawn = false;

// The readiness window. Every field here is ATOMIC, and not because two threads compete for it
// in the steady state -- Tick owns them all and Tick is game-thread only -- but because the RESET
// is not on that thread: `OnSessionStart` is called straight out of `StartCoopSession`, which the
// harness runs on the TimelineThread (`harness/session_runtime.cpp:362`), so a Stop/Start can zero
// these while an already-dequeued pump composite is still in Tick. Relaxed is enough: nothing is
// published through them, the drills only read the span, and what is being bought is a whole read
// rather than an ordering. The four per-term stamps exist so the window's own line says WHICH term
// the wait was spent on -- a total alone cannot be acted on, and this is the number a fix moves.
// The module's OLDER per-session fields (`g_wasDead`, `g_cancelAtMs`, `g_reviveRanThisDeath`,
// `g_screenCleanupLeft`, `g_pendingAuthorClass`) are plain and are reset down that same path: the
// same race, pre-dating this window, and its root is that a game-thread module's per-session reset
// is invoked from the session's thread rather than posted. Named here, not quietly inherited.
std::atomic<uint64_t>  g_pawnFirstMs{0};
std::atomic<long long> g_armReadyAfterPawnMs{-1};
std::atomic<long long> g_tSeam{-1}, g_tVerbs{-1}, g_tSession{-1}, g_tDeadOff{-1};

// Pump-side state, game thread only.
bool  g_wasDead = false;
bool  g_lastReviveOk = false;
coop::shelter_spot::Target g_lastTarget;
bool  g_reviveRanThisDeath = false;
uint64_t g_cancelAtMs = 0;

// The revive is ten synchronous steps on one tick, so past a few ticks it is failure, not
// slowness. While dead the player can neither pause nor quit, so this window has no manual
// exit; the deadline is the exit.
constexpr uint64_t kReviveDeadlineMs = 3000;

// The watchdog's deadline, looser than the pump's: the pump's answers "the revive ran and did
// not finish", this one "the revive never ran", which needs something larger to have gone
// wrong, so a slow world load gets time to recover first.
constexpr uint64_t kWatchdogDeadlineMs = 8000;

// Cached verbs, resolved together once; the arm decision is gated on all of them. A travel
// refused without a possible revive strands the player; one let through costs a menu trip.
struct Verbs {
    bool  resolved = false;
    void* removeFromParent = nullptr;  // UWidget::RemoveFromParent
    void* isInViewport = nullptr;      // UUserWidget::IsInViewport
    void* setVisibility = nullptr;     // UWidget::SetVisibility
};
Verbs g_verbs;

// FindFunction is exact-owner, so each engine verb resolves off the class that declares it:
// Widget for RemoveFromParent and SetVisibility, UserWidget for IsInViewport. Off the BP class
// they return null. Both classes are one index lookup, a miss included, so this is asked every tick
// until they are listed and settles then: a verb a loaded class lacks is a fact of this game build
// and turns the revive off, said once.
bool ResolveVerbs() {
    if (g_verbs.resolved) return g_verbsResolved.load(std::memory_order_acquire);
    void* const widgetCls = ue_wrap::object_index::ClassByName(P::name::WidgetClass);
    void* const userWidgetCls = ue_wrap::object_index::ClassByName(P::name::UserWidgetClass);
    if (!widgetCls || !userWidgetCls) return false;
    Verbs v;
    v.removeFromParent = R::FindFunction(widgetCls, L"RemoveFromParent");
    v.setVisibility = R::FindFunction(widgetCls, P::name::WidgetSetVisibilityFn);
    v.isInViewport = R::FindFunction(userWidgetCls, L"IsInViewport");
    v.resolved = true;
    g_verbs = v;
    const bool ok = v.removeFromParent && v.isInViewport && v.setVisibility;
    g_verbsResolved.store(ok, std::memory_order_release);
    if (!ok) {
        UE_LOGW("death_revive: a revive verb is missing on its loaded class (remove=%p inViewport=%p setVis=%p) "
                "-- the revive is off for this game build", v.removeFromParent, v.isInViewport, v.setVisibility);
        return false;
    }
    UE_LOGI("death_revive: revive verbs resolved (remove=%p inViewport=%p setVis=%p)",
            v.removeFromParent, v.isInViewport, v.setVisibility);
    return true;
}

// The HUD the death leaves behind, best-effort and never in the arm gate (see ClearDamageIndicator):
// asked where it is used, each class one index lookup until the three are listed, then settled; a
// member a loaded class lacks stays unset and only its clear is lost.
struct Hud {
    bool resolved = false;
    // The damage indicator's four directional accumulators. Add Player Damage accumulates
    // damage/maxHealth*4 into the quadrant of the hit, so the killing hit leaves red on screen past
    // a revive to full health.
    int32_t offPlayerInterface = -1;   // mainGamemode_C.playerInterface  (ui_UI_C)
    int32_t offDamageIndicator = -1;   // ui_UI_C.umg_damageIndicator     (ui_damageIndicator_C)
    int32_t offDmgUp = -1, offDmgDown = -1, offDmgLeft = -1, offDmgRight = -1;
    // The one write the run ending leaves behind that nothing else disposes of. See
    // ReconcileRunEndLatches().
    int32_t offDmgFull = -1;        // ui_damageIndicator_C.dmg_full  (UImage*)
};
Hud g_hud;

bool ResolveHud() {
    if (g_hud.resolved) return true;
    void* const gmCls = ue_wrap::object_index::ClassByName(P::name::GamemodeClass);
    void* const uiCls = ue_wrap::object_index::ClassByName(L"ui_UI_C");
    void* const dmgCls = ue_wrap::object_index::ClassByName(L"ui_damageIndicator_C");
    if (!gmCls || !uiCls || !dmgCls) return false;
    Hud h;
    h.offPlayerInterface = R::FindPropertyOffset(gmCls, L"playerInterface");
    h.offDamageIndicator = R::FindPropertyOffset(uiCls, L"umg_damageIndicator");
    h.offDmgUp = R::FindPropertyOffset(dmgCls, L"damage_up");
    h.offDmgDown = R::FindPropertyOffset(dmgCls, L"damage_down");
    h.offDmgLeft = R::FindPropertyOffset(dmgCls, L"damage_left");
    h.offDmgRight = R::FindPropertyOffset(dmgCls, L"damage_right");
    h.offDmgFull = R::FindPropertyOffset(dmgCls, L"dmg_full");
    h.resolved = true;
    g_hud = h;
    UE_LOGI("death_revive: HUD offsets resolved (playerInterface=0x%X damageIndicator=0x%X dmg_full=0x%X)",
            h.offPlayerInterface, h.offDamageIndicator, h.offDmgFull);
    return true;
}

// The revive's individual writes.

bool CallNoArgs(void* obj, void* fn) {
    if (!obj || !fn || !R::IsLive(obj)) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(obj, f);
}

// IsInViewport off a widget; the return distinguishes "false" from "could not ask".
bool ReadInViewport(void* widget, bool& out) {
    if (!widget || !g_verbs.isInViewport || !R::IsLive(widget)) return false;
    ue_wrap::ParamFrame f(g_verbs.isInViewport);
    if (!f.valid() || !ue_wrap::Call(widget, f)) return false;
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

// Detach every black screen on the viewport. Each death makes a new blackScreen_C and
// RemoveFromParent only detaches one, so an earlier death's widget (or a departed world's) stays in
// the object index, and the first by index need not be the one on screen: detaching it could leave
// the new one up while this reported clear (not reproduced on the rig). True once no live one is on
// the viewport, including when there is none yet (a revive before +5 s); false while one cannot be
// read or the index cannot be brought to this instant.
bool ClearBlackScreen() {
    // The object index's instances of the class, not a walk of the whole object array on every attempt. "None on
    // screen" must be true now, so the index is drained to this instant first (a screen born in its backlog would be a
    // false clear); a drain that cannot run, or an index not seeded, is not known clear. The list is taken before any
    // detach, since RemoveFromParent runs engine code the index's callback must not, and leaves out the class default.
    if (!OI::IsSeeded() || OI::DrainAll() == SIZE_MAX) return false;
    std::vector<void*> screens;
    if (void* cls = OI::ClassByName(kBlackScreenClass)) {
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (!R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &screens);
    }
    bool allOff = true;
    for (void* w : screens) {
        bool inViewport = false;
        if (!ReadInViewport(w, inViewport)) {  // a dead one is not on screen; a live unreadable one is not known off
            if (w && R::IsLive(w)) allOff = false;
            continue;
        }
        if (!inViewport) continue;
        CallNoArgs(w, g_verbs.removeFromParent);
        if (!ReadInViewport(w, inViewport) || inViewport) allOff = false;
    }
    return allOff;
}

// The one-way writes a cancelled run-ending leaves behind. In the August build the cut was at
// `OpenLevel`, so `lib_C::loadLevel` had already run and its four writes had to be undone here.
// The cut is now the `loadLevel` body itself, so those writes never happen: the menu prep
// (`canvas_loading`, `screenSwi`) and the death signal (`NewVar_1`, whose armed-and-never-consumed
// branch reached `lib_C::end` while paused) are disposed of at the root rather than reconciled.
// What is left is the one latch the ENDING itself writes:
// [1] ui_damageIndicator_C.dmg_full.Visibility: the Tick's death branch sets it Visible while the
// widget authors it Collapsed, and the alive path never writes it, so once dead for a single tick
// a full-screen red image draws over everything for good.
// gameInstance.subArea := None is still left alone: the revive puts the player beside the base's
// bed, and the trigger volumes re-establish the area from there.
// Best-effort: a failure here is cosmetic or latent, never a reason to strand the player, so it
// is not a term of the revive's conjunction.
void ReconcileRunEndLatches() {
    if (ReconcileDisabled()) {
        UE_LOGI("death_revive: RECONCILE SUPPRESSED (VOTVCOOP_DEATH_NO_RECONCILE=1) -- the "
                "death's un-disposed writes are being LEFT for the write-diff instrument to "
                "find. This is the negative-control arm; the travel is still refused and the "
                "player is still revived.");
        return;
    }

    // [1] the HUD latch.
    if (ResolveHud() && g_hud.offPlayerInterface >= 0 && g_hud.offDamageIndicator >= 0 &&
        g_hud.offDmgFull >= 0 && g_verbs.setVisibility) {
        void* gm = ue_wrap::world_singleton::Gamemode();
        if (gm) {
            void* ui = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) +
                                                 g_hud.offPlayerInterface);
            if (ui && R::IsLive(ui)) {
                void* ind = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ui) +
                                                     g_hud.offDamageIndicator);
                if (ind && R::IsLive(ind)) {
                    void* full = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(ind) +
                                                          g_hud.offDmgFull);
                    if (full && R::IsLive(full)) {
                        ue_wrap::ParamFrame f(g_verbs.setVisibility);
                        if (f.valid()) {
                            f.Set<uint8_t>(L"InVisibility", kSlateCollapsed);
                            UE_LOGI("death_revive: dmg_full -> Collapsed (its authored default; "
                                    "the death branch's one-way SetVisibility latch) ok=%d",
                                    ue_wrap::Call(full, f) ? 1 : 0);
                        }
                    }
                }
            }
        }
    }
}

// The pause four of the five run-endings set before their delay (gameover_C, SKEL_C, birch_C,
// npc_angryErieFlesh_C all call SetGamePaused(true); the death chain never pauses). The travel
// they asked for is what used to undo it, through mainGamemode::transition's own
// SetGamePaused(false) -- and that hop no longer runs. coop/session/pause_guard owns this axis in
// the steady state, but its scope is Session::connected(), so a host with no client connected --
// which this lane has always counted as a session -- would be left in a paused world behind a
// black screen. One shot, here, as this episode's residue; the invariant stays pause_guard's.
void ClearRunEndPause() {
    if (!E::IsGamePaused()) return;
    const bool ok = E::SetGamePaused(false);
    UE_LOGI("death_revive: the run-ending paused the world and the travel that would have "
            "un-paused it was cancelled -- un-paused ok=%d", ok ? 1 : 0);
}

// Clear the damage indicator's four accumulators. Best-effort: not in the arm gate and not in
// the conjunction, since a player wearing red is alive and playable, and a flee to the menu over
// it would be worse. The acceptance test asserts it, so a regression stays visible. Returns the
// largest value found, or a negative number if the chain did not resolve.
float ClearDamageIndicator(float* outBefore = nullptr) {
    if (!ResolveHud() || g_hud.offPlayerInterface < 0 || g_hud.offDamageIndicator < 0 ||
        g_hud.offDmgUp < 0 || g_hud.offDmgDown < 0 ||
        g_hud.offDmgLeft < 0 || g_hud.offDmgRight < 0)
        return -1.f;
    void* gm = ue_wrap::world_singleton::Gamemode();
    if (!gm) return -1.f;
    void* ui = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(gm) +
                                               g_hud.offPlayerInterface);
    if (!ui || !R::IsLive(ui)) return -1.f;
    void* ind = *reinterpret_cast<void* const*>(reinterpret_cast<uint8_t*>(ui) +
                                                g_hud.offDamageIndicator);
    if (!ind || !R::IsLive(ind)) return -1.f;
    auto* base = reinterpret_cast<uint8_t*>(ind);
    const int32_t offs[4] = {g_hud.offDmgUp, g_hud.offDmgDown,
                             g_hud.offDmgLeft, g_hud.offDmgRight};
    // The value returned is read after the write: a completion test must not read back its own
    // write, and here the write is the whole operation. The caller reporting what it cleared gets
    // the pre-write value too.
    float before = 0.f;
    for (int32_t off : offs) {
        float* f = reinterpret_cast<float*>(base + off);
        if (*f > before) before = *f;
        *f = 0.f;
    }
    if (outBefore) *outBefore = before;
    float after = 0.f;
    for (int32_t off : offs) {
        const float v = *reinterpret_cast<const float*>(base + off);
        if (v > after) after = v;
    }
    return after;
}

// Expire the death's blood-loss effect. Add Player Damage also adds the bloodLoss effect, which
// spawns an effect_bloodLoss_C actor (it creates the ui_bloodLossBlur_C widget, the red wash
// over the world, independent of the damage indicator) tracked in
// gamemode.effects. Any lethal hit pins its duration at the 120 s cap at full strength, so
// every death leaves two minutes of red on a player restored to full health. The actor's own
// destroy verb is not called: time is set to 0 and the effect's own tick runs its natural
// expiry, so the gamemode's effect lists cannot desynchronise. Only bloodLoss: the death adds
// exactly this one effect, and the others are not the revive's to clear.
float ExpireBloodLoss(float* outWorstTime = nullptr) {
    void* cls = R::FindClass(L"effect_bloodLoss_C");
    if (!cls) return -1.f;
    static int32_t sOffTime = -2;
    if (sOffTime == -2) sOffTime = R::FindPropertyOffset(cls, L"time");
    if (sOffTime < 0) return -1.f;
    // Returns the live actor count, not the time: a version that returned the worst time seen
    // before zeroing read back its own write on the next call and declared the cleanup complete
    // while the actor and its blur widget could still stand. The actor's own tick
    // destroys it (its ReceiveDestroyed removes the blur widget), so only its absence answers.
    int live = 0;
    float worstTime = 0.f;
    for (void* a : R::FindObjectsByClass(L"effect_bloodLoss_C")) {
        if (!a || !R::IsLive(a)) continue;
        ++live;
        float* t = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(a) + sOffTime);
        if (*t > worstTime) worstTime = *t;
        *t = 0.f;
    }
    if (outWorstTime) *outWorstTime = worstTime;
    return static_cast<float>(live);
}

// The dead write. The game has no revive (dead := false exists nowhere in its bytecode), so this
// is the one value only we author. It goes last: while dead the player is invulnerable (Add
// Player Damage early-outs) and cannot quit, so the game's own flag protects the revive window.
bool ClearDeadFlag(void* pawn) {
    const int32_t off = g_deadByte.load(std::memory_order_relaxed);
    const uint8_t mask = g_deadMask.load(std::memory_order_relaxed);
    if (!pawn || !R::IsLive(pawn) || off < 0 || mask == 0) return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(pawn) + off;
    *p &= static_cast<uint8_t>(~mask);
    return (*p & mask) == 0;  // read BACK: wrote != holds
}

// False when the pawn's location cannot be read.
bool DistanceToTarget(void* pawn, const coop::shelter_spot::Target& t, float& out) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(pawn, at)) return false;
    const float dx = at.X - t.x;
    const float dy = at.Y - t.y;
    const float dz = at.Z - t.z;
    out = std::sqrt(dx * dx + dy * dy + dz * dz);
    return true;
}

// The revive: ten steps, then the conjunction, each verified by reading the world back rather
// than by the return of the call meant to cause it. A ten-step sequence cannot be pre-proven;
// what is cheaply resolvable is pre-flighted, the rest is read back, and the player leaves for
// the menu if the world disagrees.
bool RunRevive(coop::net::Session& session, void* pawn) {
    if (!pawn || !R::IsLive(pawn)) return false;

    // 1. The black screen, first because it is what the player is staring at; removing it does not
    //    perturb the chain.
    const bool blackCleared = ClearBlackScreen();

    // 1b. The damage indicator: an artifact the travel used to dispose of. Best-effort.
    float redBefore = 0.f;
    ClearDamageIndicator(&redBefore);

    // 1c. The latches the ending leaves that nothing disposes of. Best-effort; not a conjunction
    //     term.
    ReconcileRunEndLatches();
    // 1d. And the pause an ending set, which the cancelled travel no longer undoes.
    ClearRunEndPause();
    float bloodTimeBefore = 0.f;
    const float bloodActors = ExpireBloodLoss(&bloodTimeBefore);

    // The native reload used to reset the pawn's fire. This revive keeps the same pawn alive, so
    // the game's own end of a fire runs: the timer, the burning list and isBurning; the burn loop
    // then turns the flame off.
    const bool fireCleared = ue_wrap::engine::InvokeMainPlayerExtinguishFire(pawn);

    // 2. Health, before dead is cleared: while dead the player takes no damage, so the restore
    //    cannot race a hit. Full maxHealth, since a native death would have reloaded the save and
    //    there is no prior value to inherit; the game's own regen resumes from here.
    float maxHp = 100.f;
    if (!V::Read(V::Field::MaxHealth, &maxHp) || maxHp <= 0.f) maxHp = 100.f;
    const bool vitalsOk = V::Write(V::Field::Health, maxHp);

    // 3. Stand up. forceWakeup is the unconditional one: movement mode, capsule collision, camera
    //    and mesh re-attach, physics off, input on, isRagdoll false (which re-opens the pause gate)
    //    and control rotation; it never calls fallen(), so it cannot re-arm the chain. Not
    //    forceGetUp (a latent delay that re-reads dead) and not wakeup (refuses while dead).
    const bool wokeUp = E::ForceMainPlayerWakeup(pawn);

    // 4. Reposition to a floor point beside the base's bed (shelter_spot), not spawnLocation, which
    //    is just the transform at level start and can be kilometres from the corpse after a long
    //    session, and not the open-sky KPP, where the Bad Sun event kills the revived player again.
    //    The KPP is the fallback when no bed or NavMesh point is found.
    const coop::shelter_spot::Target target = coop::shelter_spot::Choose(pawn);
    g_lastTarget = target;
    const bool teleReported = coop::teleport_client::ApplyLocally(
        {target.x, target.y, target.z, 0.f, 0.f, 0.f});

    // 5. Only now the flag. (The menu-prep restore that used to sit here is gone with the writes
    //    it undid: cancelling the loadLevel body means they are never made.)
    const bool deadCleared = ClearDeadFlag(pawn);

    // The conjunction. The position is readable in the same frame as the write: the game's own
    // teleportWObackrooms reads the location back one statement after setting it.
    bool isRagdoll = false, deadNow = true;
    const bool haveState = E::ReadMainPlayerRagdollState(pawn, isRagdoll, deadNow);
    float hp = -1.f;
    const bool haveHp = V::Read(V::Field::Health, &hp);
    float dist = -1.f;   // -1: unread, never at the target
    const bool distRead = DistanceToTarget(pawn, target, dist);
    // The positional term is load-bearing: ApplyLocally has a tiered fallback, so its report says a
    // call succeeded, not that the player moved.
    const bool atTarget = distRead && dist <= kAtTargetToleranceCm;

    // The conjunction is about the player, not the screen. With blackCleared as a term, one run in
    // four saw the same-frame IsInViewport read after RemoveFromParent still true, and a living
    // player was thrown to the main menu over a widget that had not detached yet. The screen
    // artifacts are retried on the following pump ticks instead.
    float burnTime = -1.f;
    const bool haveBurnTime = V::Read(V::Field::BurningTime, &burnTime);
    float burning = 1.f;  // a Bool row reads 0 or 1; logged, not a term: the game does not show the flag
    const bool haveBurning = V::Read(V::Field::Burning, &burning);
    const bool ok = vitalsOk && haveBurnTime && burnTime <= 0.f &&
                    wokeUp && teleReported &&
                    deadCleared && haveState && !isRagdoll && !deadNow && haveHp && hp > 0.f &&
                    atTarget;

    UE_LOGI("death_revive: REVIVE %s after a run-ending authored by %ls -- vitals=%d wake=%d "
            "tele=%d deadClr=%d fireClr=%d burn=%.1f burning=%d "
            "| screen (retried, NOT a gate): black=%d dmgRed=%.2f bloodLoss=%.0f actor(s) @%.1fs "
            "| readback: ragdoll=%d dead=%d hp=%.1f target=%s distTarget=%.0f cm (tol %.0f)",
            ok ? "OK" : "FAILED",
            g_pendingAuthorClass.empty() ? L"(unrecorded)" : g_pendingAuthorClass.c_str(),
            vitalsOk ? 1 : 0, wokeUp ? 1 : 0,
            teleReported ? 1 : 0, deadCleared ? 1 : 0, fireCleared ? 1 : 0,
            haveBurnTime ? burnTime : -1.f, haveBurning ? static_cast<int>(burning) : -1,
            blackCleared ? 1 : 0, redBefore, bloodActors, bloodTimeBefore,
            haveState ? (isRagdoll ? 1 : 0) : -1, haveState ? (deadNow ? 1 : 0) : -1,
            haveHp ? hp : -1.f, coop::shelter_spot::KindName(target.kind), dist, kAtTargetToleranceCm);
    (void)session;
    return ok;
}

// How many pump ticks after a revive the screen cleanup is re-attempted, and how many ticks
// apart. The measured case needs ONE attempt; each is a no-op once the artifact is gone, and the
// run stops the moment all three read clear. The stride is not cosmetic: an attempt walks the
// whole GUObjectArray once, for the bloodLoss actors (the black screens come from the object
// index), so the stuck case -- an effect actor whose own tick never destroys it -- would spend
// 120 consecutive pump ticks walking a ~293k array. Same wall-clock window, an eighth of the
// walks.
constexpr int kScreenCleanupTicks = 120;
constexpr int kScreenCleanupStride = 8;
int g_screenCleanupLeft = 0;
// The black screen a peer's puppet's false death left on this viewport: its own window, so this
// machine's revive state is never touched by it.
std::atomic<bool> g_puppetResidue{false};
std::atomic<bool> g_travelResidue{false};
int g_puppetBlackLeft = 0;

// What covers the view after a revive, logged at the screen cleanup's end and again 5 s later: a field client's
// screen stayed black after repeated deaths while every cleanup read clear, and the drill never reproduced it. It
// reads the object index and says what it could not read: "unreadable" counts the widgets of each class whose
// IsInViewport could not be asked, and listed=0 means the index was not seeded or could not be brought to this
// instant. A black screen on the viewport, an unread black screen, or a view that could not be listed is a warning
// (not known clear); a blur read gap is not. The first reading arms the second.
void LogScreenCensus(const char* when, bool armSecond) {
    const ue_wrap::engine::ScreenState s = ue_wrap::engine::ReadScreenState();
    const bool covered = s.blackOnScreen > 0 || s.blackUnreadable > 0 || !s.listed;
    UE_LOG_AT(covered ? ::ue_wrap::log::Level::Warn : ::ue_wrap::log::Level::Info,
                          "death_revive: screen census %s -- blackScreen_C live=%d on viewport=%d unreadable=%d | "
                          "bloodLoss blur on viewport=%d "
                          "unreadable=%d | listed=%d | view target=%ls",
                          when, s.blackLive, s.blackOnScreen, s.blackUnreadable, s.blurOnScreen, s.blurUnreadable,
                          s.listed ? 1 : 0, s.viewTarget.empty() ? L"?" : s.viewTarget.c_str());
    g_screenCensusAtMs.store(armSecond ? ::GetTickCount64() + 5000 : 0, std::memory_order_relaxed);
}

// Re-attempt the three screen artifacts until they are provably gone; true when nothing is
// left. Idempotent; each attempt drains the object index once (the black screens) and looks a
// class up per artifact.
bool TickScreenCleanup() {
    const bool black = ClearBlackScreen();
    const float red = ClearDamageIndicator();
    const float bloodActors = ExpireBloodLoss();
    return black && red <= 0.f && bloodActors <= 0.f;
}

// The failure exit. The flee's teardown includes Session::Stop, which is exactly what stands the
// seam down (its session test), and the flee travels through mainGamemode::transition rather than
// loadLevel, so it never reaches the seam at all.
void GiveUpAndLeave(coop::net::Session& session, const char* why) {
    g_armed.store(false, std::memory_order_release);
    g_revivePending.store(false, std::memory_order_release);
    g_cancelAtMsAtomic.store(0, std::memory_order_release);
    UE_LOGW("death_revive: %s -- falling back to the main-menu flee", why);
    coop::net_pump::FleeToMainMenuOnDeath(session, why);
}

}  // namespace

void Install(coop::net::Session* session) {
    // The cached Session is always refreshed: the arm and ReviveAvailable read it.
    g_session.store(session, std::memory_order_release);
}

const char* ReviveMissing() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!g_verbsResolved.load(std::memory_order_acquire)) return "the revive's verbs are not resolved";
    if (g_deadByte.load(std::memory_order_relaxed) < 0) return "the dead flag's offset is not known yet";
    if (!s || !s->running()) return "no session is running";
    return nullptr;
}

bool ReviveAvailable() { return ReviveMissing() == nullptr; }

void NoteRunEndSeamReady(bool ready) { g_seamReady.store(ready, std::memory_order_release); }

long long ArmReadyAfterPawnMs() { return g_armReadyAfterPawnMs.load(std::memory_order_acquire); }

void NoteRunEndCancelled(void* author, const wchar_t* authorClass, bool authorIsLocalPawn) {
    (void)author;
    g_pendingAuthorClass = authorClass ? authorClass : L"";
    g_pendingAuthorIsLocalPawn = authorIsLocalPawn;
    g_revivePending.store(true, std::memory_order_release);
    // The clock is stamped at the cancel, not by the pump: the watchdog must bound "a travel was
    // cancelled and the pump never came back", and a deadline armed by the pump cannot bound a
    // failure of the pump.
    g_cancelAtMsAtomic.store(::GetTickCount64(), std::memory_order_release);
}

bool ClearBlackScreenNow() { return ClearBlackScreen(); }

void NotePeerPuppetRunEndCancelled() { g_puppetResidue.store(true, std::memory_order_release); }
void NoteSubLevelTravelRefused() { g_travelResidue.store(true, std::memory_order_release); }

void OnSessionStart() {
    // Not the game thread (see the window's own note): every field it touches here is atomic.
    g_pawnFirstMs.store(0, std::memory_order_relaxed);
    g_armReadyAfterPawnMs.store(-1, std::memory_order_release);
    for (std::atomic<long long>* s : {&g_tSeam, &g_tVerbs, &g_tSession, &g_tDeadOff})
        s->store(-1, std::memory_order_relaxed);
    g_armed.store(false, std::memory_order_release);
    g_revivePending.store(false, std::memory_order_release);
    g_cancelAtMsAtomic.store(0, std::memory_order_release);
    g_puppetResidue.store(false, std::memory_order_release);
    g_travelResidue.store(false, std::memory_order_release);
    g_puppetBlackLeft = 0;
    g_wasDead = false;
    g_reviveRanThisDeath = false;
    g_lastReviveOk = false;
    g_lastTarget = {};
    coop::shelter_spot::OnSessionStart();
    g_cancelAtMs = 0;
    g_screenCleanupLeft = 0;
    g_screenCensusAtMs.store(0, std::memory_order_relaxed);
    g_pendingAuthorClass.clear();
    g_pendingAuthorIsLocalPawn = false;
}

void Tick(coop::net::Session& session, void* localPawn) {
    Install(&session);  // idempotent; also refreshes the cached Session pointer

    // The dead byte and mask, resolved once (the layout is stable per game build) through
    // FindBoolProperty rather than the plain-byte read the sender path uses: this side writes it,
    // and a masked field shares its byte.
    if (g_deadByte.load(std::memory_order_relaxed) < 0 && localPawn && R::IsLive(localPawn)) {
        int32_t b = -1; uint8_t m = 0;
        if (R::FindBoolProperty(R::ClassOf(localPawn), L"dead", b, m)) {
            g_deadMask.store(m, std::memory_order_relaxed);
            g_deadByte.store(b, std::memory_order_release);
        }
    }

    const bool verbsOk = ResolveVerbs();

    // The arm's terms, read ONCE and used twice -- by the window latch just below and by the edge
    // decision further down. Two readings of "can this death be answered" could disagree across
    // the ticks between them, and the instrument that reports the window would then be measuring
    // something other than the decision it describes.
    const bool seamReady = g_seamReady.load(std::memory_order_acquire);
    const bool sessionLive = session.running();
    const bool deadOffsetKnown = g_deadByte.load(std::memory_order_relaxed) >= 0;
    const bool armReady = seamReady && verbsOk && sessionLive && deadOffsetKnown;

    // THE WINDOW. Every term above is a readiness term -- the seam's watch and its two author
    // classes, the revive's verbs, a live session, the dead flag's offset -- and none of them is
    // true the instant a player can first die. A death inside that span is NOT armed, so
    // net_pump's flee tears the coop state down and travels to the menu, which is the whole of
    // the symptom a field report describes. It is no role asymmetry -- neither Install nor Tick
    // tests the role -- but a client reaches its own pawn later than a host does, so a client
    // meets the window more often. It is stamped once per session and logged, which puts the
    // number in a field log where no drill can go.
    if (localPawn && g_pawnFirstMs.load(std::memory_order_relaxed) == 0)
        g_pawnFirstMs.store(::GetTickCount64(), std::memory_order_relaxed);
    const uint64_t pawnAt = g_pawnFirstMs.load(std::memory_order_relaxed);
    if (pawnAt != 0 && g_armReadyAfterPawnMs.load(std::memory_order_relaxed) < 0) {
        const long long now = static_cast<long long>(::GetTickCount64() - pawnAt);
        auto stamp = [now](std::atomic<long long>& slot, bool term) {
            if (term && slot.load(std::memory_order_relaxed) < 0)
                slot.store(now, std::memory_order_relaxed);
        };
        stamp(g_tSeam, seamReady);
        stamp(g_tVerbs, verbsOk);
        stamp(g_tSession, sessionLive);
        stamp(g_tDeadOff, deadOffsetKnown);
        if (armReady) {
            g_armReadyAfterPawnMs.store(now, std::memory_order_release);
            UE_LOGI("death_revive: the arm is READY +%lld ms after the local pawn first ticked "
                    "(seam +%lld, verbs +%lld, session +%lld, deadOffset +%lld) -- a death before "
                    "that point could not have been answered and the pump's flee would have ended "
                    "the session, so the largest term is what a fix has to move",
                    now, g_tSeam.load(std::memory_order_relaxed),
                    g_tVerbs.load(std::memory_order_relaxed),
                    g_tSession.load(std::memory_order_relaxed),
                    g_tDeadOff.load(std::memory_order_relaxed));
        }
    }

    bool isRagdoll = false, dead = false;
    const bool haveState = localPawn && E::ReadMainPlayerRagdollState(localPawn, isRagdoll, dead);

    // The arm decision, on the rising edge of dead: about ten seconds before the travel, and the same decision as whether
    // net_pump flees. It answers ONLY for the death chain -- the five run-endings that never set `dead` reach the seam
    // without ever passing here, and the pump has no flee to stand down for them.
    if (haveState && dead && !g_wasDead) {
        coop::local_death_edge::Announce();   // a seat the player holds is given up
        g_reviveRanThisDeath = false;
        if (armReady) {
            g_armed.store(true, std::memory_order_release);
            UE_LOGI("death_revive: local death ARMED -- the native death runs to completion "
                    "(~10 s: sound, black screen at +5 s) and its travel will be cancelled");
        } else {
            g_armed.store(false, std::memory_order_release);
            UE_LOGW("death_revive: local death NOT armed (seam=%d verbs=%d session=%d deadOff=%d) "
                    "-- net_pump's flee handles this death",
                    seamReady ? 1 : 0, verbsOk ? 1 : 0,
                    session.running() ? 1 : 0,
                    g_deadByte.load(std::memory_order_relaxed));
        }
    }
    if (haveState && !dead && g_wasDead) {
        // The death ended; disarmed so the pump's flee owns the next one if the seam has gone.
        g_armed.store(false, std::memory_order_release);
        g_cancelAtMs = 0;
    }
    if (haveState) g_wasDead = dead;

    // A refused sub-level travel: the pause now, and its black screen below.
    if (g_travelResidue.exchange(false, std::memory_order_acq_rel)) {
        g_puppetBlackLeft = kScreenCleanupTicks;
        ClearRunEndPause();
    }

    // A peer's puppet's refused run-ending: only its black screen, retried on the cleanup stride.
    if (g_puppetResidue.exchange(false, std::memory_order_acq_rel)) g_puppetBlackLeft = kScreenCleanupTicks;
    if (g_puppetBlackLeft > 0) {
        const int tick = kScreenCleanupTicks - g_puppetBlackLeft--;
        if (tick % kScreenCleanupStride == 0 && ClearBlackScreen()) {
            g_puppetBlackLeft = 0;
            UE_LOGI("death_revive: a refused travel left no black screen here (checked after %d "
                    "tick(s))", tick + 1);
        }
    }

    // The deferred revive.
    if (g_revivePending.load(std::memory_order_acquire)) {
        if (g_cancelAtMs == 0) {
            g_cancelAtMs = ::GetTickCount64();
            UE_LOGI("death_revive: the run-ending travel was cancelled -- the world is kept; "
                    "reviving on this pump task");
        }
        if (!localPawn || !R::IsLive(localPawn)) {
            if (::GetTickCount64() - g_cancelAtMs > kReviveDeadlineMs)
                GiveUpAndLeave(session, "no local pawn to revive after the travel was cancelled");
            return;
        }
        g_revivePending.store(false, std::memory_order_release);
        g_reviveRanThisDeath = true;
        g_lastReviveOk = RunRevive(session, localPawn);
        if (g_lastReviveOk) coop::revive_protection::Begin(localPawn);
        if (g_lastReviveOk) {
            g_armed.store(false, std::memory_order_release);
            g_cancelAtMs = 0;
            g_cancelAtMsAtomic.store(0, std::memory_order_release);
            g_screenCleanupLeft = kScreenCleanupTicks;
        } else {
            GiveUpAndLeave(session, "the revive did not complete its conjunction");
        }
        return;
    }

    const uint64_t censusDue = g_screenCensusAtMs.load(std::memory_order_relaxed);
    if (censusDue != 0 && ::GetTickCount64() >= censusDue)
        LogScreenCensus("5 s after the cleanup", false);
    // The screen artifacts, retried until gone; after the pending-revive block and outside every gate above it, since it
    // must keep running once the death is over. The window counts every tick and an attempt runs on each stride-th one,
    // so a failed attempt is followed by the next a stride later, and the window closes on its last tick.
    if (g_screenCleanupLeft > 0) {
        const int tick = kScreenCleanupTicks - g_screenCleanupLeft--;  // 0 on the revive's first tick
        if (tick % kScreenCleanupStride == 0 && TickScreenCleanup()) {
            UE_LOGI("death_revive: screen cleanup complete (black screen, damage indicator and "
                    "bloodLoss all clear) after %d of %d retry ticks", tick + 1, kScreenCleanupTicks);
            g_screenCleanupLeft = 0;
            g_screenCleanupsEnded.fetch_add(1, std::memory_order_relaxed);
            LogScreenCensus("at the cleanup's end", true);
        } else if (g_screenCleanupLeft == 0) {
            g_screenCleanupsEnded.fetch_add(1, std::memory_order_relaxed);
            LogScreenCensus("at the cleanup's end", true);
            UE_LOGW("death_revive: screen cleanup did NOT finish in %d ticks -- the player is "
                    "alive and playable but something red or black may still be on screen. "
                    "This is deliberately NOT a reason to leave the world.",
                    kScreenCleanupTicks);
        }
    }

    // The deadline: an armed death still holding dead this long after the cancelled travel is a
    // failure, and the player has no manual exit while dead, so this is their exit.
    if (g_cancelAtMs != 0 && haveState && dead && g_reviveRanThisDeath &&
        ::GetTickCount64() - g_cancelAtMs > kReviveDeadlineMs) {
        GiveUpAndLeave(session, "still dead past the revive deadline");
    }
}

void Watchdog() {
    // The one failure this lane cannot have: a travel cancelled, then nothing. The revive runs
    // from Tick, which net_pump calls only while a session runs and the local death is unhandled;
    // if that stops between the cancel and the revive, the pending flag is never consumed, the
    // pump's deadline never starts, and the player is stranded in a world we refused to leave,
    // with no pause menu. A failure of Tick cannot be covered inside Tick, nor inside the same
    // posted composite, so this runs on the thread that posts it.
    if (!g_revivePending.load(std::memory_order_acquire)) return;
    const uint64_t at = g_cancelAtMsAtomic.load(std::memory_order_acquire);
    if (at == 0) return;
    if (::GetTickCount64() - at <= kWatchdogDeadlineMs) return;

    // The flag is taken first so this fires once; the flee is posted to the game thread, since
    // every op inside it is game-thread-only.
    g_revivePending.store(false, std::memory_order_release);
    g_cancelAtMsAtomic.store(0, std::memory_order_release);
    g_armed.store(false, std::memory_order_release);
    UE_LOGE("death_revive: WATCHDOG -- a run-ending travel was cancelled %llu ms ago and no "
            "revive ever ran (the pump stopped ticking between the cancel and the revive). "
            "Leaving the world rather than stranding a player with no pause menu.",
            static_cast<unsigned long long>(kWatchdogDeadlineMs));
    ue_wrap::game_thread::Post([] {
        if (coop::net::Session* s = g_session.load(std::memory_order_acquire))
            coop::net_pump::FleeToMainMenuOnDeath(*s, "revive never ran after a cancelled travel");
    });
}

bool ArmedForThisDeath() { return g_armed.load(std::memory_order_acquire); }
bool LastReviveSucceeded() { return g_lastReviveOk; }
coop::shelter_spot::Target LastReviveTarget() { return g_lastTarget; }

uint32_t ScreenCleanupsEnded() { return g_screenCleanupsEnded.load(std::memory_order_relaxed); }

bool ReconcileDisabled() {
    static const bool s = (coop::config::ReadEnv("VOTVCOOP_DEATH_NO_RECONCILE") == "1");
    return s;
}

}  // namespace coop::death_revive
