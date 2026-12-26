// ui/nameplate_bubble.cpp -- see ui/nameplate_bubble.h.

#include "ui/nameplate_bubble.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/native_screen.h"

#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace ui::nameplate_bubble {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace CE = ue_wrap::chat_emoji;
using ue_wrap::FLinearColor;
using ue_wrap::FVector2D;

// ESlateVisibility: Collapsed takes no room and draws nothing; HitTestInvisible draws and never takes a click.
constexpr uint8_t kCollapsed = 1, kVisible = 3;

// Sizes are Slate units at the base, times the plate's scale (the viewport's DPI scale supplies the resolution).
constexpr float kBasePx = 14.08f;        // the plate's 16, at 0.88
constexpr float kWrapPx = 240.f;
constexpr float kGapPx = 4.f;            // between the bubble and the nick
constexpr unsigned kMaxRows = 5;
constexpr float kAppearSec = 0.22f;

float EaseOutCubic(float t) {
    const float u = 1.f - t;
    return 1.f - u * u * u;
}

float EaseOutBack(float t) {
    constexpr float c1 = 1.35f;
    constexpr float c3 = c1 + 1.f;
    const float u = t - 1.f;
    return 1.f + c3 * u * u * u + c1 * u * u;
}

FLinearColor BodyColour() { return NS::Srgb(255, 255, 255, 235.f / 255.f); }

// Every bubble's effects share this one budget.
ui::chat_line::Budget g_budget;

// ---- the probe (ui/nameplate_bubble.h) ---------------------------------------------------------------------------------
// One word per slot so a reader on another thread never sees a torn count: bit 31 set once seen, bit 30 set when the build
// failed, then emotes, effect emotes and animated runs a byte each, and the row count in bits 24-27.
std::array<std::atomic<uint32_t>, coop::players::kMaxPeers> g_probe;
// The line each slot's probe is armed for, as its LineKey; 0 = not armed.
std::array<std::atomic<uint64_t>, coop::players::kMaxPeers> g_armed;

// FNV-1a over the line's bytes, never 0 (0 is "not armed").
uint64_t LineKey(std::string_view line) {
    uint64_t h = 1469598103934665603ull;
    for (const char ch : line) {
        h ^= static_cast<unsigned char>(ch);
        h *= 1099511628211ull;
    }
    return h | 1u;
}

void Publish(const State& s, int slot, bool failed) {
    if (slot < 0 || slot >= static_cast<int>(g_armed.size())) return;
    const size_t i = static_cast<size_t>(slot);
    const uint64_t armed = g_armed[i].load(std::memory_order_relaxed);
    if (armed == 0 || (g_probe[i].load(std::memory_order_relaxed) & 0x80000000u)) return;
    if (LineKey(s.line) != armed) return;   // another line's bubble: not the one the drill said
    const auto byte = [](unsigned v) { return static_cast<uint32_t>(std::min(v, 255u)); };
    const ui::chat_line::Built& c = s.content;
    const uint32_t word = 0x80000000u | (failed ? 0x40000000u : 0u) | byte(c.emotes) | (byte(c.effectEmotes) << 8) | (byte(c.animatedRuns) << 16) |
                          (std::min<uint32_t>(c.rows, 15u) << 24);
    g_probe[i].store(word, std::memory_order_relaxed);
}

// ---- the build ---------------------------------------------------------------------------------------------------------
// The rows of the line, as the bubble looks: centred, at most five rows, no nick. False when the build refused.
bool Build(State& s, std::string_view line, bool plain) {
    ui::chat_line::Style style;
    style.px = static_cast<int>(std::lround(kBasePx * s.pref));
    style.wrapPx = kWrapPx * s.pref;
    style.maxRows = kMaxRows;
    style.rowAlign = NS::kCenter;
    style.body = BodyColour();
    style.nick = BodyColour();
    const bool ok = ui::chat_line::Build(s.tree, s.holder, {}, line, 0, 0, style, plain, s.content);
    switch (s.content.fault) {
        case ui::chat_line::Fault::Stage:
            UE_LOGW("nameplate_bubble: the measuring stage did not build");
            break;
        case ui::chat_line::Fault::Piece:
            UE_LOGW("nameplate_bubble: a piece of the bubble did not build or measure; no bubble for this line");
            break;
        case ui::chat_line::Fault::Attach:
            UE_LOGW("nameplate_bubble: the rows of the bubble did not attach; no bubble for this line");
            break;
        case ui::chat_line::Fault::None:
            break;
    }
    return ok;
}

// ---- the tick ----------------------------------------------------------------------------------------------------------
// The one writer of the holder's translation: the hold, and the pop-in's drop on top of it.
void WriteTranslation(const State& s) {
    U::SetRenderTranslation(s.holder, FVector2D{s.hold.X, s.dropPx + s.hold.Y});
}

void Hide(State& s) {
    if (s.vis == kCollapsed) return;
    E::SetWidgetVisibility(s.holder, kCollapsed);
    s.vis = kCollapsed;
    s.layoutDirty = true;
    s.hold = FVector2D{};
    s.dropPx = 1e9f;   // the next show writes the translation afresh
}

}  // namespace

bool Attach(State& s, void* tree, void* plateBox, float pref) {
    void* const holder = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const slot = holder ? NS::AddVFill(plateBox, holder, 0.f, NS::kCenter, NS::kFill) : nullptr;
    if (!slot) return false;
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, kGapPx * pref);
    U::SetRenderTransformPivot(holder, 0.5f, 1.f);   // the pop-in grows from the bubble's bottom, where the nick is
    E::SetWidgetVisibility(holder, kCollapsed);
    s.holder = holder;
    s.tree = tree;
    s.pref = pref;
    s.vis = kCollapsed;
    return true;
}

void Update(State& s, const coop::nameplate::Plate& pl) {
    if (!s.holder) return;
    if (pl.bubbleAlpha <= 0.f || !pl.bubble[0]) { Hide(s); return; }

    // Dev red (chat_bubble_rich_off): the line is built as plain text.
    static const bool plain = coop::config::ResolveFlag(::coop::config_registry::rows::chat_bubble_rich_off);
    CE::BrushTable();   // takes the next step toward the emote table while a line is up
    const uint32_t rev = CE::BrushRevision();
    if (!s.built || s.emoteRev != rev || s.plain != plain || s.line != pl.bubble) {
        if (s.line != pl.bubble) s.appeared = true;
        s.built = true;
        s.emoteRev = rev;
        s.plain = plain;
        s.line.assign(pl.bubble);
        s.layoutDirty = true;
        if (!Build(s, s.line, plain)) Publish(s, pl.slot, true);   // a drill armed for this line learns it will never show
    }
    if (s.content.rows == 0) { Hide(s); return; }

    // The age is the snapshot's, read at the game tick, so the pop-in and the lift ease in tick-rate steps between ticks.
    const float popT      = std::clamp(pl.bubbleAgeSec / kAppearSec, 0.f, 1.f);
    const float fadeIn    = EaseOutCubic(popT);
    const float fadeOut   = std::clamp(pl.bubbleAlpha, 0.f, 1.f);
    const float popScale  = (0.82f + 0.18f * EaseOutBack(popT)) * (0.94f + 0.06f * fadeOut);
    const float enterDrop = 10.f * s.pref * (1.f - fadeIn);
    const float exitLift  = 6.f * s.pref * (1.f - fadeOut);
    const float opacity   = fadeOut * fadeIn;
    if (opacity <= 0.01f) { Hide(s); return; }

    if (s.vis != kVisible) {
        E::SetWidgetVisibility(s.holder, kVisible);
        s.vis = kVisible;
        s.layoutDirty = true;
        s.appeared = true;
    }
    if (std::fabs(popScale - s.scale) > 0.002f) {
        s.scale = popScale;
        U::SetRenderScale(s.holder, popScale);
    }
    const float drop = enterDrop - exitLift;   // down is positive
    if (std::fabs(drop - s.dropPx) > 0.05f) {
        s.dropPx = drop;
        WriteTranslation(s);
    }
    if (std::fabs(opacity - s.opacity) > 0.01f) {
        s.opacity = opacity;
        E::SetWidgetRenderOpacity(s.holder, opacity);
    }

    // The probe's event: this tick shows the line past its pop-in with the emote table settled, so its emotes are known to be
    // emotes (a shortcode is one only once the table is up). Unarmed, which is every shipping tick, this is one atomic load.
    if (popT >= 1.f && CE::BrushTable() != CE::BrushState::Idle) Publish(s, pl.slot, false);

    ui::chat_line::RunEffects(s.content, kBasePx * s.pref, g_budget);
}

bool Shown(const State& s) { return s.holder && s.vis == kVisible; }

float Gap(const State& s) { return kGapPx * s.pref; }

void Hold(State& s, const FVector2D& offset) {
    if (!Shown(s) || (offset.X == s.hold.X && offset.Y == s.hold.Y)) return;
    s.hold = offset;
    WriteTranslation(s);
}

void ArmProbe(int slot, std::string_view line) {
    if (slot < 0 || slot >= static_cast<int>(g_probe.size())) return;
    const size_t i = static_cast<size_t>(slot);
    g_armed[i].store(0, std::memory_order_relaxed);   // nothing publishes while the word is cleared
    g_probe[i].store(0, std::memory_order_relaxed);
    g_armed[i].store(LineKey(line), std::memory_order_relaxed);
}

void DisarmProbes() {
    for (size_t i = 0; i < g_probe.size(); ++i) {
        g_armed[i].store(0, std::memory_order_relaxed);
        g_probe[i].store(0, std::memory_order_relaxed);
    }
}

Probe ReadProbe(int slot) {
    Probe out;
    if (slot < 0 || slot >= static_cast<int>(g_probe.size())) return out;
    const uint32_t w = g_probe[static_cast<size_t>(slot)].load(std::memory_order_relaxed);
    out.seen = (w & 0x80000000u) != 0;
    out.failed = (w & 0x40000000u) != 0;
    out.emotes = w & 0xFFu;
    out.effectEmotes = (w >> 8) & 0xFFu;
    out.animatedRuns = (w >> 16) & 0xFFu;
    out.rows = (w >> 24) & 0xFu;
    return out;
}

}  // namespace ui::nameplate_bubble
