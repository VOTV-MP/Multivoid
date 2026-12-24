// ui/ping_marks.cpp -- see ui/ping_marks.h.

#include "ui/ping_marks.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/perf_probe.h"
#include "coop/player/nick_color.h"
#include "coop/player/slot_count.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/png_codec.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ui::ping_marks {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
using ue_wrap::FLinearColor;
using ue_wrap::FVector2D;

constexpr int kMaxSlots = static_cast<int>(coop::players::kMaxPeers);

// The marks sit under every screen of ours (the game's menus take the viewport's higher orders) and over the game's HUD.
constexpr int     kViewportZ = 200;
constexpr uint8_t kCollapsed = 1, kVisible = 3;  // ESlateVisibility: Collapsed; HitTestInvisible draws and takes no click

constexpr int   kRipples = 3;
constexpr float kRippleGapSec = 0.55f;   // between two ripples' starts
constexpr float kRippleLifeSec = 1.6f;   // a ripple spreads and fades this long
constexpr float kFadeSec = 0.5f;         // the whole mark fades over its last half second

// Slate units, times kMarkScale; the viewport's DPI scale turns them into pixels.
constexpr float kMarkScale = 1.25f;
constexpr float kRingUnits = 46.f;       // a ripple's last radius at full size
constexpr float kRingFloorUnits = 3.f;
constexpr float kDotUnits = 5.f, kDotFloorUnits = 2.5f;
constexpr float kEdgeUnits = 48.f;       // the arrow's inset from the screen's edge
constexpr float kBoxUnits = 128.f;       // the widget's own square, centred on the mark
constexpr float kFontUnits = 14.f;
constexpr float kShadowUnits = 2.f;      // a whole pixel at half scale: less falls under the letters at some places
constexpr float kArrowToTip = 10.5f, kArrowToLabel = 24.f;  // from the arrow's tip back to its centre and to its label
constexpr float kLabelGap = 4.f;         // from the widest ripple down to the label

// The pictures' own pixels. A picture is white inside a black edge, so one tint colours the white and keeps the edge black.
constexpr int   kRingSide = 128;
constexpr float kRingMidPx = 58.5f;      // the white band's middle, the radius the ripple is sized by
constexpr int   kDotSide = 32;
constexpr float kDotWhitePx = 12.5f;
constexpr int   kArrowSide = 64;
constexpr float kArrowLengthPx = 48.f;   // tip to back, shown 18 units long

constexpr float kRingBox = kRingUnits * kRingSide / kRingMidPx;
constexpr float kDotBox = kDotUnits * kDotSide / kDotWhitePx;
constexpr float kArrowBox = 18.f * kArrowSide / kArrowLengthPx;

constexpr uint32_t kNoColour = 0xFFFFFFFFu;
constexpr float kMovePx = 0.5f;

// ---- the pictures -------------------------------------------------------------------------------------------------------

// `side` x `side` BGRA pixels of one shape: `into` gives each pixel's signed distance inside the shape and inside its white part.
template <typename F>
std::vector<uint8_t> Picture(int side, F into) {
    std::vector<uint8_t> px(static_cast<size_t>(side) * side * 4);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            float outer = 0.f, inner = 0.f;
            into(x + 0.5f, y + 0.5f, outer, inner);
            const auto white = static_cast<uint8_t>(std::clamp(inner + 0.5f, 0.f, 1.f) * 255.f);
            uint8_t* const p = &px[(static_cast<size_t>(y) * side + x) * 4];
            p[0] = p[1] = p[2] = white;
            p[3] = static_cast<uint8_t>(std::clamp(outer + 0.5f, 0.f, 1.f) * 255.f);
        }
    }
    return px;
}

std::vector<uint8_t> RingPicture() {
    return Picture(kRingSide, [](float x, float y, float& outer, float& inner) {
        const float c = kRingSide * 0.5f, d = std::hypot(x - c, y - c);
        outer = std::min(d - 54.f, 63.f - d);
        inner = std::min(d - 56.f, 61.f - d);
    });
}

std::vector<uint8_t> DotPicture() {
    return Picture(kDotSide, [](float x, float y, float& outer, float& inner) {
        const float c = kDotSide * 0.5f, d = std::hypot(x - c, y - c);
        outer = 15.f - d;
        inner = kDotWhitePx - d;
    });
}

// A triangle pointing along +x: the tip at (60,32), its back edge at x = 12.
std::vector<uint8_t> ArrowPicture() {
    return Picture(kArrowSide, [](float x, float y, float& outer, float& inner) {
        const float v[3][2] = {{60.f, 32.f}, {12.f, 58.f}, {12.f, 6.f}};
        outer = 1e9f;
        for (int i = 0; i < 3; ++i) {
            const float ax = v[i][0], ay = v[i][1], bx = v[(i + 1) % 3][0], by = v[(i + 1) % 3][1];
            const float ex = bx - ax, ey = by - ay;
            outer = std::min(outer, (ex * (y - ay) - ey * (x - ax)) / std::hypot(ex, ey));
        }
        inner = outer - 4.f;
    });
}

enum Pic { Ring, Dot, Arrow, kPics };
ue_wrap::GcPin g_texture[kPics];  // ours, and only the images that show them reference them
bool g_textureFailed = false;

void* Texture(Pic which) {
    if (g_texture[which].Held() && R::IsLive(g_texture[which].Raw())) return g_texture[which].Raw();
    if (g_textureFailed) return nullptr;
    const int side = which == Ring ? kRingSide : which == Dot ? kDotSide : kArrowSide;
    const std::vector<uint8_t> bgra = which == Ring ? RingPicture() : which == Dot ? DotPicture() : ArrowPicture();
    std::vector<uint8_t> png;
    void* const tex = ue_wrap::png_codec::EncodePng(bgra.data(), side, side, png)
                          ? U::CreateTextureFromImageBytes(png.data(), png.size())
                          : nullptr;
    if (!tex || !g_texture[which].Pin(tex)) {
        g_textureFailed = true;
        UE_LOGW("ping_marks: a mark's picture could not be made -- pings are not drawn");
        return nullptr;
    }
    return tex;
}

// ---- one player's widget ------------------------------------------------------------------------------------------------

// The last value written, so an unchanged one costs no dispatch.
struct Written {
    float scale = -1.f, opacity = -1.f, x = -1e9f, y = -1e9f;
};

struct View {
    ue_wrap::GcPin pin;  // roots the widget while it lives
    void*   root = nullptr;
    int32_t idx = -1;    // the root's slot in the object array, for the liveness read
    bool    failed = false;  // the build failed in this world
    uint8_t vis = kCollapsed;
    void*   ripple[kRipples] = {};
    void*   dot = nullptr;
    void*   arrow = nullptr;
    void*   label = nullptr;
    Written ripples[kRipples], dots, arrows, labels;
    float   rootX = -1e9f, rootY = -1e9f, angle = -1e9f;
    uint32_t colour = kNoColour;
    int     metres = -1;
    bool    arrowShown = false;
};

View g_views[kMaxSlots];
uint32_t g_shown = 0;           // one bit per slot whose widget is visible
bool g_worldChanged = false;    // set on the game thread by the world identity's listener

void OnWorldChange() noexcept { g_worldChanged = true; }

bool Alive(const View& v) { return v.root && R::IsLiveByIndex(v.root, v.idx); }

// A widget gone with its world, or taken off the viewport: forgotten, with no call on it.
void Forget(View& v) { v = View{}; }

// A picture of `units` (at kMarkScale) in a size box added to `overlay`, centred. The image, or null.
void* AddPicture(void* tree, void* overlay, Pic which, float units) {
    void* const box = NS::Spawn(L"SizeBox", tree);
    void* const image = box ? NS::Spawn(L"Image", tree) : nullptr;
    void* const tex = image ? Texture(which) : nullptr;
    if (!tex) return nullptr;
    U::SetSizeBoxWidth(box, units * kMarkScale);
    U::SetSizeBoxHeight(box, units * kMarkScale);
    U::SetImageTexture(image, tex);
    void* const slot = U::SetContent(box, image) ? U::AddChild(overlay, box) : nullptr;
    if (!slot) return nullptr;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
    E::SetWidgetRenderOpacity(image, 0.f);
    return image;
}

bool Build(View& v) {
    void* const outer = E::GetWorldContext();  // the GameInstance: the widget is no world's child
    void* const root = outer ? NS::Spawn(P::name::UserWidgetClass, outer) : nullptr;
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const box = tree ? NS::Spawn(L"SizeBox", tree) : nullptr;
    void* const overlay = box ? NS::Spawn(L"Overlay", tree) : nullptr;
    if (!overlay || !U::SetContent(box, overlay)) return false;
    U::SetSizeBoxWidth(box, kBoxUnits * kMarkScale);
    U::SetSizeBoxHeight(box, kBoxUnits * kMarkScale);
    for (void*& r : v.ripple)
        if (!(r = AddPicture(tree, overlay, Ring, kRingBox))) return false;
    if (!(v.dot = AddPicture(tree, overlay, Dot, kDotBox))) return false;
    if (!(v.arrow = AddPicture(tree, overlay, Arrow, kArrowBox))) return false;
    v.label = NS::Spawn(P::name::TextBlockClass, tree);
    if (!v.label) return false;
    const int size = std::max(1, static_cast<int>(std::lround(kFontUnits * kMarkScale)));
    U::StyleTextBlock(v.label, size, NS::Text(), 1, U::FontFace::Ui);
    // The outline is under a pixel in a window lower than 1080 and is not drawn there; the HUD's shadow is.
    U::SetTextOutline(v.label, 1, FLinearColor{0.f, 0.f, 0.f, 1.f});
    U::SetTextShadow(v.label, kShadowUnits, kShadowUnits, NS::Black());
    void* const slot = U::AddChild(overlay, v.label);
    if (!slot) return false;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kTop);

    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(static_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = box;

    E::SetWidgetVisibility(root, kCollapsed);  // placed before it is first shown
    if (!v.pin.Pin(root)) return false;
    if (!E::AddWidgetToViewport(root, kViewportZ) || !U::SetAlignmentInViewport(root, 0.5f, 0.5f)) {
        E::RemoveWidgetFromViewport(root);
        v.pin.Release();
        return false;
    }
    v.root = root;
    v.idx = R::InternalIndexOf(root);
    return true;
}

void Hide(int slot) {
    View& v = g_views[slot];
    g_shown &= ~(1u << slot);
    if (!Alive(v) || v.vis == kCollapsed) return;
    E::SetWidgetVisibility(v.root, kCollapsed);
    v.vis = kCollapsed;
}

// ---- the frame ----------------------------------------------------------------------------------------------------------

void Scale(void* w, Written& last, float scale) {
    if (std::fabs(scale - last.scale) <= 0.002f) return;
    last.scale = scale;
    U::SetRenderScale(w, scale);
}

void Opacity(void* w, Written& last, float opacity) {
    if (std::fabs(opacity - last.opacity) <= 0.01f && !(opacity == 0.f && last.opacity != 0.f)) return;
    last.opacity = opacity;
    E::SetWidgetRenderOpacity(w, opacity);
}

void Move(void* w, Written& last, float x, float y) {
    if (std::fabs(x - last.x) < kMovePx && std::fabs(y - last.y) < kMovePx) return;
    last.x = x;
    last.y = y;
    U::SetRenderTranslation(w, FVector2D{x, y});
}

void Colour(View& v, uint32_t packed) {
    if (packed == v.colour) return;
    v.colour = packed;
    const bool own = coop::nick_color::IsCustom(packed);
    const FLinearColor c = own ? NS::Srgb(coop::nick_color::R(packed), coop::nick_color::G(packed), coop::nick_color::B(packed))
                               : NS::Text();
    for (void* r : v.ripple) U::SetImageTint(r, c);
    U::SetImageTint(v.dot, c);
    U::SetImageTint(v.arrow, c);
    E::SetTextBlockColorDispatch(v.label, c);
}

void Label(View& v, float distM) {
    const int metres = static_cast<int>(std::lround(distM));
    if (metres == v.metres) return;
    v.metres = metres;
    char text[32];
    l10n::Fmt(text, sizeof(text), l10n::T("%d m"), metres);
    E::SetWidgetText(v.label, coop::text::FromUtf8Lossy(text).c_str());
}

// The mark on screen: ripples spreading from the spot, a dot, the distance under the widest of them.
void DrawSpot(View& v, const coop::ping::Mark& m, float life) {
    for (int i = 0; i < kRipples; ++i) {
        const float t = (m.ageSec - i * kRippleGapSec) / kRippleLifeSec;
        float opacity = 0.f;
        if (t >= 0.f && t <= 1.f) {
            const float ease = 1.f - (1.f - t) * (1.f - t);  // fast out, slow at the end, as water spreads
            Scale(v.ripple[i], v.ripples[i], std::max(kRingFloorUnits, kRingUnits * m.scale * ease) / kRingUnits);
            opacity = (1.f - t) * life;
        }
        Opacity(v.ripple[i], v.ripples[i], opacity);
    }
    const float dot = std::max(kDotFloorUnits, kDotUnits * m.scale);
    Scale(v.dot, v.dots, dot / kDotUnits);
    Opacity(v.dot, v.dots, life);
    Opacity(v.arrow, v.arrows, 0.f);
    Move(v.label, v.labels, 0.f, (kBoxUnits * 0.5f + kRingUnits * m.scale + kLabelGap) * kMarkScale);
}

// The arrow turned to the mark's way, its tip on the widget's centre.
void Aim(View& v, const coop::ping::Mark& m) {
    const float angle = std::atan2(m.dirY, m.dirX) * 57.29578f;
    if (std::fabs(angle - v.angle) > 0.5f) {
        v.angle = angle;
        U::SetRenderTransformAngle(v.arrow, angle);
    }
    Move(v.arrow, v.arrows, -m.dirX * kArrowToTip * kMarkScale, -m.dirY * kArrowToTip * kMarkScale);
}

// The mark out of view: an arrow at the screen's edge, pointing the way, the distance behind it.
void DrawArrow(View& v, const coop::ping::Mark& m, float life) {
    for (int i = 0; i < kRipples; ++i) Opacity(v.ripple[i], v.ripples[i], 0.f);
    Opacity(v.dot, v.dots, 0.f);
    Opacity(v.arrow, v.arrows, life * (0.75f + 0.25f * std::sin(m.ageSec * 8.f)));
    Aim(v, m);
    // The label's own half is added along the way back, so a wide distance beside a sideways arrow does not cover it.
    FVector2D size{};
    if (!U::WidgetDesiredSize(v.label, size)) size = FVector2D{};
    const float back = kArrowToLabel * kMarkScale + (std::fabs(m.dirX) * size.X + std::fabs(m.dirY) * size.Y) * 0.5f;
    Move(v.label, v.labels, -m.dirX * back, kBoxUnits * 0.5f * kMarkScale - m.dirY * back - size.Y * 0.5f);
}

// Where the ray from the screen's centre along the mark's direction meets the inset rectangle.
FVector2D EdgePoint(const coop::ping::Mark& m, const FVector2D& screen, float insetPx) {
    const FVector2D mid{screen.X * 0.5f, screen.Y * 0.5f};
    const float hx = mid.X - insetPx, hy = mid.Y - insetPx;
    float dx = m.dirX, dy = m.dirY;
    if (dx == 0.f && dy == 0.f) dy = 1.f;
    const float kx = dx != 0.f ? hx / std::fabs(dx) : 1e9f, ky = dy != 0.f ? hy / std::fabs(dy) : 1e9f;
    const float k = std::min(kx, ky);
    return FVector2D{mid.X + dx * k, mid.Y + dy * k};
}

bool OnScreen(const coop::ping::Mark& m, const FVector2D& screen) {
    return m.inFront && m.x >= 0.f && m.y >= 0.f && m.x <= screen.X && m.y <= screen.Y;
}

// The widget's root at the mark, or at the screen's edge toward it, written when it moved kMovePx.
void PutRoot(View& v, const coop::ping::Mark& m, const FVector2D& screen, float dpi) {
    const FVector2D at = OnScreen(m, screen) ? FVector2D{m.x, m.y} : EdgePoint(m, screen, kEdgeUnits * kMarkScale * dpi);
    if (std::fabs(at.X - v.rootX) < kMovePx && std::fabs(at.Y - v.rootY) < kMovePx) return;
    U::SetPositionInViewport(v.root, at.X, at.Y);
    v.rootX = at.X;
    v.rootY = at.Y;
}

// The viewport's size and its DPI scale. False when there is no size.
bool ReadViewport(FVector2D& screen, float& dpi) {
    if (!E::GetViewportSize(screen)) return false;
    if (!U::ViewportScale(E::GetWorldContext(), dpi)) dpi = 1.f;
    return true;
}

}  // namespace

void Tick() {
    static const bool sListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)sListening;
    // A world's widgets do not outlive it: forgotten without a call on them.
    if (std::exchange(g_worldChanged, false)) {
        for (View& v : g_views) Forget(v);
        g_shown = 0;
    }
    const coop::ping::Marks& marks = coop::ping::Current();
    if (marks.count == 0 && g_shown == 0) return;

    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_marks_off);  // [dev] red
    if (s_off) return;

    coop::dev::perf_probe::Scope perf(coop::dev::perf_probe::Bucket::PingDraw);
    const coop::ping::Mark* bySlot[kMaxSlots] = {};
    for (int i = 0; i < marks.count; ++i)
        if (marks.marks[i].slot < kMaxSlots) bySlot[marks.marks[i].slot] = &marks.marks[i];

    const bool suppressed = ui::pause_menu_state::IsPauseMenuOpen();
    FVector2D screen{};
    bool haveScreen = false;
    float dpi = 1.f;
    for (int slot = 0; slot < kMaxSlots; ++slot) {
        View& v = g_views[slot];
        if (v.root && !Alive(v)) {
            Forget(v);
            g_shown &= ~(1u << slot);
        }
        const coop::ping::Mark* const m = bySlot[slot];
        if (!m || suppressed) {
            Hide(slot);
            continue;
        }
        if (!v.root) {
            if (v.failed) continue;
            if (!Build(v)) {
                v.failed = true;
                UE_LOGW("ping_marks: slot %d's mark did not build", slot);
                continue;
            }
        }
        if (!haveScreen) {
            if (!ReadViewport(screen, dpi)) return;
            haveScreen = true;
        }
        const bool onScreen = OnScreen(*m, screen);
        const float life = std::clamp((coop::ping::kLifeSec - m->ageSec) / kFadeSec, 0.f, 1.f);

        Colour(v, m->colorRGB);
        Label(v, m->distM);
        Opacity(v.label, v.labels, life);
        v.arrowShown = !onScreen;
        if (onScreen) DrawSpot(v, *m, life);
        else DrawArrow(v, *m, life);
        PutRoot(v, *m, screen, dpi);
        if (v.vis != kVisible) {
            E::SetWidgetVisibility(v.root, kVisible);
            v.vis = kVisible;
        }
        g_shown |= 1u << slot;
    }
}

void Place() {
    if (g_worldChanged || g_shown == 0) return;  // after a world change the next Tick forgets the widgets
    const coop::ping::Marks& marks = coop::ping::Current();
    FVector2D screen{};
    bool haveScreen = false;
    float dpi = 1.f;
    for (int i = 0; i < marks.count; ++i) {
        const coop::ping::Mark& m = marks.marks[i];
        if (m.slot >= kMaxSlots || !(g_shown & (1u << m.slot))) continue;
        View& v = g_views[m.slot];
        if (v.vis != kVisible || !Alive(v)) continue;
        if (!haveScreen) {
            if (!ReadViewport(screen, dpi)) return;
            haveScreen = true;
        }
        if (v.arrowShown && !OnScreen(m, screen)) Aim(v, m);
        PutRoot(v, m, screen, dpi);
    }
}

bool ShownFor(int slot, void*& outRoot, bool& outArrow) {
    if (slot < 0 || slot >= kMaxSlots) return false;
    const View& v = g_views[slot];
    outRoot = Alive(v) ? v.root : nullptr;
    outArrow = v.arrowShown;
    return outRoot && v.vis == kVisible;
}

}  // namespace ui::ping_marks
