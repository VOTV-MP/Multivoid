// ui/object_labels.cpp -- see ui/object_labels.h.

#include "ui/object_labels.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/object_overlay.h"
#include "coop/dev/perf_probe.h"
#include "coop/input/input_owner.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace ui::object_labels {
namespace {

namespace CF = coop::config;
namespace OO = coop::dev::object_overlay;
namespace PP = coop::dev::perf_probe;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
using ue_wrap::FLinearColor;
using ue_wrap::FVector2D;

// Under the ping marks and the plates (200) and every screen of ours.
constexpr int     kViewportZ = 199;
constexpr uint8_t kCollapsed = 1, kHidden = 2, kHitTestInvisible = 3;  // ESlateVisibility
constexpr int     kBuildPerTick = 4;  // new label boxes a tick: switching on is spread over several

// Slate units.
constexpr int32_t kNamePx = 13, kLinePx = 11, kTotalsPx = 13;
constexpr float   kShadowUnits = 2.f;
constexpr float   kDotUnits = 5.f;
constexpr float   kAnchorX = 2.5f, kAnchorY = 6.f;  // the dot's centre from the box's top-left: where the object is
constexpr float   kTextGapUnits = 4.5f;             // from the dot to its lines
constexpr float   kTotalsDownUnits = 64.f, kTotalsInUnits = 10.f;  // below the game's fps counter and hotbar
constexpr float   kCullUnits = 60.f;  // a label sliding off the edge stays this long, so that it does not pop

// The distance sizing of the plates: full size up close, about 1/distance to a legible floor.
constexpr float kFullSizeCm = 600.f;
constexpr float kMinScale = 0.45f;

constexpr float kMovePx = 0.5f;
constexpr float kStep = 0.02f;  // of scale and opacity

FLinearColor KindColour(uint8_t kind) {
    switch (kind) {
    case 0:  return NS::Srgb(110, 205, 255, 245.f / 255.f);  // a wire mirror
    case 1:  return NS::Srgb(150, 255, 150, 245.f / 255.f);  // a tracked local
    default: return NS::Srgb(255, 170, 64);                  // untracked: it cannot mirror-sync
    }
}
FLinearColor Grey() { return NS::Srgb(225, 225, 225, 225.f / 255.f); }
FLinearColor Outline() { return FLinearColor{0.f, 0.f, 0.f, 210.f / 255.f}; }

// Green when full, through yellow, red when empty, in ten steps; grey with no maximum known (step -1).
FLinearColor HealthColour(int step) {
    if (step < 0) return Grey();
    const float f = static_cast<float>(step) / 10.f;
    const int r = static_cast<int>(255.f * std::min(1.f, 2.f - 2.f * f));
    const int g = static_cast<int>(255.f * std::min(1.f, 2.f * f));
    return NS::Srgb(r, g, 40, 245.f / 255.f);
}

// One pool place: its widgets and the last value written to each, so that an unchanged one costs no dispatch. It keeps its
// object from one snapshot to the next (Assign), collapsed too: the order of a snapshot moves with every turn of the view.
struct Box {
    void*   box = nullptr;
    void*   dot = nullptr;
    void*   text[4] = {};
    bool    up = false;       // not collapsed
    float   scale = -1.f, opacity = -1.f, x = -1e9f, y = -1e9f;
    int     kind = -1;
    int     health = -2;      // the health line's colour step
    char    line[4][56] = {};
    void*   actor = nullptr;  // the object it stands for
    int32_t actorIdx = -1;
    float   dist = 0.f;
};

ue_wrap::GcPin g_pin;  // roots the widget while it lives
void*    g_root = nullptr;
int32_t  g_rootIdx = -1;
void*    g_overlay = nullptr;
void*    g_totals = nullptr;
char     g_status[sizeof(OO::Snapshot::status)] = {};
bool     g_rootShown = false;
bool     g_failed = false;        // the build failed in this world
bool     g_worldChanged = false;  // set by the world identity's listener
Box      g_boxes[OO::kMaxLabels];
uint32_t g_seen = 0;              // the snapshot the widgets show; kStale after a world change
constexpr uint32_t kStale = UINT32_MAX;

uint32_t g_costUpdates = 0;
unsigned long long g_costTicks = 0, g_costWorst = 0;

void OnWorldChange() noexcept {
    g_worldChanged = true;
    g_seen = kStale;
}

// Forgotten with no call on any widget: it went with its world, or it was just taken off the viewport.
void Forget() {
    g_pin.Release();
    g_root = g_overlay = g_totals = nullptr;
    g_rootIdx = -1;
    g_status[0] = '\0';
    g_rootShown = false;
    for (Box& b : g_boxes) b = Box{};
}

bool Alive() { return g_root && R::IsLiveByIndex(g_root, g_rootIdx); }

void TakeDown() {
    if (Alive()) E::RemoveWidgetFromViewport(g_root);
    Forget();
}

void Fail(const char* what) {
    TakeDown();
    g_failed = true;
    UE_LOGW("object_labels: %s did not build -- no labels in this world", what);
}

// The text of every line: the game's UI font with an outline and a shadow, so it stays legible over any scene.
void* Text(void* outer, int32_t size, const FLinearColor& colour, uint8_t justify) {
    void* const t = NS::Spawn(P::name::TextBlockClass, outer);
    if (!t || !U::StyleTextBlock(t, size, colour, justify, U::FontFace::Ui)) return nullptr;
    U::SetTextOutline(t, 1, Outline());
    U::SetTextShadow(t, kShadowUnits, kShadowUnits, NS::Black());
    return t;
}

// The widget on the viewport, filling the screen, with the totals line at its top right.
bool Build() {
    static const bool sListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)sListening;
    void* const outer = E::GetWorldContext();  // the GameInstance: the widget is no world's child
    void* root = nullptr;
    void* overlay = nullptr;
    if (!outer || !NS::SpawnTreeRoot(outer, root, overlay)) return false;
    void* const totals = Text(overlay, kTotalsPx, NS::Srgb(255, 235, 130, 235.f / 255.f), NS::kJustRight);
    void* const slot = totals ? U::AddChild(overlay, totals) : nullptr;
    if (!slot) return false;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kRight, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, 0.f, kTotalsDownUnits, kTotalsInUnits, 0.f);
    E::SetWidgetVisibility(root, kHitTestInvisible);
    if (!g_pin.Pin(root)) return false;
    if (!E::AddWidgetToViewport(root, kViewportZ)) {
        g_pin.Release();
        return false;
    }
    g_root = root;
    g_rootIdx = R::InternalIndexOf(root);
    g_overlay = overlay;
    g_totals = totals;
    g_rootShown = true;
    return true;
}

// One pool place, put together whole and then added to the panel that is already on the screen, collapsed until it has
// been placed.
bool BuildBox(Box& b) {
    void* const row = NS::Spawn(L"HorizontalBox", g_overlay);
    void* const size = row ? NS::Spawn(L"SizeBox", row) : nullptr;
    void* const dot = size ? NS::Spawn(L"Image", size) : nullptr;
    void* const column = dot ? NS::Spawn(P::name::VerticalBoxClass, row) : nullptr;
    if (!column || !U::SetSizeBoxWidth(size, kDotUnits) || !U::SetSizeBoxHeight(size, kDotUnits) || !U::SetContent(size, dot))
        return false;
    void* const dotSlot = NS::AddHFill(row, size, 0.f, NS::kFill, NS::kTop);
    void* const textSlot = dotSlot ? NS::AddHFill(row, column, 0.f, NS::kFill, NS::kTop) : nullptr;
    if (!textSlot) return false;
    NS::SetSlotPadding(dotSlot, P::off::UHorizontalBoxSlot_Padding, 0.f, kAnchorY - kDotUnits * 0.5f, 0.f, 0.f);
    NS::SetSlotPadding(textSlot, P::off::UHorizontalBoxSlot_Padding, kTextGapUnits, 0.f, 0.f, 0.f);
    void* text[4] = {};
    for (int i = 0; i < 4; ++i) {
        text[i] = Text(column, i == 0 ? kNamePx : kLinePx, Grey(), NS::kJustLeft);
        if (!text[i] || !NS::AddVFill(column, text[i], 0.f, NS::kLeft, NS::kTop)) return false;
        E::SetWidgetVisibility(text[i], kCollapsed);
    }
    U::SetRenderTransformPivot(row, 0.f, 0.f);  // scaled about its corner, so the anchor's offset scales with it
    E::SetWidgetVisibility(row, kCollapsed);
    void* const slot = U::AddChild(g_overlay, row);
    if (!slot) return false;
    // Through the slot's own setters: the panel is live, where a raw write does not reach the screen.
    const uint8_t left = NS::kLeft, top = NS::kTop;
    U::CallOneValue(slot, L"OverlaySlot", L"SetHorizontalAlignment", &left, sizeof(left));
    U::CallOneValue(slot, L"OverlaySlot", L"SetVerticalAlignment", &top, sizeof(top));
    b.box = row;
    b.dot = dot;
    for (int i = 0; i < 4; ++i) b.text[i] = text[i];
    return true;
}

void Collapse(Box& b) {
    if (!b.up) return;
    E::SetWidgetVisibility(b.box, kCollapsed);
    b.up = false;
}

// [dev] The red arm of coop/dev/object_labels_drill: every label stays at the screen's corner, where it was built. Read once.
bool RedUnplaced() {
    static const bool red = CF::ResolveEnum(::coop::config_registry::rows::object_labels_drill) == "red";
    return red;
}

void Write(Box& b, const OO::Label& L, float dpi) {
    const float scale = L.dist <= kFullSizeCm ? 1.f : std::max(kFullSizeCm / L.dist, kMinScale);
    if (std::fabs(scale - b.scale) >= kStep) {
        b.scale = scale;
        U::SetRenderScale(b.box, scale);
    }
    const float opacity = std::clamp(L.alpha, 0.f, 1.f);
    if (std::fabs(opacity - b.opacity) >= kStep) {
        b.opacity = opacity;
        E::SetWidgetRenderOpacity(b.box, opacity);
    }
    const float x = L.x / dpi - kAnchorX * b.scale, y = L.y / dpi - kAnchorY * b.scale;
    if (!RedUnplaced() && (std::fabs(x - b.x) * dpi >= kMovePx || std::fabs(y - b.y) * dpi >= kMovePx)) {
        b.x = x;
        b.y = y;
        U::SetRenderTranslation(b.box, FVector2D{x, y});
    }
    if (static_cast<int>(L.kind) != b.kind) {
        b.kind = L.kind;
        U::SetImageTint(b.dot, KindColour(L.kind));
        E::SetTextBlockColorDispatch(b.text[0], KindColour(L.kind));
    }
    const char* const lines[4] = {L.line1, L.line2, L.line3, L.line4};
    for (int i = 0; i < 4; ++i) {
        if (std::strcmp(lines[i], b.line[i]) == 0) continue;
        const bool was = b.line[i][0] != '\0', is = lines[i][0] != '\0';
        std::snprintf(b.line[i], sizeof(b.line[i]), "%s", lines[i]);
        if (is) E::SetWidgetText(b.text[i], coop::text::FromUtf8Lossy(lines[i]).c_str());
        if (was != is) E::SetWidgetVisibility(b.text[i], is ? kHitTestInvisible : kCollapsed);
    }
    const int health = L.healthFrac < 0.f ? -1 : static_cast<int>(std::lround(L.healthFrac * 10.f));
    if (L.line4[0] && health != b.health) {
        b.health = health;
        E::SetTextBlockColorDispatch(b.text[3], HealthColour(health));
    }
    b.actor = L.actor;
    b.actorIdx = L.actorIdx;
    b.dist = L.dist;
    if (!b.up) {
        E::SetWidgetVisibility(b.box, kHitTestInvisible);
        b.up = true;
    }
}

void ShowRoot(bool shown) {
    if (!g_root || shown == g_rootShown) return;
    g_rootShown = shown;
    E::SetWidgetVisibility(g_root, shown ? kHitTestInvisible : kCollapsed);
}

bool OnScreen(const OO::Label& L, const FVector2D& screen, float cull) {
    return L.alpha > kStep && L.x >= -cull && L.y >= -cull && L.x <= screen.X + cull && L.y <= screen.Y + cull;
}

// Which label each pool place shows: its own object's, else one no place holds yet; null for none.
void Assign(const OO::Snapshot& s, const FVector2D& screen, float cull, const OO::Label* (&shows)[OO::kMaxLabels]) {
    const OO::Label* fresh[OO::kMaxLabels];
    int freshCount = 0;
    for (int i = 0; i < s.count; ++i) {
        const OO::Label& L = s.labels[i];
        if (!OnScreen(L, screen, cull)) continue;
        int own = 0;
        while (own < OO::kMaxLabels && (g_boxes[own].actor != L.actor || g_boxes[own].actorIdx != L.actorIdx || shows[own])) ++own;
        if (own < OO::kMaxLabels) shows[own] = &L;
        else fresh[freshCount++] = &L;
    }
    for (int place = 0, next = 0; place < OO::kMaxLabels && next < freshCount; ++place)
        if (!shows[place]) shows[place] = fresh[next++];
}

void Draw(const OO::Snapshot& s) {
    if (std::exchange(g_worldChanged, false)) {
        Forget();
        g_failed = false;
    }
    if (g_root && !Alive()) Forget();
    if (!s.on) {
        TakeDown();
        return;
    }
    // Nothing over the pause menu or a join's cover.
    if (ui::pause_menu_state::IsPauseMenuOpen() || coop::input::input_owner::CoverUp()) {
        ShowRoot(false);
        return;
    }
    if (!g_root) {
        if (g_failed) return;
        if (!Build()) {
            Fail("the widget");
            return;
        }
    }
    ShowRoot(true);
    FVector2D screen{};
    float dpi = 1.f;
    if (!E::GetViewportSize(screen)) return;
    if (!U::ViewportScale(E::GetWorldContext(), dpi) || dpi <= 0.f) dpi = 1.f;
    if (std::strcmp(s.status, g_status) != 0) {
        std::snprintf(g_status, sizeof(g_status), "%s", s.status);
        E::SetWidgetText(g_totals, coop::text::FromUtf8Lossy(g_status).c_str());
    }
    const OO::Label* shows[OO::kMaxLabels] = {};
    Assign(s, screen, kCullUnits * dpi, shows);
    int built = 0;
    for (int i = 0; i < OO::kMaxLabels; ++i) {
        Box& b = g_boxes[i];
        const OO::Label* const L = shows[i];
        if (!L) {
            Collapse(b);
            continue;
        }
        if (!b.box) {
            if (built == kBuildPerTick) continue;
            ++built;
            if (!BuildBox(b)) {
                Fail("a label");
                return;
            }
        }
        Write(b, *L, dpi);
    }
}

bool Collapsed(void* widget) {
    const auto visibility = U::WidgetVisibility(widget);
    return !visibility || *visibility == kCollapsed || *visibility == kHidden;
}

}  // namespace

void Tick() {
    const OO::Snapshot& s = OO::Current();
    if (s.serial == g_seen) return;  // nothing new: with the overlay off, this compare is the whole cost
    UE_ASSERT_GAME_THREAD("object_labels::Tick");
    g_seen = s.serial;
    PP::Scope perf(PP::Bucket::ObjectLabels);
    const unsigned long long start = PP::NowTicks();
    Draw(s);
    const unsigned long long spent = PP::NowTicks() - start;
    ++g_costUpdates;
    g_costTicks += spent;
    g_costWorst = std::max(g_costWorst, spent);
}

View Look(const void* actor) {
    View v;
    v.serial = g_seen;
    bool inViewport = false;
    if (!Alive() || !U::IsInViewport(g_root, inViewport)) return v;
    v.shown = inViewport && !Collapsed(g_root);
    v.totals = g_totals;
    float nearest = 0.f;
    for (const Box& b : g_boxes) {
        if (!b.box || Collapsed(b.box)) continue;
        ++v.labels;
        if (actor ? b.actor != actor : (v.box && b.dist >= nearest)) continue;
        nearest = b.dist;
        v.box = b.box;
        for (int i = 0; i < 4; ++i) v.text[i] = b.text[i];
        v.actor = b.actor;
        v.actorIdx = b.actorIdx;
    }
    return v;
}

void ResetCost() {
    g_costUpdates = 0;
    g_costTicks = g_costWorst = 0;
}

Cost ReadCost() {
    Cost c;
    c.updates = g_costUpdates;
    c.meanMs = g_costUpdates ? PP::TicksToMs(g_costTicks) / g_costUpdates : 0.0;
    c.worstMs = PP::TicksToMs(g_costWorst);
    return c;
}

}  // namespace ui::object_labels
