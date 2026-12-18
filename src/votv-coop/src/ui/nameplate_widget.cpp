// ui/nameplate_widget.cpp -- see ui/nameplate_widget.h.

#include "ui/nameplate_widget.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/nameplate_drill.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "ui/link_format.h"
#include "ui/multiplayer_menu.h"
#include "ui/nameplate_bubble.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace ui::nameplate_widget {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
using ue_wrap::FLinearColor;
using ue_wrap::FVector2D;

constexpr int kMaxSlots = static_cast<int>(coop::players::kMaxPeers);

// The plates sit under every screen of ours (the game's menus take the viewport's higher orders) and over the game's HUD.
constexpr int kViewportZ = 200;
// ESlateVisibility: Collapsed takes no room and draws nothing; HitTestInvisible draws and never takes a click.
constexpr uint8_t kCollapsed = 1, kVisible = 3;

// The base text size and bar size in Slate units, multiplied at build time by the player's size pref (the ui.scale row):
// the viewport's DPI scale turns them into pixels once, so no resolution factor of ours is applied on top. The margin is in
// window pixels, like the positions it clamps.
constexpr float kNickPx = 16.f;
constexpr float kBarW = 44.f, kBarH = 5.f;
constexpr float kMarginPx = 6.f;
// A head this close to a viewport edge may push the plate past it, so its size is asked of Slate; elsewhere it is not.
constexpr float kEdgeBandPx = 300.f;

struct Plate {
    ue_wrap::GcPin pin;                     // roots the widget while it is alive; dropped with it
    void* root = nullptr;
    void* nick = nullptr;
    void* ping = nullptr;
    void* badge = nullptr;
    void* bar = nullptr;
    int32_t idx = -1;                       // the root's slot in the object array, for the liveness read
    bool inViewport = false;
    uint8_t vis = 0xFF;                     // the visibility last written; 0xFF = none yet
    float scale = -1.f, opacity = -1.f;     // the render scale and opacity last written
    int32_t nickRgb = -1;                   // the colour the two text blocks carry, as 0xRRGGBB
    int fill = -1;                          // the bar's colour kind last written
    int pct = -1;                           // the bar's percent last written
    int icon = -1;                          // the voice badge last written
    uint32_t shown = 0;                     // ticks it was placed and visible since it was built
    float posX = -1e9f, posY = -1e9f;       // the position last written; far off until the first placement
    FVector2D size{};                       // Slate's last arranged size, read when the content changed; 0 = not read yet
    bool sizeDirty = true;                  // the content changed since `size` was read
    int sizeWait = 0;                       // ticks left before Slate has arranged the changed content
    ui::nameplate_bubble::State bubble;     // the chat bubble above the nick
    char nickText[coop::text::kNickBufBytes] = {};
    char pingText[24] = {};
};

// A plate that did not build is tried again after this long, and said once until one builds.
constexpr uint64_t kBuildRetryMs = 2000;
// A change to the position under this many pixels is not written.
constexpr float kMovePx = 0.5f;

Plate g_plates[kMaxSlots];
uint64_t g_buildRetryMs[kMaxSlots] = {};    // per slot: the steady-clock time before which no build is tried
bool g_buildSaid[kMaxSlots] = {};           // per slot: a failed build was logged and none has built since
coop::nameplate::Snapshot g_snap;           // game thread only: too large to sit on the stack every tick
float g_sizePref = 0.f;                     // the ui.scale row as last resolved; 0 = not read yet
std::atomic<bool> g_sizePrefChanged{false}; // set by the row's subscriber; the next Tick takes it
std::atomic<bool> g_worldChanged{false};    // set when the world changes; the next Tick forgets every plate

// Game thread, through the config notifier: only the flag is stored.
void OnSizePrefChanged() { g_sizePrefChanged.store(true, std::memory_order_release); }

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
}

bool Alive(const Plate& p) { return p.root && R::IsLiveByIndex(p.root, p.idx); }

// On the viewport, pivoted at its bottom centre, so the head's point is the middle of the plate's bottom edge. The nameplate
// drill's red arm leaves the plate unplaced (no pivot here, no position in Tick): it stays drawn at the top-left corner,
// where the drill can measure that it is not at the head. A pivoted plate at the origin would lie wholly above the screen and
// never be laid out.
bool PutOnViewport(void* root) {
    if (!E::AddWidgetToViewport(root, kViewportZ)) return false;
    return coop::dev::nameplate_drill::RedSkipPlace() || U::SetAlignmentInViewport(root, 0.5f, 1.f);
}

// A text block of the plate: styled as the game's own labels, outlined, in `row`.
void* AddLabel(void* row, void* tree, const FLinearColor& colour) {
    void* const tb = NS::Spawn(P::name::TextBlockClass, tree);
    if (!tb) return nullptr;
    U::StyleTextBlock(tb, std::max(1, static_cast<int>(std::lround(kNickPx * g_sizePref))), colour, NS::kJustCenter);
    U::SetTextOutline(tb, 1, FLinearColor{0.f, 0.f, 0.f, 1.f});
    E::SetWidgetText(tb, L"");
    return U::AddChild(row, tb) ? tb : nullptr;
}

// UserWidget > VerticalBox > [HorizontalBox: nick, ping, badge] + [SizeBox: ProgressBar]. False, with nothing kept, when a part
// does not build or attach; `say` is whether that is logged.
bool Build(Plate& p, bool say) {
    void* const outer = E::GetWorldContext();   // the GameInstance: the widget outlives no world, but is no world's child
    void* const root = outer ? NS::Spawn(P::name::UserWidgetClass, outer) : nullptr;
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const vbox = tree ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    void* const row = tree ? NS::Spawn(L"HorizontalBox", tree) : nullptr;
    void* const sizeBox = tree ? NS::Spawn(L"SizeBox", tree) : nullptr;
    void* const bar = tree ? NS::Spawn(L"ProgressBar", tree) : nullptr;
    if (!root || !tree || !vbox || !row || !sizeBox || !bar) {
        if (say)
            UE_LOGW("nameplate_widget: a plate did not build (root=%p tree=%p vbox=%p row=%p sizeBox=%p bar=%p)", root, tree, vbox,
                    row, sizeBox, bar);
        return false;
    }
    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(static_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = vbox;

    void* const nick = AddLabel(row, tree, NS::Text());
    void* const ping = AddLabel(row, tree, NS::Text());
    void* const badge = AddLabel(row, tree, NS::Text());
    U::SetSizeBoxWidth(sizeBox, kBarW * g_sizePref);
    U::SetSizeBoxHeight(sizeBox, kBarH * g_sizePref);
    // Auto-sized slots, centred: the row hugs its text and the bar keeps its own width under it.
    // The chat bubble is the first child, so it grows upward from the plate's bottom-centre pivot.
    const bool attached = nick && ping && badge && U::SetContent(sizeBox, bar) &&
                          ui::nameplate_bubble::Attach(p.bubble, tree, vbox, g_sizePref) &&
                          NS::AddVFill(vbox, row, 0.f, NS::kCenter, NS::kFill) && NS::AddVFill(vbox, sizeBox, 0.f, NS::kCenter, NS::kFill);
    if (!attached) {
        if (say) UE_LOGW("nameplate_widget: a plate's parts did not attach to one another");
        return false;
    }
    U::SetProgressPercent(bar, 1.f);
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
    p.nick = nick;
    p.ping = ping;
    p.badge = badge;
    p.bar = bar;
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

// The nick's colour, in this order: the hurt flash wins, then occlusion, then the peer's own pick, then white.
int32_t NickRgb(const coop::nameplate::Plate& pl) {
    if (pl.flash) return 0xFF3030;
    if (pl.occluded) return 0x9E9EA4;
    if (coop::nick_color::IsCustom(pl.colorRGB))
        return (coop::nick_color::R(pl.colorRGB) << 16) | (coop::nick_color::G(pl.colorRGB) << 8) | coop::nick_color::B(pl.colorRGB);
    return 0xFFFFFF;
}

FLinearColor FromRgb(int32_t rgb, float a = 1.f) { return NS::Srgb((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a); }

// The health bar's fill: the flash is red, an occluded plate a darker and more transparent red, otherwise the normal red.
int FillKind(const coop::nameplate::Plate& pl) { return pl.flash ? 0 : pl.occluded ? 1 : 2; }

FLinearColor FillColour(int kind) {
    switch (kind) {
        case 0: return NS::Srgb(255, 48, 48);
        case 1: return NS::Srgb(120, 18, 18, 220.f / 255.f);
        default: return NS::Srgb(190, 30, 30, 235.f / 255.f);
    }
}

// The voice badge's glyph, after a space: the emoji block, drawn by the system's emoji face through the font fallback
// (ue_wrap/engine/font_fallback), monochrome, so it takes the text block's colour. Empty for no badge.
const wchar_t* BadgeGlyph(coop::voice_chat::VoiceIcon icon) {
    using VI = coop::voice_chat::VoiceIcon;
    switch (icon) {
        case VI::Talking:      return L" \U0001F3A4";   // microphone
        case VI::Whispering:   return L" \U0001F509";   // speaker, one wave
        case VI::MicMuted:     return L" \U0001F507";   // speaker, muted
        case VI::Disabled:     return L" \U0001F6AB";   // prohibited
        case VI::Disconnected: return L" \U0001F50C";   // plug
        case VI::Radio:        return L" \U0001F4FB";   // radio
        default:               return L"";
    }
}

// The voice badge's colour: green while a voice is heard and grey when it is off or muted.
FLinearColor BadgeColour(coop::voice_chat::VoiceIcon icon) {
    const bool heard = icon == coop::voice_chat::VoiceIcon::Talking || icon == coop::voice_chat::VoiceIcon::Whispering;
    return heard ? NS::Srgb(120, 235, 140) : NS::Srgb(150, 155, 162);
}

// Writes what changed since the last tick: text and colour writes cost a dispatch each. True when the plate's content
// changed (the nick, the ping, the badge, the scale or the bubble), so the size Slate arranged for it is stale.
bool Apply(Plate& p, const coop::nameplate::Plate& pl) {
    bool changed = false;
    if (std::strcmp(p.nickText, pl.nick) != 0) {
        std::snprintf(p.nickText, sizeof(p.nickText), "%s", pl.nick);
        E::SetWidgetText(p.nick, coop::text::FromUtf8Lossy(p.nickText).c_str());
        changed = true;
    }

    // A plate has one parenthetical slot: a number or nothing. A local link or an unsampled ping reads as a bare name.
    char ping[24] = {};
    if (pl.linkKind != coop::net::LinkKind::Local && pl.ping >= 0) {
        char pb[16];
        ui::link_format::FormatPing(pl.ping, pl.linkKind, pb, sizeof(pb));
        std::snprintf(ping, sizeof(ping), " (%s)", pb);
    }
    if (std::strcmp(p.pingText, ping) != 0) {
        std::snprintf(p.pingText, sizeof(p.pingText), "%s", ping);
        E::SetWidgetText(p.ping, coop::text::FromUtf8Lossy(ping).c_str());
        changed = true;
    }

    const int32_t rgb = NickRgb(pl);
    if (rgb != p.nickRgb) {
        p.nickRgb = rgb;
        E::SetTextBlockColorDispatch(p.nick, FromRgb(rgb));
        E::SetTextBlockColorDispatch(p.ping, FromRgb(rgb));
    }

    if (pl.voiceIcon != p.icon) {
        p.icon = pl.voiceIcon;
        const auto icon = static_cast<coop::voice_chat::VoiceIcon>(pl.voiceIcon);
        E::SetWidgetText(p.badge, BadgeGlyph(icon));
        E::SetTextBlockColorDispatch(p.badge, BadgeColour(icon));
        changed = true;
    }

    const int pct = std::clamp(pl.healthPct, 0, 100);
    if (pct != p.pct) {
        p.pct = pct;
        U::SetProgressPercent(p.bar, static_cast<float>(pct) / 100.f);
    }
    const int fill = FillKind(pl);
    if (fill != p.fill) {
        p.fill = fill;
        U::SetProgressFillColor(p.bar, FillColour(fill));
    }

    // The distance fade and the occlusion halving ride the whole plate as one opacity, the way the overlay's alpha did.
    const float scale = std::clamp(pl.scale, 0.2f, 1.f);
    if (std::fabs(scale - p.scale) > 0.004f) {
        p.scale = scale;
        U::SetRenderScale(p.root, scale);
        changed = true;
    }
    const float opacity = std::clamp(pl.alpha, 0.f, 1.f) * (pl.occluded ? 0.5f : 1.f);
    if (std::fabs(opacity - p.opacity) > 0.01f) {
        p.opacity = opacity;
        E::SetWidgetRenderOpacity(p.root, opacity);
    }

    ui::nameplate_bubble::Update(p.bubble, pl);
    if (p.bubble.layoutDirty) {
        p.bubble.layoutDirty = false;
        changed = true;
    }
    return changed;
}

// Keeps the whole plate on the screen, as the overlay's did: a peer whose head sits past an edge still shows its label at
// the edge. The plate's size is Slate's last arranged one, asked only when the head is near an edge and the content changed
// since it was last read (after a couple of ticks, for Slate to arrange the change); between, the size read is kept.
void Clamp(Plate& p, float& x, float& y, const FVector2D& viewport) {
    const float m = kMarginPx;
    const bool nearEdge = x < kEdgeBandPx || x > viewport.X - kEdgeBandPx || y < kEdgeBandPx || y > viewport.Y - kEdgeBandPx;
    if (!nearEdge) return;
    if (p.sizeDirty && p.sizeWait <= 0) {
        FVector2D topLeft{}, size{};
        if (U::WidgetScreenRect(p.root, topLeft, size) && size.X > 0.f && size.Y > 0.f) {
            p.size = size;
            p.sizeDirty = false;
        }
    }
    if (p.size.X <= 0.f || p.size.Y <= 0.f) return;
    const float w = p.size.X * std::max(p.scale, 0.2f), h = p.size.Y * std::max(p.scale, 0.2f);
    const float lo = m + w * 0.5f, hi = viewport.X - m - w * 0.5f;
    if (lo <= hi) x = std::clamp(x, lo, hi);
    const float top = m + h, bottom = viewport.Y - m;
    if (top <= bottom) y = std::clamp(y, top, bottom);
}

}  // namespace

void Tick() {
    coop::nameplate::GetSnapshot(g_snap);

    // The size pref is read once, and again only when its row changes: the text is baked into Slate at build, so every plate
    // leaves the viewport and is built again at the new size when it is next shown.
    static const bool sSubscribed = (coop::config::Subscribe(coop::config_registry::rows::ui_scale, &OnSizePrefChanged), true);
    (void)sSubscribed;
    if (g_sizePref <= 0.f || g_sizePrefChanged.exchange(false, std::memory_order_acquire)) {
        g_sizePref = coop::config::ResolveFloat(coop::config_registry::rows::ui_scale);
        for (Plate& p : g_plates) {
            if (!p.root) continue;
            if (Alive(p) && p.inViewport) E::RemoveWidgetFromViewport(p.root);
            Forget(p);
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

    // At the menu, or with nobody to label: every plate leaves the viewport.
    if (g_snap.count <= 0) {
        for (Plate& p : g_plates) {
            if (!p.root) continue;
            if (!Alive(p)) { Forget(p); continue; }
            if (p.inViewport) {
                E::RemoveWidgetFromViewport(p.root);
                p.inViewport = false;
                p.vis = kCollapsed;
            }
        }
        return;
    }

    // Nothing shows while the pause menu is up (the overlay's own rule). A slot hidden by its own pref is not in the snapshot.
    const bool suppressed = coop::multiplayer_menu::IsPauseMenuOpen();
    FVector2D viewport{};
    bool haveViewport = false;
    for (int s = 0; s < kMaxSlots; ++s) {
        Plate& p = g_plates[s];
        if (p.root && !Alive(p)) Forget(p);
        const coop::nameplate::Plate* pl = bySlot[s];
        const bool show = pl && pl->onScreen && pl->alpha > 0.02f && !suppressed;
        if (!show) {
            if (p.root) Hide(p);
            continue;
        }
        if (!p.root) {
            const uint64_t now = NowMs();
            if (now < g_buildRetryMs[s] || !E::GetWorldContext()) continue;
            if (!Build(p, !g_buildSaid[s])) {
                Forget(p);
                g_buildSaid[s] = true;
                g_buildRetryMs[s] = now + kBuildRetryMs;
                continue;
            }
            g_buildSaid[s] = false;
        }
        if (!p.inViewport) {
            PutOnViewport(p.root);
            p.inViewport = true;
            p.posX = p.posY = -1e9f;   // a plate put back is placed again
        }
        if (!haveViewport) haveViewport = E::GetViewportSize(viewport);

        if (Apply(p, *pl)) {
            p.sizeDirty = true;
            p.sizeWait = 2;
        } else if (p.sizeWait > 0) {
            --p.sizeWait;
        }
        float x = pl->x, y = pl->y;
        if (haveViewport) Clamp(p, x, y, viewport);
        if (!coop::dev::nameplate_drill::RedSkipPlace() && (std::fabs(x - p.posX) >= kMovePx || std::fabs(y - p.posY) >= kMovePx)) {
            U::SetPositionInViewport(p.root, x, y);
            p.posX = x;
            p.posY = y;
        }
        if (p.vis != kVisible) {
            E::SetWidgetVisibility(p.root, kVisible);
            p.vis = kVisible;
        }
        ++p.shown;
    }
}

bool PartsOf(int slot, Parts& out) {
    if (slot < 0 || slot >= kMaxSlots) return false;
    const Plate& p = g_plates[slot];
    if (!Alive(p)) return false;
    out.root = p.root;
    out.nick = p.nick;
    out.bar = p.bar;
    out.shownTicks = p.shown;
    return true;
}

}  // namespace ui::nameplate_widget
