// coop/player/death_screen.cpp -- see coop/player/death_screen.h.

#include "coop/player/death_screen.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/screen_state.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::death_screen {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace P = ue_wrap::profile;

// The widget the death chain adds at +5 s. It has no function or ubergraph export; the level
// travel is what disposes of it, so a cancelled travel keeps a permanent black screen unless it
// is removed. RemoveFromParent detaches rather than destroys, so the completion test is
// IsInViewport, never findability.
constexpr const wchar_t* kBlackScreenClass = ue_wrap::profile::name::BlackScreenWidgetClass;

// ESlateVisibility::Collapsed: ui_damageIndicator_C authors dmg_full Collapsed and only the
// death branch of its Tick ever writes Visible, so the restore value is a constant off the asset.
constexpr uint8_t kSlateCollapsed = 1;

std::atomic<uint32_t> g_screenCleanupsEnded{0};  // revives whose screen cleanup ended, cleared or given up
std::atomic<uint64_t> g_screenCensusAtMs{0};  // when the second census after a revive's cleanup is due, or 0
int g_screenCleanupLeft = 0;  // ticks left in the open window; plain, and reset from the session's thread

// Cached verbs, resolved together once.
struct Verbs {
    bool  resolved = false;
    bool  ok = false;
    void* removeFromParent = nullptr;  // UWidget::RemoveFromParent
    void* isInViewport = nullptr;      // UUserWidget::IsInViewport
    void* setVisibility = nullptr;     // UWidget::SetVisibility
};
Verbs g_verbs;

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
    // CollapseDamageFull().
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

// What covers the view after a revive, logged at the screen cleanup's end and again 5 s later: a field client's
// screen stayed black after repeated deaths while every cleanup read clear, and the drill never reproduced it. It
// reads the object index and says what it could not read: "unreadable" counts the widgets of each class whose
// IsInViewport could not be asked, and listed=0 means the index was not seeded or could not be brought to this
// instant. A black screen on the viewport, an unread black screen, or a view that could not be listed is a warning
// (not known clear); a blur read gap is not. The first reading arms the second.
void LogScreenCensus(const char* when, bool armSecond) {
    const ue_wrap::engine::ScreenState s = ue_wrap::engine::ReadScreenState();
    const bool covered = s.blackOnScreen > 0 || s.blackUnreadable > 0 || s.gameOverLive > 0 || s.gameOverOnScreen > 0 ||
                         s.gameOverUnreadable > 0 || !s.listed;
    UE_LOG_AT(covered ? ::ue_wrap::log::Level::Warn : ::ue_wrap::log::Level::Info,
                          "death_revive: screen census %s -- blackScreen_C live=%d on viewport=%d unreadable=%d | "
                          "game over live=%d on viewport=%d unreadable=%d | bloodLoss blur on viewport=%d "
                          "unreadable=%d | listed=%d | view target=%ls",
                          when, s.blackLive, s.blackOnScreen, s.blackUnreadable, s.gameOverLive, s.gameOverOnScreen,
                          s.gameOverUnreadable, s.blurOnScreen, s.blurUnreadable,
                          s.listed ? 1 : 0, s.viewTarget.empty() ? L"?" : s.viewTarget.c_str());
    g_screenCensusAtMs.store(armSecond ? ::GetTickCount64() + 5000 : 0, std::memory_order_relaxed);
}

// Re-attempt the four screen artifacts until they are provably gone; true when nothing is
// left. Idempotent; each attempt drains the object index twice (the game-over sequences and the black
// screens; the second finds nothing new) and looks a class up per artifact.
bool TickScreenCleanup() {
    const bool gameOver = ClearGameOver();
    const bool black = ClearBlackScreen();
    const float red = ClearDamageIndicator();
    const float bloodActors = ExpireBloodLoss();
    return gameOver && black && red <= 0.f && bloodActors <= 0.f;
}

}  // namespace

// FindFunction is exact-owner, so each engine verb resolves off the class that declares it:
// Widget for RemoveFromParent and SetVisibility, UserWidget for IsInViewport. Off the BP class
// they return null. Both classes are one index lookup, a miss included, so this is asked every tick
// until they are listed and settles then: a verb a loaded class lacks is a fact of this game build
// and turns the revive off, said once.
bool Resolve() {
    if (g_verbs.resolved) return g_verbs.ok;
    void* const widgetCls = ue_wrap::object_index::ClassByName(P::name::WidgetClass);
    void* const userWidgetCls = ue_wrap::object_index::ClassByName(P::name::UserWidgetClass);
    if (!widgetCls || !userWidgetCls) return false;
    Verbs v;
    v.removeFromParent = R::FindFunction(widgetCls, L"RemoveFromParent");
    v.setVisibility = R::FindFunction(widgetCls, P::name::WidgetSetVisibilityFn);
    v.isInViewport = R::FindFunction(userWidgetCls, L"IsInViewport");
    v.resolved = true;
    v.ok = v.removeFromParent && v.isInViewport && v.setVisibility;
    g_verbs = v;
    if (!v.ok) {
        UE_LOGW("death_revive: a revive verb is missing on its loaded class (remove=%p inViewport=%p setVis=%p) "
                "-- the revive is off for this game build", v.removeFromParent, v.isInViewport, v.setVisibility);
        return false;
    }
    UE_LOGI("death_revive: revive verbs resolved (remove=%p inViewport=%p setVis=%p)",
            v.removeFromParent, v.isInViewport, v.setVisibility);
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

bool ClearGameOver() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::death_gameover_off);  // [dev] the red
    return off || ue_wrap::engine::TakeDownGameOver();
}

// The one latch the ENDING itself writes: ui_damageIndicator_C.dmg_full.Visibility. The Tick's death
// branch sets it Visible while the widget authors it Collapsed, and the alive path never writes it, so
// once dead for a single tick a full-screen red image draws over everything for good.
void CollapseDamageFull() {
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

// Clear the damage indicator's four accumulators. Best-effort: not in the arm gate and not in
// the conjunction, since a player wearing red is alive and playable, and a flee to the menu over
// it would be worse. The acceptance test asserts it, so a regression stays visible. Returns the
// largest value found, or a negative number if the chain did not resolve.
float ClearDamageIndicator(float* outBefore) {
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
float ExpireBloodLoss(float* outWorstTime) {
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

void BeginCleanup() { g_screenCleanupLeft = kScreenCleanupTicks; }

void TickCleanup() {
    const uint64_t censusDue = g_screenCensusAtMs.load(std::memory_order_relaxed);
    if (censusDue != 0 && ::GetTickCount64() >= censusDue)
        LogScreenCensus("5 s after the cleanup", false);
    // The window counts every tick and an attempt runs on each stride-th one, so a failed attempt is followed by the
    // next a stride later, and the window closes on its last tick.
    if (g_screenCleanupLeft > 0) {
        const int tick = kScreenCleanupTicks - g_screenCleanupLeft--;  // 0 on the revive's first tick
        if (tick % kScreenCleanupStride == 0 && TickScreenCleanup()) {
            UE_LOGI("death_revive: screen cleanup complete (black screen, game over, damage "
                    "indicator and bloodLoss all clear) after %d of %d retry ticks", tick + 1, kScreenCleanupTicks);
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
}

uint32_t CleanupsEnded() { return g_screenCleanupsEnded.load(std::memory_order_relaxed); }

void OnSessionStart() {
    g_screenCleanupLeft = 0;
    g_screenCensusAtMs.store(0, std::memory_order_relaxed);
}

}  // namespace coop::death_screen
