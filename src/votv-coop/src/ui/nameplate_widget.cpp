// ui/nameplate_widget.cpp -- see ui/nameplate_widget.h.

#include "ui/nameplate_widget.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/nameplate_drill.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/player/plate_style.h"
#include "coop/voice/voice_chat.h"
#include "ui/pause_menu_state.h"
#include "ui/nameplate_bubble.h"
#include "ui/nameplate_compose.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <utility>

namespace ui::nameplate_widget {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace NC = ui::nameplate_compose;
using ue_wrap::FVector2D;

constexpr int kMaxSlots = static_cast<int>(coop::players::kMaxPeers);

// The plates sit under every screen of ours (the game's menus take the viewport's higher orders) and over the game's HUD.
constexpr int kViewportZ = 200;
// ESlateVisibility: Collapsed takes no room and draws nothing; HitTestInvisible draws and never takes a click.
constexpr uint8_t kCollapsed = 1, kVisible = 3;

// The margin is in window pixels, like the positions it clamps. The sizes of the plate's own parts are the composer's, in Slate
// units times 1.25 (`kPlayerPlateScale`) times the row (ui.plate.size): the viewport's DPI scale turns them into pixels once.
constexpr float kMarginPx = 6.f;
// A head this close to a viewport edge may push the plate past it, so its size is asked of Slate; elsewhere it is not.
constexpr float kEdgeBandPx = 300.f;
// A bubble changes side (over or under the body) when the other side has this much room more.
constexpr float kSideSparePx = 8.f;

struct Plate {
    ue_wrap::GcPin pin;                     // roots the widget while it is alive; dropped with it
    void* root = nullptr;
    int32_t idx = -1;                       // the root's slot in the object array, for the liveness read
    bool inViewport = false;
    uint8_t vis = 0xFF;                     // the visibility last written; 0xFF = none yet
    float scale = -1.f, opacity = -1.f;     // the render scale and opacity last written
    uint32_t shown = 0;                     // ticks it was placed and visible since it was built
    float posX = -1e9f, posY = -1e9f;       // the position last written; far off until the first placement
    FVector2D size{};                       // the body's last arranged size, read when its content changed; 0 = not read yet
    bool sizeDirty = true;                  // the body's content changed since `size` was read
    int sizeWait = 0;                       // ticks left before Slate has arranged the changed content
    // What the bubble's hold stands on: the body's and the bubble's sizes in the plate's own units, read while a bubble is up.
    FVector2D bodyUnits{}, bubbleUnits{};   // 0 = not read yet
    bool bodyUnitsDirty = true, bubbleUnitsDirty = true;
    int bubbleWait = 0;                     // ticks left before Slate has arranged the changed bubble
    bool pickSide = false;                  // a line came up: its side is chosen anew once its size is read
    bool under = false;                     // the bubble stands under the body
    NC::Composed composed;                  // the widgets of the plate and the values last written to them
    bool stale = false;                     // built from a spec or size the rows no longer hold: kept until its turn to be built again
};

// A plate that did not build is tried again after this long, and said once until one builds.
constexpr uint64_t kBuildRetryMs = 2000;
// At most this many plates are built in one tick; the others wait a tick (a stale plate keeps drawing meanwhile).
constexpr int kBuildsPerTick = 2;
// A slot whose build failed this many times in a row stops trying until the style or the world changes.
constexpr int kBuildFailLimit = 3;
// The distance scale moves in steps of this, so the parts of a plate stand still against each other between two steps.
constexpr float kScaleStep = 1.f / 24.f;
// The scale on a plate holds until the asked one is this many steps from it, so a peer at a step's border does not flicker.
constexpr float kScaleHold = 0.6f;
// Slate rounds each vertex by itself, so a plate is placed a quarter past a whole pixel: its parts round the same way wherever
// it stands. A centred part of an odd width lies on half a pixel, where the float noise of the DPI division would turn the
// rounding; the quarter keeps it off that.
constexpr float kPixelOffset = 0.25f;

Plate g_plates[kMaxSlots];
uint64_t g_buildRetryMs[kMaxSlots] = {};    // per slot: the steady-clock time before which no build is tried
int g_buildFails[kMaxSlots] = {};           // per slot: builds that failed in a row since the style or the world last changed
coop::nameplate::Snapshot g_snap;           // game thread only: too large to sit on the stack every tick
float g_sizePref = 0.f;                     // the ui.plate.size row as last resolved; 0 = not read yet
coop::plate_style::PlateSpec g_spec;        // the style rows as last resolved, with g_sizePref
bool g_off = false;                          // the style is Off: no plate is drawn; read with g_spec
std::atomic<bool> g_rebuildPending{false};  // set by the rows' subscriber; the next Tick takes it
std::atomic<bool> g_worldChanged{false};    // set when the world changes; the next Tick forgets every plate
float g_dpi = 0.f;                          // the viewport's DPI scale, read when a bubble is up and the viewport's size moved
FVector2D g_dpiViewport{};                  // the size it was read at
const DevHead* g_devHead = nullptr;         // [dev] the drill's head for one slot (DevSetHead)

// Game thread, through the config notifier: only the flag is stored.
void OnStyleChanged() { g_rebuildPending.store(true, std::memory_order_release); }

// Game thread, inside the world identity's refresh: only the flag is stored.
void OnWorldChange() noexcept { g_worldChanged.store(true, std::memory_order_release); }

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// A plate's widget is gone from the engine's side or kept: forget it. The unpin is unconditional (gc_pin.h), and no call is
// made on the widget, which may be dead.
void Forget(Plate& p) { p = Plate{}; }

void ForgetAll() {
    for (Plate& p : g_plates) Forget(p);
    for (int& n : g_buildFails) n = 0;
}

bool Alive(const Plate& p) { return p.root && R::IsLiveByIndex(p.root, p.idx); }

// The scale a plate is drawn at: `want` snapped to a step, and `held` (the scale on the plate, below 0 for none) kept while
// `want` is near it.
float SteppedScale(float want, float held) {
    if (held > 0.f && std::fabs(want - held) <= kScaleHold * kScaleStep) return held;
    return std::round(want / kScaleStep) * kScaleStep;
}

// Where a plate is written for a point asked of it: the whole window pixel and a quarter past it. The nameplate drill's red
// leaves the point at its fraction.
float OnPixel(float v) { return coop::dev::nameplate_drill::RedPlaceFraction() ? v : std::round(v) + kPixelOffset; }

// [dev] The drill's head written into this module's copy of the snapshot.
void UseDevHead(coop::nameplate::Snapshot& snap) {
    for (int i = 0; i < snap.count; ++i) {
        coop::nameplate::Plate& pl = snap.plates[i];
        if (pl.slot != g_devHead->slot) continue;
        pl.x = g_devHead->x;
        pl.y = g_devHead->y;
        pl.scale = g_devHead->scale;
        pl.alpha = 1.f;
        pl.onScreen = true;
    }
}

// On the viewport, pivoted at its bottom centre, so the head's point is the middle of the plate's bottom edge. The nameplate
// drill's red arm leaves the plate unplaced (no pivot here, no position in Tick): it stays drawn at the top-left corner,
// where the drill can measure that it is not at the head. A pivoted plate at the origin would lie wholly above the screen and
// never be laid out.
bool PutOnViewport(void* root) {
    if (!E::AddWidgetToViewport(root, kViewportZ)) return false;
    return coop::dev::nameplate_drill::RedSkipPlace() || U::SetAlignmentInViewport(root, 0.5f, 1.f);
}

// A UserWidget whose tree is the composed plate of the current spec. False, with nothing kept, when a part does not build or
// attach; `say` is whether that is logged.
bool Build(Plate& p, bool say) {
    void* const outer = E::GetWorldContext();   // the GameInstance: the widget outlives no world, but is no world's child
    void* const root = outer ? NS::Spawn(P::name::UserWidgetClass, outer) : nullptr;
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    if (!root || !tree || !NC::Build(p.composed, tree, nullptr, g_spec, NC::kPlayerPlateScale * g_sizePref)) {
        if (say) UE_LOGW("nameplate_widget: a plate did not build (root=%p tree=%p)", root, tree);
        return false;
    }
    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(static_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = p.composed.root;
    // The distance scale turns about the plate's bottom centre, the head's point, so a taller plate (a bubble above the nick)
    // keeps its bottom on the head at every scale.
    U::SetRenderTransformPivot(root, 0.5f, 1.f);

    E::SetWidgetVisibility(root, kCollapsed);   // placed before it is first shown, so it never flashes at the corner
    // Rooted before it reaches the viewport: a widget the collector may take is no plate to keep.
    if (!p.pin.Pin(root)) {
        if (say) UE_LOGW("nameplate_widget: a plate could not be pinned against the collector");
        return false;
    }
    if (!PutOnViewport(root)) {
        if (say) UE_LOGW("nameplate_widget: a plate did not reach the viewport");
        E::RemoveWidgetFromViewport(root);
        p.pin.Release();
        return false;
    }
    p.root = root;
    p.idx = R::InternalIndexOf(root);
    p.inViewport = true;
    p.vis = kCollapsed;
    return true;
}

void Hide(Plate& p) {
    if (p.vis == kCollapsed) return;
    E::SetWidgetVisibility(p.root, kCollapsed);
    p.vis = kCollapsed;
}

// A plate taken off the viewport and forgotten.
void Retire(Plate& p) {
    if (Alive(p) && p.inViewport) E::RemoveWidgetFromViewport(p.root);
    Forget(p);
}

// Slot `s`'s plate, built (or built again, when it is stale) within the tick's budget of `builds`. The new plate is built beside
// the old one, which leaves the viewport only once it stands, so no plate is missing for a frame. True when the slot has a plate
// to draw: the new one, or the stale one kept for its turn.
bool Ensure(Plate& p, int s, int& builds) {
    if (p.root && !p.stale) return true;
    const bool kept = p.root != nullptr;
    if (g_buildFails[s] >= kBuildFailLimit) {
        Retire(p);
        return false;
    }
    const uint64_t now = NowMs();
    if (builds >= kBuildsPerTick || now < g_buildRetryMs[s] || !E::GetWorldContext()) return kept;
    ++builds;
    Plate fresh;
    if (!Build(fresh, g_buildFails[s] == 0)) {
        g_buildRetryMs[s] = now + kBuildRetryMs;
        if (++g_buildFails[s] == kBuildFailLimit)
            UE_LOGW("nameplate_widget: slot %d's plate failed to build %d times; no more tries until the style or the world changes", s,
                    kBuildFailLimit);
        return kept;
    }
    g_buildFails[s] = 0;
    Retire(p);
    p = std::move(fresh);
    return true;
}

// The voice icon of the snapshot as what the composer draws: a voice heard near draws the microphone, one over the
// radio the walkie-talkie, one that is muted or off the crossed-out microphone, and none draws nothing.
NC::Voice VoiceOf(uint8_t icon) {
    using VI = coop::voice_chat::VoiceIcon;
    switch (static_cast<VI>(icon)) {
        case VI::Talking:
        case VI::Whispering:   return NC::Voice::Speaking;
        case VI::Radio:        return NC::Voice::Radio;
        case VI::MicMuted:
        case VI::Disabled:     return NC::Voice::Muted;
        default:               return NC::Voice::Idle;
    }
}

NC::PlateData DataOf(const coop::nameplate::Plate& pl) {
    NC::PlateData d;
    d.nick = pl.nick;
    if (coop::nick_color::IsCustom(pl.colorRGB))
        d.nickRgb = (static_cast<uint32_t>(coop::nick_color::R(pl.colorRGB)) << 16) |
                    (static_cast<uint32_t>(coop::nick_color::G(pl.colorRGB)) << 8) | coop::nick_color::B(pl.colorRGB);
    // A local link or an unsampled ping reads as no number.
    d.pingMs = pl.linkKind == coop::net::LinkKind::Local || pl.ping < 0 ? -1 : pl.ping;
    d.healthPct = pl.healthPct;
    d.alive = pl.alive;
    d.foodPct = pl.foodPct;
    d.sleepPct = pl.sleepPct;
    d.voice = VoiceOf(pl.voiceIcon);
    d.away = pl.away;
    d.flash = pl.flash;
    d.occluded = pl.occluded;
    return d;
}

// Writes what changed since the last tick: text and colour writes cost a dispatch each. True when the body's content
// changed (a text, the stats, the voice icon or the scale), so the size Slate arranged for it is stale. A bubble alone marks
// only its own size.
bool Apply(Plate& p, const coop::nameplate::Plate& pl) {
    bool changed = NC::Update(p.composed, DataOf(pl));

    // The distance fade and the occlusion halving ride the whole plate as one opacity.
    const float scale = SteppedScale(std::clamp(pl.scale, 0.2f, 1.f), p.scale);
    if (scale != p.scale) {
        p.scale = scale;
        U::SetRenderScale(p.root, scale);
        changed = true;
    }
    const float opacity = std::clamp(pl.alpha, 0.f, 1.f) * (pl.occluded ? 0.5f : 1.f);
    if (std::fabs(opacity - p.opacity) > 0.01f) {
        p.opacity = opacity;
        E::SetWidgetRenderOpacity(p.root, opacity);
    }

    auto& b = p.composed.bubble;
    ui::nameplate_bubble::Update(b, pl);
    if (b.layoutDirty) {
        b.layoutDirty = false;
        p.bubbleUnitsDirty = true;
        p.bubbleWait = 2;
        if (!ui::nameplate_bubble::Shown(b)) p.bubbleUnits = FVector2D{};   // the next line is never held by this one's size
        if (coop::dev::nameplate_drill::RedHoldRoot()) changed = true;      // the red holds the root, bubble included
    } else if (p.bubbleWait > 0) {
        --p.bubbleWait;
    }
    if (b.appeared) {
        b.appeared = false;
        p.pickSide = true;
    }
    return changed;
}

// A widget's arranged size in its own units; false while it has none.
bool ReadUnits(void* widget, FVector2D& out) {
    FVector2D size{};
    if (!U::WidgetLocalSize(widget, size) || size.X <= 0.f || size.Y <= 0.f) return false;
    out = size;
    return true;
}

// What the bubble's hold needs, read once after a change, when Slate has arranged it, and only while a bubble is up. A tick
// reads it; a frame's Place never does.
void ReadHoldSizes(Plate& p, const FVector2D& viewport) {
    if (!ui::nameplate_bubble::Shown(p.composed.bubble)) return;
    if (viewport.X != g_dpiViewport.X || viewport.Y != g_dpiViewport.Y) {
        if (U::ViewportScale(E::GetWorldContext(), g_dpi)) g_dpiViewport = viewport;
    }
    if (p.bodyUnitsDirty && p.sizeWait <= 0 && ReadUnits(p.composed.body, p.bodyUnits)) p.bodyUnitsDirty = false;
    if (p.bubbleUnitsDirty && p.bubbleWait <= 0 && ReadUnits(p.composed.bubble.holder, p.bubbleUnits)) p.bubbleUnitsDirty = false;
}

// Keeps the bubble of a plate written at `x`, `y` (the bottom centre of its body) on the screen: moved sideways by its
// overhang, and stood under the body when it does not fit over it. The side is chosen when a line comes up, and changes when
// the other side has kSideSparePx of room more.
void HoldBubble(Plate& p, float x, float y, const FVector2D& viewport) {
    auto& b = p.composed.bubble;
    if (!ui::nameplate_bubble::Shown(b) || g_dpi <= 0.f || p.bodyUnits.Y <= 0.f || p.bubbleUnits.Y <= 0.f) return;
    if (coop::dev::nameplate_drill::RedHoldRoot()) return;   // the red's plate holds its bubble, as the root is held
    const float k = g_dpi * p.scale;   // window pixels per unit of the plate's parts
    const float w = p.bubbleUnits.X * k, h = p.bubbleUnits.Y * k;
    const float body = (p.bodyUnits.Y + ui::nameplate_bubble::Gap(b)) * k;   // from the plate's bottom to a bubble over it
    const float over = y - body - h - kMarginPx;                             // room to spare; below 0 it does not fit
    const float under = viewport.Y - kMarginPx - (y + h);
    if (p.pickSide && !p.bubbleUnitsDirty) {
        p.pickSide = false;
        p.under = over < 0.f && under > over;
    } else if (p.under) {
        if (over >= kSideSparePx || (under < 0.f && over >= under + kSideSparePx)) p.under = false;
    } else if (over < 0.f && under >= over + kSideSparePx) {
        p.under = true;
    }
    const float left = x - w * 0.5f, right = x + w * 0.5f;
    float dx = 0.f;
    if (left < kMarginPx) dx = kMarginPx - left;
    else if (right > viewport.X - kMarginPx) dx = viewport.X - kMarginPx - right;
    const float dy = p.under ? h + body : 0.f;   // the bubble's height, the body's and the gap
    ui::nameplate_bubble::Hold(b, FVector2D{std::round(dx) / k, std::round(dy) / k});
}

bool NearEdge(float x, float y, const FVector2D& viewport) {
    return x < kEdgeBandPx || x > viewport.X - kEdgeBandPx || y < kEdgeBandPx || y > viewport.Y - kEdgeBandPx;
}

// Holds the point so that a body of the size last read stays on the screen; a size not read yet holds nothing. The bubble over
// it is no part of that size: it holds itself (HoldBubble).
void HoldOnScreen(const Plate& p, float& x, float& y, const FVector2D& viewport) {
    const float m = kMarginPx;
    if (p.size.X <= 0.f || p.size.Y <= 0.f) return;
    const float w = p.size.X * std::max(p.scale, 0.2f), h = p.size.Y * std::max(p.scale, 0.2f);
    const float lo = m + w * 0.5f, hi = viewport.X - m - w * 0.5f;
    if (lo <= hi) x = std::clamp(x, lo, hi);
    const float top = m + h, bottom = viewport.Y - m;
    if (top <= bottom) y = std::clamp(y, top, bottom);
}

// Keeps the plate's body on the screen: a peer whose head sits past an edge still shows its label at
// the edge. The body's size is Slate's last arranged one, asked only when the head is near an edge and the content changed
// since it was last read (after a couple of ticks, for Slate to arrange the change); between, the size read is kept.
void Clamp(Plate& p, float& x, float& y, const FVector2D& viewport) {
    if (!NearEdge(x, y, viewport)) return;
    if (p.sizeDirty && p.sizeWait <= 0) {
        FVector2D topLeft{}, size{};
        void* const held = coop::dev::nameplate_drill::RedHoldRoot() ? p.root : p.composed.body;
        if (U::WidgetScreenRect(held, topLeft, size) && size.X > 0.f && size.Y > 0.f) {
            p.size = size;
            p.sizeDirty = false;
        }
    }
    HoldOnScreen(p, x, y, viewport);
}

// Puts the plate at its head's point, held on the screen, on a whole pixel; written when that pixel changed. Its bubble is
// then held from there.
void PutAt(Plate& p, const coop::nameplate::Plate& pl, const FVector2D& viewport, bool haveViewport) {
    float x = pl.x, y = pl.y;
    if (haveViewport) Clamp(p, x, y, viewport);
    x = OnPixel(x);
    y = OnPixel(y);
    if (!coop::dev::nameplate_drill::RedSkipPlace() && (x != p.posX || y != p.posY)) {
        U::SetPositionInViewport(p.root, x, y);
        p.posX = x;
        p.posY = y;
    }
    if (haveViewport) HoldBubble(p, x, y, viewport);
}

// Every row a plate's look depends on tells the next Tick to build the plates again: the spec (and the text size baked into
// Slate at build) is read once per rebuild, never per frame.
void SubscribeStyleRows() {
    namespace CR = coop::config_registry;
    namespace CF = coop::config;
    CF::Subscribe(CR::rows::ui_plate_size, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_preset, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_name_font, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_name_colour, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_ping, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_health, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_health_place, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_health_colours, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_hunger, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_sleep, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_voice, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_away, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_bubble, &OnStyleChanged);
    CF::Subscribe(CR::rows::ui_plate_backdrop, &OnStyleChanged);
}

}  // namespace

void Tick() {
    coop::nameplate::GetSnapshot(g_snap);
    if (g_devHead) UseDevHead(g_snap);

    // The size pref and the spec are read once, and again only when one of their rows changes: the text is baked into Slate at
    // build, so a plate is built again when the pair differs from what it was built from. A plate in view keeps drawing as it
    // was until its turn (Ensure), so none is missing for a frame. A row set to the value it held changes nothing.
    static const bool sSubscribed = (SubscribeStyleRows(), true);
    (void)sSubscribed;
    if (g_sizePref <= 0.f || g_rebuildPending.exchange(false, std::memory_order_acquire)) {
        const float size = coop::config::ResolveFloat(coop::config_registry::rows::ui_plate_size);
        const bool off = coop::plate_style::CurrentPreset() == coop::plate_style::PresetId::Off;
        g_off = off && !coop::dev::nameplate_drill::RedIgnoresOff();
        // Off has no spec to read; g_spec stays what the plates that exist were built from.
        const coop::plate_style::PlateSpec spec = off ? g_spec : coop::plate_style::Current();
        if (g_sizePref <= 0.f || size != g_sizePref || !(spec == g_spec)) {
            g_sizePref = size;
            g_spec = spec;
            for (Plate& p : g_plates) p.stale = p.root != nullptr;
            for (int& n : g_buildFails) n = 0;
        }
    }

    // A world's widgets do not outlive it: the Slate tree dies at the level load and the objects are the world's to collect.
    // Forgotten without a call on them, when the world identity says the world changed; the next sight builds them again.
    static const bool sListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)sListening;
    if (g_worldChanged.exchange(false, std::memory_order_acquire)) ForgetAll();

    const coop::nameplate::Plate* bySlot[kMaxSlots] = {};
    for (int i = 0; i < g_snap.count; ++i) {
        const int s = g_snap.plates[i].slot;
        if (s >= 0 && s < kMaxSlots) bySlot[s] = &g_snap.plates[i];
    }

    // At the menu, with nobody to label, or with the style Off: every plate leaves the viewport.
    if (g_snap.count <= 0 || g_off) {
        for (Plate& p : g_plates) {
            if (!p.root) continue;
            if (!Alive(p)) { Forget(p); continue; }
            if (p.stale) { Retire(p); continue; }
            if (p.inViewport) {
                E::RemoveWidgetFromViewport(p.root);
                p.inViewport = false;
                p.vis = kCollapsed;
            }
        }
        return;
    }

    // Nothing shows while the pause menu is up. A slot hidden by its own pref is not in the snapshot.
    const bool suppressed = ui::pause_menu_state::IsPauseMenuOpen();
    FVector2D viewport{};
    bool haveViewport = false;
    int builds = 0;
    for (int s = 0; s < kMaxSlots; ++s) {
        Plate& p = g_plates[s];
        if (p.root && !Alive(p)) Forget(p);
        const coop::nameplate::Plate* pl = bySlot[s];
        const bool show = pl && pl->onScreen && pl->alpha > 0.02f && !suppressed;
        if (!show) {
            if (p.stale) Retire(p);   // out of sight: nothing to keep drawing, and the next sight builds it
            else if (p.root) Hide(p);
            continue;
        }
        if (!Ensure(p, s, builds)) continue;
        if (!p.inViewport) {
            PutOnViewport(p.root);
            p.inViewport = true;
            p.posX = p.posY = -1e9f;   // a plate put back is placed again
        }
        if (!haveViewport) haveViewport = E::GetViewportSize(viewport);

        if (Apply(p, *pl)) {
            p.sizeDirty = true;
            p.bodyUnitsDirty = true;
            p.sizeWait = 2;
        } else if (p.sizeWait > 0) {
            --p.sizeWait;
        }
        if (haveViewport) ReadHoldSizes(p, viewport);
        PutAt(p, *pl, viewport, haveViewport);
        if (p.vis != kVisible) {
            E::SetWidgetVisibility(p.root, kVisible);
            p.vis = kVisible;
        }
        ++p.shown;
    }
}

void Place() {
    if (g_worldChanged.load(std::memory_order_acquire)) return;   // the next Tick forgets the plates
    coop::nameplate::GetSnapshot(g_snap);
    if (g_devHead) UseDevHead(g_snap);
    FVector2D viewport{};
    bool haveViewport = false;
    for (int i = 0; i < g_snap.count; ++i) {
        const coop::nameplate::Plate& pl = g_snap.plates[i];
        if (!pl.onScreen || pl.slot < 0 || pl.slot >= kMaxSlots) continue;
        Plate& p = g_plates[pl.slot];
        if (p.vis != kVisible || !p.inViewport || !Alive(p)) continue;
        if (!haveViewport) haveViewport = E::GetViewportSize(viewport);
        PutAt(p, pl, viewport, haveViewport);
    }
}

bool PartsOf(int slot, Parts& out) {
    if (slot < 0 || slot >= kMaxSlots) return false;
    const Plate& p = g_plates[slot];
    if (!Alive(p)) return false;
    const NC::Composed& c = p.composed;
    out.root = p.root;
    out.body = c.body;
    out.bubble = c.bubble.holder;
    out.nick = c.name;
    out.ping = c.ping;
    out.backdrop = c.backdrop;
    out.voice = c.voice;
    out.awayBox = c.awayBox;
    out.away = c.away;
    out.healthBox = c.healthBox;
    out.healthText = c.healthText;
    out.healthClose = c.healthClose;
    out.healthHeart = c.healthHeart;
    out.nameRow = c.nameRow;
    out.stats = c.stats;
    out.barFill = c.barFill;
    out.foodText = c.foodText;
    out.sleepText = c.sleepText;
    out.spec = c.spec;
    out.healthApplied = c.healthApplied;
    out.scale = p.scale;
    out.shownTicks = p.shown;
    return true;
}

void DevSetHead(const DevHead* head) { g_devHead = head; }

bool PlacementOf(int slot, float x, float y, Placement& out) {
    if (slot < 0 || slot >= kMaxSlots) return false;
    const Plate& p = g_plates[slot];
    FVector2D viewport{};
    if (!Alive(p) || p.posX <= -1e8f || !E::GetViewportSize(viewport)) return false;
    out.writtenX = p.posX;
    out.writtenY = p.posY;
    if (NearEdge(x, y, viewport)) HoldOnScreen(p, x, y, viewport);
    out.heldX = OnPixel(x);
    out.heldY = OnPixel(y);
    out.shown = p.inViewport && p.vis == kVisible;
    return true;
}

}  // namespace ui::nameplate_widget
