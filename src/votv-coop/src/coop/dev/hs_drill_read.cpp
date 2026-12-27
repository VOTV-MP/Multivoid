// coop/dev/hs_drill_read.cpp -- the reads, the callbacks and the log lines of the host-start probe. See coop/dev/hs_drill.h.

#include "hs_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/engine/level_name.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::hs_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace GT = ue_wrap::game_thread;
namespace WI = ue_wrap::world_identity;
namespace NS = ui::native_screen;

// lib_C::loadLevel on any class: the table holds its any-class entry. The slot screen's Construct is a Blueprint event the game
// dispatches through ProcessEvent, so a post-observer sees it.
UE_FACT_FN(kRowLoadLevel, "dev.hs_drill", nullptr, L"loadLevel", AnyClass);
UE_FACT_FN(kRowConstruct, "dev.hs_drill", L"ui_saveSlots_C", L"Construct", Declared);
constexpr int kTagLoadLevel = 0x48535031;  // 'HSP1'

unsigned g_constructs = 0;
unsigned g_loadLevels = 0;
bool     g_asked = false;       // the watches were asked for
bool     g_loadLevelLive = false;
ue_wrap::class_ready::Group* g_group = nullptr;

// The gate's counters when the hold was taken and when the Play was called.
uint64_t g_baseMs = 0, g_playMs = 0;
sg::Stats g_base{}, g_play{};
bool g_havePlay = false;

// The world watch.
uint64_t g_frame = 0, g_playFrame = 0;
bool     g_playCalled = false;
int      g_changes = 0;                       // world changes seen after the Play call
uint64_t g_firstChangeMs = 0, g_lastChangeMs = 0;
uint64_t g_firstChangeFrame = 0, g_lastChangeFrame = 0;
WI::WorldKind g_lastKind = WI::WorldKind::Unknown;
uint64_t g_lastBeatMs = 0;

const char* KindWord(WI::WorldKind k) {
    return k == WI::WorldKind::Gameplay ? "Gameplay" : k == WI::WorldKind::Other ? "Other" : "Unknown";
}

std::wstring NameOfObj(void* o) { return o && R::IsLive(o) ? R::ToString(R::NameOf(o)) : std::wstring(L"-"); }
std::wstring ClassOfObj(void* o) { return o && R::IsLive(o) ? R::ClassNameOf(o) : std::wstring(L"-"); }

// The game instance's own members, by reflection.
struct Gi {
    void*        obj = nullptr;
    std::wstring slot = L"?";
    void*        save = nullptr;
    const char*  loadObjects = "?";
};
Gi ReadGi() {
    Gi g;
    g.obj = ue_wrap::world_singleton::GameInstance();
    if (!g.obj) return g;
    void* const cls = R::ClassOf(g.obj);
    const auto* base = static_cast<const uint8_t*>(g.obj);
    const int32_t slotOff = R::FindPropertyOffset(cls, L"slotName");
    if (slotOff >= 0) g.slot = ue_wrap::field_io::ReadFStringAt(g.obj, slotOff);
    const int32_t saveOff = R::FindPropertyOffset(cls, L"save_gameInst");
    if (saveOff >= 0) g.save = *reinterpret_cast<void* const*>(base + saveOff);
    int32_t boolOff = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(cls, L"loadObjects", boolOff, mask)) g.loadObjects = (base[boolOff] & mask) ? "true" : "false";
    return g;
}

// A canvas slot's FAnchorData: offsets (left, top, right, bottom), anchors (min x, min y, max x, max y), alignment (x, y).
void LogWidget(const char* label, void* w) {
    if (!w || !R::IsLive(w)) {
        UE_LOGI("hs_drill: M2 %s: none", label);
        return;
    }
    const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(w);
    ue_wrap::FVector2D tl{}, sz{}, local{};
    const bool haveRect = ue_wrap::umg::WidgetScreenRect(w, tl, sz);
    const bool haveLocal = ue_wrap::umg::WidgetLocalSize(w, local);
    void* const slot = NS::DonorField(w, L"Slot");
    void* const parent = ue_wrap::umg::WidgetParent(w);
    UE_LOGI("hs_drill: M2 %s: %ls '%ls' vis=%s abs=%s(%.1f,%.1f %.1fx%.1f) local=%s%.1fx%.1f parent='%ls' slot=%ls", label,
            ClassOfObj(w).c_str(), NameOfObj(w).c_str(), VisWord(vis ? *vis : -1), haveRect ? "" : "unread:", tl.X, tl.Y, sz.X,
            sz.Y, haveLocal ? "" : "unread:", local.X, local.Y, NameOfObj(parent).c_str(), ClassOfObj(slot).c_str());
    if (!slot || !R::IsLive(slot)) return;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(slot), L"LayoutData");
    if (off < 0) return;
    float v[10];
    std::memcpy(v, static_cast<const uint8_t*>(slot) + off, sizeof(v));
    UE_LOGI("hs_drill: M2 %s: canvas slot offsets L=%.1f T=%.1f R=%.1f B=%.1f anchors min(%.2f,%.2f) max(%.2f,%.2f) alignment(%.2f,%.2f)",
            label, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]);
}

// `from` and its ancestors, up to the screen's root, each by LogWidget.
void LogChain(const char* label, void* from) {
    char tag[64];
    int hops = 0;
    for (void* w = from; w && hops < 12; w = ue_wrap::umg::WidgetParent(w), ++hops) {
        std::snprintf(tag, sizeof(tag), "%s chain[%d]", label, hops);
        LogWidget(tag, w);
    }
}

// The slot screen's Construct, after its body: how often, and what the game's menu test reads right then.
void OnConstructPost(void* self, void*, void*) {
    ++g_constructs;
    const std::wstring level = ue_wrap::engine::CurrentLevelName();
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    UE_LOGI("hs_drill: M2 ui_saveSlots_C::Construct #%u on %p ('%ls'): GetCurrentLevelName='%ls' (menu level: %s), gamemode's menu=%p "
            "its umg_saveSlots=%p isPause=%d, world kind %s gen=%u",
            g_constructs, self, NameOfObj(self).c_str(), level.c_str(), level == L"menu" ? "yes" : "no", menu,
            NS::DonorField(menu, L"umg_saveSlots"), menu ? (ue_wrap::ui_menu::IsPauseInstance(menu) ? 1 : 0) : -1,
            KindWord(WI::CurrentWorldKind()), WI::Generation());
}

bool OnConstructClassReady(void*, void* const* classes) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(kRowConstruct, classes[0]);
    if (!fn) {
        UE_LOGE("hs_drill: ui_saveSlots_C is loaded and has no Construct to observe");
        return false;
    }
    const bool ok = GT::RegisterPostObserver(fn, &OnConstructPost);
    UE_LOGI("hs_drill: post-observer on ui_saveSlots_C::Construct %s", ok ? "registered" : "REFUSED (observer table full)");
    return ok;
}
void OnConstructClassGone(void*) {}

// M3: the POST of lib_C::loadLevel. A Cancel from another consumer would skip this callback, so a line here means the body ran.
void OnLoadLevelPost(const sg::Call& call) {
    if (!call.locals || !call.function) return;
    void* const owner = R::OuterOf(call.function);
    if (!owner || !R::NameEquals(R::NameOf(owner), L"lib_C")) return;
    ++g_loadLevels;
    static int32_t sLevelOff = -1, sCtxOff = -1;
    if (sLevelOff < 0) sLevelOff = R::FindParamOffset(call.function, L"level");
    if (sCtxOff < 0) sCtxOff = R::FindParamOffset(call.function, L"__WorldContext");
    void* const ctx = sCtxOff >= 0 ? *reinterpret_cast<void* const*>(call.locals + sCtxOff) : nullptr;
    const std::wstring level = sLevelOff >= 0 ? R::ToString(*reinterpret_cast<const R::FName*>(call.locals + sLevelOff))
                                              : std::wstring(L"?");
    const Gi gi = ReadGi();
    void* const screen = NS::DonorField(ue_wrap::ui_menu::GamemodeMenu(), L"umg_saveSlots");
    UE_LOGI("hs_drill: M3 lib_C::loadLevel POST #%u: level='%ls' __WorldContext=%p class=%ls name=%ls (%s the main menu's slot "
            "screen %p) callerObject=%p fromOurCode=%d; gi.slotName='%ls' gi.save_gameInst=%p loadObjects=%s",
            g_loadLevels, level.c_str(), ctx, ClassOfObj(ctx).c_str(), NameOfObj(ctx).c_str(), ctx && ctx == screen ? "IS" : "is NOT",
            screen, call.callerObject, call.fromOurCode ? 1 : 0, gi.slot.c_str(), gi.save, gi.loadObjects);
    GateLog("at loadLevel POST", ::GetTickCount64());
}

// M6: a world change after the Play. Inside the identity's refresh, on the game thread: the kind it stored just before the bump.
void OnWorldChange() noexcept {
    const uint64_t now = ::GetTickCount64();
    const WI::WorldKind kind = WI::CurrentWorldKind();
    if (g_playCalled) {
        if (++g_changes == 1) {
            g_firstChangeMs = now;
            g_firstChangeFrame = g_frame;
        }
        g_lastChangeMs = now;
        g_lastChangeFrame = g_frame;
    }
    UE_LOGI("hs_drill: M6 world change gen=%u kind=%s%s (probe frame %llu, +%lld ms after the Play call)", WI::Generation(),
            KindWord(kind), g_playCalled ? "" : " (before the Play call)", static_cast<unsigned long long>(g_frame),
            g_playCalled ? static_cast<long long>(now - g_playMs) : -1LL);
}

// M7 at the world's Gameplay edge, where a bound host intent is consumed: the figure of watched bodies from the arm to the consume.
void OnGameplayEdge() noexcept { GateLog("at the Gameplay edge", ::GetTickCount64()); }

}  // namespace

const char* VisWord(int vis) {
    switch (vis) {
        case 0: return "Visible";
        case 1: return "Collapsed";
        case 2: return "Hidden";
        case 3: return "HitTestInvisible";
        case 4: return "SelfHitTestInvisible";
        default: return "unread";
    }
}

unsigned Constructs() { return g_constructs; }
unsigned LoadLevels() { return g_loadLevels; }

bool InstallWatches() {
    if (g_asked) return g_loadLevelLive;
    g_asked = true;
    g_loadLevelLive = sg::WatchName(kRowLoadLevel, kTagLoadLevel, nullptr, &OnLoadLevelPost);
    UE_LOGI("hs_drill: script-gate POST watch on lib_C::loadLevel %s", g_loadLevelLive ? "LIVE" : "REFUSED");
    static const wchar_t* const kNames[] = {L"ui_saveSlots_C"};
    g_group = ue_wrap::class_ready::Watch(kNames, 1, &OnConstructClassReady, &OnConstructClassGone, nullptr);
    if (!g_group) UE_LOGE("hs_drill: class_ready refused the ui_saveSlots_C watch -- Construct is not observed");
    if (HostMode()) InstallKeyWatch();   // the host walk's window steps count the menu's Escapes
    UE_LOGI("hs_drill: world-change listener %s", WI::AddWorldChangeListener(&OnWorldChange) ? "added" : "REFUSED");
    UE_LOGI("hs_drill: Gameplay listener %s", WI::AddGameplayListener(&OnGameplayEdge) ? "added" : "REFUSED");
    return g_loadLevelLive;
}

bool HostMode() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_host);
    return s;
}
bool PortRowArm() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_port);
    return s;
}
bool SpRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_sp_red);
    return s;
}
bool ForcedDrop() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_force_early_return);
    return s;
}
bool ExpectFallback() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_expect_fallback);
    return s;
}
bool RelayArm() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_relay);
    return s;
}
bool VersionBack() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_version_back);
    return s;
}
bool Rehost() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_rehost);
    return s;
}

int SwitcherIndex(void* switcher) {
    void* const cls = R::FindClass(L"WidgetSwitcher");
    void* const fn = cls ? R::FindFunction(cls, L"GetActiveWidgetIndex") : nullptr;
    if (!switcher || !fn) return -1;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(switcher, f)) return -1;
    return f.Get<int32_t>(L"ReturnValue");
}

int ActiveIndex(void* menu) { return SwitcherIndex(NS::DonorField(menu, L"switcher_widgets")); }

void* FindRow(void* screen, const std::wstring& slot, std::wstring& listed) {
    const int32_t off = screen ? R::FindPropertyOffset(R::ClassOf(screen), L"allSaveSlots") : -1;
    if (off < 0) return nullptr;
    ue_wrap::field_io::TArrayView arr{};
    std::memcpy(&arr, static_cast<const uint8_t*>(screen) + off, sizeof(arr));
    listed.clear();
    for (int32_t i = 0; i < arr.num && i < 256 && arr.data; ++i) {
        void* const row = reinterpret_cast<void* const*>(arr.data)[i];
        if (!row || !R::IsLive(row)) continue;
        const int32_t nameOff = R::FindPropertyOffset(R::ClassOf(row), L"slotName");
        const std::wstring name = nameOff >= 0 ? ue_wrap::field_io::ReadFStringAt(row, nameOff) : std::wstring();
        listed += L"'" + name + L"' ";
        if (name == slot) return row;
    }
    return nullptr;
}

std::optional<bool> NoticeOpen(void* menu) {
    void* const canvas = NS::DonorField(NS::DonorField(menu, L"umg_saveSlots"), L"canvas_saveMessage");
    const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(canvas);
    if (!vis) return std::nullopt;
    return *vis == 0 || *vis == 4;   // Visible or SelfHitTestInvisible
}

bool FindStub(void* owner, const wchar_t* prefix, const wchar_t* needle, const char* label, std::wstring& out, std::wstring& why) {
    const ue_wrap::engine::BoundEventStub f = ue_wrap::engine::FindBoundEventStub(owner, prefix, needle);
    out = f.name;
    UE_LOGI("hs_drill: %s: the class declares %d BndEvt stubs; %d match '%ls' ... '%ls': '%ls'", label, f.declared, f.matches, prefix,
            needle, out.c_str());
    if (f.matches == 1) return true;
    why = std::wstring(f.matches == 0 ? L"no bound-event stub matches " : L"more than one bound-event stub matches ") + prefix;
    return false;
}

void LogState(const char* when, void* saveScreen) {
    const Gi gi = ReadGi();
    void* const panel = NS::DonorField(saveScreen, L"CanvasPanel_48");
    const std::optional<uint8_t> vis = panel ? ue_wrap::umg::WidgetVisibility(panel) : std::nullopt;
    UE_LOGI("hs_drill: M1 %s: gi.save_gameInst=%p gi.slotName='%ls' loadObjects=%s CanvasPanel_48=%p visibility=%s", when, gi.save,
            gi.slot.c_str(), gi.loadObjects, panel, VisWord(vis ? *vis : -1));
}

void LogSlotScreen(void* saveScreen, void* playButton) {
    UE_LOGI("hs_drill: M2 slot screen %p, ui_saveSlots_C::Construct fired %u time(s) so far", saveScreen, g_constructs);
    LogChain("button_play", playButton);
    LogChain("scrollbox_list", NS::DonorField(saveScreen, L"scrollbox_list"));
    LogWidget("CanvasPanel_243", NS::DonorChild(saveScreen, L"CanvasPanel_243"));
    LogWidget("CanvasPanel_256", NS::DonorChild(saveScreen, L"CanvasPanel_256"));
    LogWidget("HorizontalBox_134", NS::DonorChild(saveScreen, L"HorizontalBox_134"));
    LogWidget("VerticalBox_54", NS::DonorChild(saveScreen, L"VerticalBox_54"));
    LogWidget("VerticalBox_108", NS::DonorChild(saveScreen, L"VerticalBox_108"));
    LogWidget("CanvasPanel_48", NS::DonorField(saveScreen, L"CanvasPanel_48"));
}

void LogCover(const char* what, void* target) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!target || !ue_wrap::umg::WidgetScreenRect(target, tl, sz)) {
        UE_LOGI("hs_drill: cover: the rect of %s (%p) cannot be read", what, target);
        return;
    }
    const float px = tl.X + sz.X * 0.5f, py = tl.Y + sz.Y * 0.5f;
    ue_wrap::umg::LogVisibilityChain("hs_drill cover", target);
    void* ancestors[16] = {};
    int nAnc = 0;
    for (void* a = ue_wrap::umg::WidgetParent(target); a && nAnc < 16; a = ue_wrap::umg::WidgetParent(a)) ancestors[nAnc++] = a;

    struct Hit { float area; void* w; std::optional<uint8_t> vis; ue_wrap::FVector2D tl, sz; };
    std::vector<Hit> hits;
    void* const widgetBase = R::FindClass(L"Widget");
    std::unordered_map<void*, int> isWidgetClass;
    int scanned = 0;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; widgetBase && i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || o == target || (R::SlotFlags(i) & R::slot_flags::Dying)) continue;
        void* const cls = R::ClassOf(o);
        if (!cls) continue;
        auto it = isWidgetClass.find(cls);
        if (it == isWidgetClass.end()) it = isWidgetClass.emplace(cls, R::IsDescendantOfAny(cls, &widgetBase, 1, 32) ? 1 : 0).first;
        if (it->second == 0) continue;
        ++scanned;
        ue_wrap::FVector2D wtl{}, wsz{};
        if (!ue_wrap::umg::WidgetScreenRect(o, wtl, wsz) || wsz.X < 1.f || wsz.Y < 1.f) continue;
        if (px < wtl.X || px > wtl.X + wsz.X || py < wtl.Y || py > wtl.Y + wsz.Y) continue;
        const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(o);
        if (!vis || *vis != 0) continue;   // only a Visible widget takes a hit itself
        bool related = false;
        for (int k = 0; k < nAnc; ++k) related = related || ancestors[k] == o;
        int hops = 0;
        for (void* p = ue_wrap::umg::WidgetParent(o); p && !related && hops < 16; p = ue_wrap::umg::WidgetParent(p), ++hops)
            related = (p == target);
        if (related) continue;
        hits.push_back({wsz.X * wsz.Y, o, vis, wtl, wsz});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.area < b.area; });
    UE_LOGI("hs_drill: cover: %s at (%.0f,%.0f): %zu Visible widget(s) hold that point among %d scanned, smallest first:", what, px, py,
            hits.size(), scanned);
    for (size_t k = 0; k < hits.size() && k < 10; ++k) {
        const Hit& h = hits[k];
        // A widget's outer is its tree, whose outer is the screen that owns it.
        void* const tree = R::OuterOf(h.w);
        void* const owner = tree ? R::OuterOf(tree) : nullptr;
        UE_LOGI("hs_drill: cover[%zu]: %ls '%ls' of %ls '%ls', abs (%.0f,%.0f %.0fx%.0f)", k, ClassOfObj(h.w).c_str(), NameOfObj(h.w).c_str(),
                ClassOfObj(owner).c_str(), NameOfObj(owner).c_str(), h.tl.X, h.tl.Y, h.sz.X, h.sz.Y);
    }
}

ModeLock ReadModeLock(void* menu) {
    ModeLock lock;
    void* const mode = NS::DonorField(menu, L"umg_gamemode");
    const std::optional<bool> enabled = ue_wrap::umg::WidgetIsEnabled(NS::DonorField(mode, L"button_g_storyMode"));
    if (enabled) {
        lock.storyKnown = true;
        lock.storyEnabled = *enabled;
    }
    std::vector<ue_wrap::game_rules::Achievement> ach;
    if (ue_wrap::game_rules::ReadAchievements(ach)) {
        lock.achievementsRead = true;
        for (const auto& a : ach) lock.tutorial09 = lock.tutorial09 || a.name == L"tutorial09";
    }
    return lock;
}

ModeLock LogModeLock(void* menu) {
    void* const mode = NS::DonorField(menu, L"umg_gamemode");
    static const wchar_t* const kButtons[] = {L"button_g_tutor",     L"button_g_storyMode", L"button_g_infinite", L"button_g_sandbox",
                                              L"button_g_halloween", L"button_g_ambience",  L"button_g_solar"};
    for (const wchar_t* name : kButtons) {
        void* const b = NS::DonorField(mode, name);
        const std::optional<bool> en = ue_wrap::umg::WidgetIsEnabled(b);
        const std::optional<uint8_t> vis = ue_wrap::umg::WidgetVisibility(b);
        UE_LOGI("hs_drill: lock: %ls %p enabled=%d visibility=%s", name, b, en ? (*en ? 1 : 0) : -1, vis ? VisWord(*vis) : "unread");
    }
    // The label the cover scan named over the Story button: found by name among the widgets the mode screen owns.
    void* label = nullptr;
    void* const tbClass = R::FindClass(L"TextBlock");
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; tbClass && mode && !label && i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || R::ClassOf(o) != tbClass || (R::SlotFlags(i) & R::slot_flags::Dying)) continue;
        if (NameOfObj(o) != L"TextBlock_2") continue;
        void* const tree = R::OuterOf(o);
        if (tree && R::OuterOf(tree) == mode) label = o;
    }
    std::wstring text;
    const bool read = label && ui::mod_settings::calls::GetText(label, L"TextBlock", L"GetText", text);
    UE_LOGI("hs_drill: lock: TextBlock_2 of the mode screen %p says '%ls' (%s)", label, read ? text.c_str() : L"", read ? "read" : "not read");
    std::vector<ue_wrap::game_rules::Achievement> ach;
    if (!ue_wrap::game_rules::ReadAchievements(ach)) {
        UE_LOGI("hs_drill: lock: the main save's achievementsNames could not be read");
    } else {
        UE_LOGI("hs_drill: lock: the main save lists %zu achievement(s)", ach.size());
        for (size_t i = 0; i < ach.size() && i < 64; ++i)
            UE_LOGI("hs_drill: lock: achievement[%zu] '%ls' completed=%d", i, ach[i].name.c_str(), ach[i].completed ? 1 : 0);
    }
    const ModeLock lock = ReadModeLock(menu);
    UE_LOGI("hs_drill: lock: Story enabled=%d (known %d), save lists tutorial09=%d (read %d)", lock.storyEnabled ? 1 : 0,
            lock.storyKnown ? 1 : 0, lock.tutorial09 ? 1 : 0, lock.achievementsRead ? 1 : 0);
    return lock;
}

void LogLevel(const char* when) {
    UE_LOGI("hs_drill: M3 %s: GetCurrentLevelName='%ls' world='%ls' kind=%s gen=%u", when,
            ue_wrap::engine::CurrentLevelName().c_str(), WI::CurrentWorldName().c_str(), KindWord(WI::CurrentWorldKind()),
            WI::Generation());
}

void GateBegin(uint64_t nowMs) {
    g_base = sg::GetStats();
    g_baseMs = nowMs;
    UE_LOGI("hs_drill: M7 gate: installed=%d enabled=%d name watches=%d keyed=%d/%d, counting matched bodies from here",
            g_base.installed ? 1 : 0, g_base.enabled ? 1 : 0, g_base.nameWatches, g_base.nameKeyed, g_base.nameKeyedCap);
}

void GateLog(const char* when, uint64_t nowMs) {
    const sg::Stats s = sg::GetStats();
    UE_LOGI("hs_drill: M7 %s: gate enabled=%d, watched bodies run since the drill began %llu in %llu ms; since the Play call %s%llu "
            "in %llu ms",
            when, s.enabled ? 1 : 0, static_cast<unsigned long long>(s.matched - g_base.matched),
            static_cast<unsigned long long>(nowMs - g_baseMs), g_havePlay ? "" : "(not called yet) ",
            g_havePlay ? static_cast<unsigned long long>(s.matched - g_play.matched) : 0ULL,
            g_havePlay ? static_cast<unsigned long long>(nowMs - g_playMs) : 0ULL);
}

void NoteFrame(uint64_t frame) { g_frame = frame; }

void NotePlay(uint64_t frame, uint64_t nowMs) {
    g_playCalled = true;
    g_playFrame = frame;
    g_playMs = nowMs;
    g_play = sg::GetStats();
    g_havePlay = true;
    g_lastKind = WI::CurrentWorldKind();
    g_lastBeatMs = nowMs;
    GateLog("at the Play call", nowMs);
}

bool WatchWorld(uint64_t frame, uint64_t nowMs, std::string& summary) {
    const WI::WorldKind kind = WI::CurrentWorldKind();
    if (kind != g_lastKind) {
        UE_LOGI("hs_drill: M6 kind %s -> %s at probe frame %llu (+%llu frames, +%llu ms after the Play call; %d world change(s) "
                "so far, +%lld frames, +%lld ms after the last), gen=%u",
                KindWord(g_lastKind), KindWord(kind), static_cast<unsigned long long>(frame),
                static_cast<unsigned long long>(frame - g_playFrame), static_cast<unsigned long long>(nowMs - g_playMs), g_changes,
                g_changes ? static_cast<long long>(frame - g_lastChangeFrame) : -1LL,
                g_changes ? static_cast<long long>(nowMs - g_lastChangeMs) : -1LL, WI::Generation());
        g_lastKind = kind;
        g_lastBeatMs = nowMs;
    } else if (nowMs - g_lastBeatMs >= 2000) {
        g_lastBeatMs = nowMs;
        UE_LOGI("hs_drill: M6 waiting: kind=%s gen=%u, %d world change(s), +%llu ms after the Play call, frame %llu", KindWord(kind),
                WI::Generation(), g_changes, static_cast<unsigned long long>(nowMs - g_playMs), static_cast<unsigned long long>(frame));
    }
    if (kind != WI::WorldKind::Gameplay || g_changes == 0) return false;
    char buf[320];
    std::snprintf(buf, sizeof(buf),
                  "Gameplay read %llu frames and %llu ms after the Play call; %llu frames and %llu ms after the first world change "
                  "and %llu frames and %llu ms after the last of %d (gen %u)",
                  static_cast<unsigned long long>(frame - g_playFrame), static_cast<unsigned long long>(nowMs - g_playMs),
                  static_cast<unsigned long long>(frame - g_firstChangeFrame), static_cast<unsigned long long>(nowMs - g_firstChangeMs),
                  static_cast<unsigned long long>(frame - g_lastChangeFrame), static_cast<unsigned long long>(nowMs - g_lastChangeMs),
                  g_changes, WI::Generation());
    summary = buf;
    UE_LOGI("hs_drill: M6 %s", buf);
    return true;
}

}  // namespace coop::dev::hs_drill::detail
