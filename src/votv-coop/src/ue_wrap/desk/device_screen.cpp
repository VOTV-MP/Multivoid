// ue_wrap/desk/device_screen.cpp -- see ue_wrap/desk/device_screen.h.

#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/sat_console.h"  // a SAT console's claim is its panel's

#include "ue_wrap/core/caller_locals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/prop.h"

#include <cmath>
#include <cstdint>
#include <cwchar>

namespace ue_wrap::device_screen {
namespace {

namespace R  = ue_wrap::reflection;
namespace RO = ue_wrap::reflected_offset;
namespace P  = ue_wrap::profile;

// FHitResult sub-offsets (ENGINE struct, 4.27-stable -- not BP-recook-volatile,
// so a local constant per the reflected_offset.h doctrine; single consumer).
// FHitResult is 0x88; `TWeakObjectPtr<AActor> Actor` sits at +0x68 as
// {int32 ObjectIndex, int32 ObjectSerialNumber}; the canonical NULL weakptr is
// caller_locals::kNullWeakObjectPtr. (RE doc U4: layout consistent with the dumped
// FHitResult size 0x88.)
constexpr int32_t kFHitResult_Actor = 0x68;

// Cached UClass pointers. BP classes load with their content (several only
// when their sublevel/asset streams in), so each slot lazily fills on the
// throttled resolve pass below and stays null until then. A null slot simply
// never matches -- correct: a device whose class hasn't loaded locally cannot
// be aimed at locally either. Class identity is an EXACT ClassOf match (none
// of the 8 device BPs nor the 7 widgets are subclassed -- RE census).
struct ClassSlot { const wchar_t* name; void* cls; };

// Widget classes (the activeInterface side). Fixed singleton keys except the
// last two (per-instance widgets -> owner-resolved position keys).
ClassSlot g_widgets[] = {
    { L"ui_consolesAtlas_C",            nullptr },  // -> "desk"
    { L"ui_console_C",                  nullptr },  // -> "sat_<panel>"
    { L"ui_radar_C",                    nullptr },  // -> "radar"
    { L"ui_reactor_C",                  nullptr },  // -> "reactor"
    { L"ui_laptop_C",                   nullptr },  // -> "laptop"
    { L"uiwindow_transformerScreens_C", nullptr },  // -> "tfmr:<posKey>"
    { L"ui_arcade_invaders_C",          nullptr },  // -> "arcade:<posKey>"
};
const wchar_t* const g_widgetKeys[] = {
    L"desk", nullptr, L"radar", L"reactor", L"laptop", nullptr, nullptr };  // the SAT console's key is its panel's (SatKey)

// Device actor classes (the aim/deny side).
ClassSlot g_devices[] = {
    { L"analogDScreenTest_C",  nullptr },  // -> "desk"
    { L"panel_SATconsole_C",   nullptr },  // -> "sat_<panel>"
    { L"panel_radar_C",        nullptr },  // -> "radar"
    { L"panel_reactor_C",      nullptr },  // -> "reactor"
    { L"laptop_C",             nullptr },  // -> "laptop"
    { L"prop_portablePc_C",    nullptr },  // -> "laptop" (same shared widget)
    { L"transformerMGPanel_C", nullptr },  // -> "tfmr:<posKey>"
    { L"prop_arcade_C",        nullptr },  // -> "arcade:<posKey>"
};
const wchar_t* const g_deviceKeys[] = {
    L"desk", nullptr, L"radar", L"reactor", L"laptop", L"laptop", nullptr, nullptr };  // as above: SatKey

void* g_setActiveInterfaceFn = nullptr;
// mainPlayer_C::isActiveINterface3D, resolved as a bool property because a BP bool can share its
// byte with siblings. ForceExitInterface passes the player's LIVE value through, the way the
// game's own forced exit does.
int32_t g_off3D = -1;
uint8_t g_mask3D = 0;
// Per-instance widget backref fields (FindPropertyOffset, recook-robust).
int32_t g_offTfmrWidgetInst = -1;   // transformerMGPanel_C::widgetInst
int32_t g_offArcadeScrWidge = -1;   // prop_arcade_C::scrWidge

class_ready::Group* g_playerGroup = nullptr;

// CORE resolve only (player class + setActiveInterface fn + the activeInterface/lookAt/HitResult
// offsets), by class_ready when mainPlayer_C is loaded, and again when it is listed anew. The device
// and widget CLASS pointers are NOT resolved here: they resolve lazily at the interaction edge
// (FillDeviceSlotFromClass / FillWidgetSlotFromClass below).
//
// WHY the split. A per-2 s `for (d : g_devices) if (!d.cls) d.cls = FindClass(d.name)` loop
// name-walked all ~237k UObjects every 2 s for any class that had not loaded -- and the BUYABLE
// props (prop_arcade_C / prop_portablePc_C) only load when PURCHASED, so an un-bought one walked
// FOREVER: ~30 ms every 2 s, the measured device half of a steady hitch. A settle-bound
// poll-stop would strand a genuinely late buy; resolving from a live instance's ClassOf at the
// edge is walk-free AND late-buy-safe by construction, since you cannot aim at or enter a device
// that does not exist, and the instant it does ClassOf resolves it inline, before the claim
// check in the SAME dispatch. It was a real walk, just a class-resolution walk rather than an
// instance-index one, so the fix is edge-resolve and not an incremental object scan.
// Refused when the verb or one of the three offsets (read through reflected_offset, which answers by the
// class's name) is missing: the lane stays off for this listing.
bool OnPlayerReady(void*, void* const* classes) {
    void* const playerCls = classes[0];
    g_setActiveInterfaceFn = R::FindFunction(playerCls, L"setActiveInterface");
    if (g_setActiveInterfaceFn)
        UE_LOGI("device_screen: setActiveInterface resolved (force-exit ready)");
    g_off3D = -1;
    g_mask3D = 0;
    if (!R::FindBoolProperty(playerCls, L"isActiveINterface3D", g_off3D, g_mask3D))
        UE_LOGW("device_screen: mainPlayer_C::isActiveINterface3D unresolved -- a force-exit "
                "will collapse a world-space panel's widget");
    const bool core = g_setActiveInterfaceFn &&
                      RO::MainPlayer_activeInterface() >= 0 &&
                      RO::MainPlayer_lookAtActor() >= 0 &&
                      RO::MainPlayer_HitResult() >= 0;
    if (!core) {
        UE_LOGW("device_screen: the player's activeInterface, lookAt or HitResult is missing -- the device "
                "screen lane stays off for this listing");
        g_setActiveInterfaceFn = nullptr;
        return false;
    }
    UE_LOGI("device_screen: core resolved (activeInterface=0x%X lookAt=0x%X hit=0x%X); device/widget "
            "classes resolve lazily at the interaction edge",
            RO::MainPlayer_activeInterface(), RO::MainPlayer_lookAtActor(), RO::MainPlayer_HitResult());
    return true;
}

// The verb and the bool's offset are the listing's own; the device and widget classes the edge cached are dropped with
// them, and fill again from the next live instance.
void OnPlayerGone(void*) {
    g_setActiveInterfaceFn = nullptr;
    g_off3D = -1;
    g_mask3D = 0;
    g_offTfmrWidgetInst = g_offArcadeScrWidge = -1;
    for (auto& d : g_devices) d.cls = nullptr;
    for (auto& w : g_widgets) w.cls = nullptr;
}

// ---- Edge-lazy class resolution ------------------------------------------
// Fill a device/widget cache slot DIRECTLY from a live instance's ClassOf -- the aimed/entered
// object IS an instance of its class, so ClassOf(obj) is the exact UClass with NO GUObjectArray
// walk. Exact-name match into the fixed slot list; idempotent (early-out if already cached).
// Exact match is correct because none of the 8 device / 7 widget BPs is subclassed, measured by
// a census over the reflection dump, and it is behaviour-IDENTICAL to the prior exact-ClassOf
// comparison the deny gate already relied on. Called only at the interaction EDGE (E-press deny
// / activeInterface rising edge), never per-tick.
void FillDeviceSlotFromClass(void* cls) {
    if (!cls) return;
    for (auto& d : g_devices) if (d.cls == cls) return;  // already cached
    const std::wstring nm = R::ToString(R::NameOf(cls));
    for (size_t i = 0; i < 8; ++i) {
        if (g_devices[i].cls || nm != g_devices[i].name) continue;
        g_devices[i].cls = cls;
        if (i == 6) g_offTfmrWidgetInst = R::FindPropertyOffset(cls, L"widgetInst");
        if (i == 7) g_offArcadeScrWidge = R::FindPropertyOffset(cls, L"scrWidge");
        UE_LOGI("device_screen: device class '%ls' resolved at edge (lazy, no walk)", nm.c_str());
        return;
    }
}
void FillWidgetSlotFromClass(void* cls) {
    if (!cls) return;
    for (auto& w : g_widgets) if (w.cls == cls) return;  // already cached
    const std::wstring nm = R::ToString(R::NameOf(cls));
    for (auto& w : g_widgets) {
        if (w.cls || nm != w.name) continue;
        w.cls = cls;
        UE_LOGI("device_screen: widget class '%ls' resolved at edge (lazy, no walk)", nm.c_str());
        return;
    }
}
// The per-instance device classes (transformer [6] / arcade [7]) map a per-instance widget back
// to its owning actor through FindOwnerByWidgetField, which needs the backref OFFSET and so
// needs the device class. The E-press deny path normally resolves this first (OnUseInputPre ->
// ClassifyDeviceActorClaimKey), but to guarantee NO bypass -- any enter that skips the deny path
// -- resolve it here too: ONE edge-rate FindClass on an actual enter, where the device provably
// exists, so it resolves in a single walk and caches. This is not the removed per-2 s poll; it
// is a once-ever resolve on real interaction.
void EnsurePerInstanceDevice(size_t i) {
    if (g_devices[i].cls) return;
    g_devices[i].cls = R::FindClass(g_devices[i].name);
    if (!g_devices[i].cls) return;
    if (i == 6) g_offTfmrWidgetInst = R::FindPropertyOffset(g_devices[i].cls, L"widgetInst");
    if (i == 7) g_offArcadeScrWidge = R::FindPropertyOffset(g_devices[i].cls, L"scrWidge");
    UE_LOGI("device_screen: per-instance device '%ls' resolved at enter edge", g_devices[i].name);
}

// Quantized-position identity for the per-instance devices (the turbine PosKey shape; both
// transformer panels and arcade props sit still in play -- the arcade is a physics prop, but its
// key need only be stable while someone is INSIDE it, which freezes the player and leaves the
// cabinet parked).
//
// FORMAT BUDGET: the key must fit WireKey.data (31 chars) BY CONSTRUCTION -- WireKeyFromString
// truncates silently, and a truncated wire key would mismatch the receiver's locally-computed
// full key, silently disabling the deny gate for that device. Prefixes are 4 chars ("arc_" /
// "tfm_", no "t_" infix): worst case 4 + 3x(8-char signed coord) + 2 separators = 30 chars at
// +/-100 km world coords, beyond any UE4 float world. The defensive WARN below catches the
// impossible anyway.
constexpr double kPosGrid = 10.0;  // cm
std::wstring PosKey(const wchar_t* prefix, void* actor) {
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(actor, loc)) return {};   // no read, no key
    auto q = [](float v) -> long { return std::lround(static_cast<double>(v) / kPosGrid); };
    std::wstring k = prefix;
    k += std::to_wstring(q(loc.X)); k += L'_';
    k += std::to_wstring(q(loc.Y)); k += L'_';
    k += std::to_wstring(q(loc.Z));
    if (k.size() > 31) {
        static bool sWarned = false;
        if (!sWarned) {
            sWarned = true;
            UE_LOGW("device_screen: PosKey '%ls' exceeds the 31-char WireKey budget -- "
                    "claims for this device will not match across peers", k.c_str());
        }
    }
    return k;
}

// The identity of a prop that hosts an editor (a notebook, a drawable paper): the prefix and the
// FNV-1a hash of the prop's Key, 21 chars, inside the 31-char WireKey budget, the same on every peer
// because the Key is. Empty for a prop with no Key, as PosKey is for an actor with no place.
// A SAT console's claim: its panel's placed name, hashed so the key fits the wire's 31 characters (a name runs
// past 40, and a cut name would give two consoles one key).
std::wstring SatKey(void* panel) {
    const std::wstring name = ue_wrap::sat_console::PanelName(panel);
    uint64_t h = 1469598103934665603ull;
    for (wchar_t ch : name) { h ^= static_cast<uint16_t>(ch); h *= 1099511628211ull; }
    wchar_t key[32]{};
    swprintf_s(key, L"sat_%016llx", static_cast<unsigned long long>(h));
    return key;
}

// Resolve the owning actor of a per-instance widget by matching the device's
// widget backref field over the (few) live instances. Edge-rate only (claim
// classification), never per-tick.
void* FindOwnerByWidgetField(const wchar_t* className, int32_t fieldOff, void* widget) {
    if (fieldOff < 0) return nullptr;
    for (void* obj : R::FindObjectsByClass(className)) {
        if (!obj || !R::IsLive(obj)) continue;
        void* w = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(obj) + fieldOff);
        if (w == widget) return obj;
    }
    return nullptr;
}

// The one-slot PRE/POST aim save (door Active-gate shape; GT-only by
// dispatch construction).
struct SavedAim {
    ue_wrap::CachedObjRef player;  // held the WHOLE interface session
    void*    lookAtActor = nullptr;
    uint64_t hitActorWeak = 0;
};
SavedAim g_saved;

}  // namespace

std::wstring PropKey(const wchar_t* prefix, void* prop) {
    const std::wstring propKey = ue_wrap::prop::GetKeyString(prop);
    if (propKey.empty() || propKey == L"None") return {};   // None is the FName of a prop with no Key
    uint64_t h = 1469598103934665603ull;
    for (wchar_t ch : propKey) { h ^= static_cast<uint16_t>(ch); h *= 1099511628211ull; }
    wchar_t key[32]{};
    swprintf_s(key, L"%ls%016llx", prefix, static_cast<unsigned long long>(h));
    return key;
}

bool EnsureResolved() {
    if (!g_playerGroup) {
        const wchar_t* const names[] = {P::name::MainPlayerClass};
        g_playerGroup = class_ready::Watch(names, 1, &OnPlayerReady, &OnPlayerGone, nullptr);
    }
    return class_ready::IsReady(g_playerGroup);
}

void* ReadActiveInterface(void* player) {
    if (!player) return nullptr;
    const int32_t off = RO::MainPlayer_activeInterface();
    if (off < 0) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(player) + off);
}

std::wstring ClassifyWidgetClaimKey(void* widget) {
    if (!widget || !R::IsLive(widget)) return {};
    void* cls = R::ClassOf(widget);
    if (!cls) return {};
    // These editors claim their backing prop, not a shared widget class, so two props stay independent.
    if (ue_wrap::notebook::IsEditorWidget(widget)) return PropKey(L"note_", ue_wrap::notebook::NotebookOf(widget));
    if (ue_wrap::notebook::IsPaperDrawWidget(widget)) return PropKey(L"draw_", ue_wrap::notebook::PaperOf(widget));
    FillWidgetSlotFromClass(cls);  // beta: resolve this widget's class from its own ClassOf (late-buy safe), inline before the match
    // A SAT console is its own: the one shared terminal names the panel its player used (sat_console's `used`).
    if (g_widgets[1].cls && cls == g_widgets[1].cls)
        return SatKey(ue_wrap::sat_console::ReadUsed(widget));
    for (size_t i = 0; i < 5; ++i)
        if (g_widgets[i].cls && cls == g_widgets[i].cls) return g_widgetKeys[i];
    if (g_widgets[5].cls && cls == g_widgets[5].cls) {
        EnsurePerInstanceDevice(6);  // transformer device class + widgetInst offset (no-bypass guarantee)
        if (void* owner = FindOwnerByWidgetField(L"transformerMGPanel_C",
                                                 g_offTfmrWidgetInst, widget))
            return PosKey(L"tfm_", owner);
        UE_LOGW("device_screen: transformer widget %p has no owning panel (widgetInst miss)", widget);
        return {};
    }
    if (g_widgets[6].cls && cls == g_widgets[6].cls) {
        EnsurePerInstanceDevice(7);  // arcade device class + scrWidge offset (no-bypass guarantee)
        if (void* owner = FindOwnerByWidgetField(L"prop_arcade_C",
                                                 g_offArcadeScrWidge, widget))
            return PosKey(L"arc_", owner);
        UE_LOGW("device_screen: arcade widget %p has no owning cabinet (scrWidge miss)", widget);
        return {};
    }
    return {};  // Non-device widgets. Notebook editors are handled above by their owning prop.
}

std::wstring ClassifyDeviceActorClaimKey(void* actor) {
    if (!actor) return {};
    void* cls = R::ClassOf(actor);
    if (!cls) return {};
    if (ue_wrap::notebook::IsNotebook(actor)) return PropKey(L"note_", actor);
    if (ue_wrap::notebook::IsDrawablePaper(actor)) return PropKey(L"draw_", actor);
    FillDeviceSlotFromClass(cls);  // beta: resolve this device's class from its own ClassOf (late-buy safe), inline before the match
    if (g_devices[1].cls && cls == g_devices[1].cls) return SatKey(actor);
    for (size_t i = 0; i < 6; ++i)
        if (g_devices[i].cls && cls == g_devices[i].cls) return g_deviceKeys[i];
    if (g_devices[6].cls && cls == g_devices[6].cls) return PosKey(L"tfm_", actor);
    if (g_devices[7].cls && cls == g_devices[7].cls) return PosKey(L"arc_", actor);
    return {};
}

bool ClearAimForDispatch(void* player) {
    if (!player) return false;
    const int32_t offLook = RO::MainPlayer_lookAtActor();
    const int32_t offHit  = RO::MainPlayer_HitResult();
    if (offLook < 0 || offHit < 0) return false;
    auto* pLook = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(player) + offLook);
    auto* pWeak = reinterpret_cast<uint64_t*>(
        reinterpret_cast<uint8_t*>(player) + offHit + kFHitResult_Actor);
    g_saved.player.Set(player);  // fresh at the enter seam
    g_saved.lookAtActor = *pLook;
    g_saved.hitActorWeak = *pWeak;
    *pLook = nullptr;
    *pWeak = caller_locals::kNullWeakObjectPtr;  // canonical null: every icast in the enter chain fails
    return true;
}

void RestoreAim() {
    if (!g_saved.player.Raw()) return;
    const int32_t offLook = RO::MainPlayer_lookAtActor();
    const int32_t offHit  = RO::MainPlayer_HitResult();
    void* savedPlayer = g_saved.player.Get();  // slot-validated
    if (offLook >= 0 && offHit >= 0 && savedPlayer) {
        *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(savedPlayer) + offLook) = g_saved.lookAtActor;
        *reinterpret_cast<uint64_t*>(
            reinterpret_cast<uint8_t*>(savedPlayer) + offHit + kFHitResult_Actor) =
            g_saved.hitActorWeak;
    }
    g_saved = {};
}

bool HasClearedAim() { return g_saved.player.Raw() != nullptr; }

bool ForceExitInterface(void* player) {
    if (!player || !R::IsLive(player) || !g_setActiveInterfaceFn) return false;
    // A null activeInterface takes the game's own forced-exit branch: SetInputMode_GameOnly,
    // cursor off, exitInterface BROADCAST, held movement inputs cleared. TWO of the bools steer
    // it, so a zeroed frame gets both wrong, and ragdollMode -- the game's own forced exit -- is
    // the shape to copy: zoom=true plus the player's LIVE isActiveINterface3D.
    //
    // `zoom` gates the FOV. Entering sets settings.M_panelFOV; only the zoom leg of the exit puts
    // it back to M_defaultFOV, and stopZooming (which this path also runs) halts the zoom timeline
    // without firing an update, so it restores nothing.
    //
    // `isActiveINterface3D` gates the OUTGOING widget's teardown, which runs before the member is
    // reassigned: false collapses that widget, and nothing un-collapses it, because every caller
    // in the game passes showInterface=false. Our devices are world-space panels, so a false would
    // blank the physical screen for good. A failed resolve leaves it false -- the behavior before
    // this was understood -- and the ready function warns when that happens.
    ue_wrap::ParamFrame f(g_setActiveInterfaceFn);
    if (!f.valid()) return false;
    f.Set<bool>(L"zoom", true);
    if (g_off3D >= 0 && g_mask3D) {
        const bool is3D =
            (*(reinterpret_cast<const uint8_t*>(player) + g_off3D) & g_mask3D) != 0;
        f.Set<bool>(L"isActiveINterface3D", is3D);
    }
    return ue_wrap::Call(player, f);
}

bool EnterInterface(void* player, void* widget) {
    if (!player || !widget || !R::IsLive(player) || !R::IsLive(widget) || !EnsureResolved() || !g_setActiveInterfaceFn)
        return false;
    ue_wrap::ParamFrame f(g_setActiveInterfaceFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"activeInterface", widget);
    f.Set<bool>(L"isActiveINterface3D", true);
    return ue_wrap::Call(player, f);
}

}  // namespace ue_wrap::device_screen
