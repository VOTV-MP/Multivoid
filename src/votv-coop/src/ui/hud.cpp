// ui/hud.cpp -- see ui/hud.h.

#include "ui/hud.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_rich.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/dev/object_overlay.h"
#include "coop/dev/ragdoll_bone_overlay.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"   // the radio list's names
#include "coop/player/vidcam_hint.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "ui/chat_emotes.h"
#include "ui/chat_view.h"
#include "ui/fonts.h"
#include "ui/link_format.h"
#include "ui/scale.h"
#include "ui/voice_icons.h"

#include "imgui.h"
#include "l10n/l10n.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace ui::hud {
namespace {

using ui::scale::S;  // 1080p-authored px -> live-resolution px (ui/scale.h)

// The nameplate base text size in px, the size up close. The whole plate scales down with
// distance (about 1/distance, computed by the nameplate module), so it stays proportional to
// the peer's on-screen body instead of looming over a far, shrunken character; 16 px reads at
// a few metres without dominating when a peer stands next to you. Distance also fades the
// opacity, and the scale is capped at 1, so the plate is never bigger than this.
constexpr float kNickPx = 16.f;

// The wrapped rows of each peer's bubble, kept until the line, the font, the size, the width or the
// emote set changes: the wrap runs a parse and a word-wrap measure, the draw every frame.
struct BubbleCacheEntry {
    std::string text;
    ImFont*     font      = nullptr;
    float       basePx    = 0.f;
    float       baseWrapW = 0.f;
    uint32_t    emoteRev  = 0;
    std::vector<ui::chat_emotes::RichRow> rows;
    unsigned    emotes = 0, effectEmotes = 0, animatedRuns = 0;  // what the rows hold, counted at the wrap
    uint64_t    textKey = 0;                                      // LineKey of `text`, for the probe
};

std::array<BubbleCacheEntry, coop::players::kMaxPeers> g_bubbleCache;

// The probe (ui/hud.h), one word per slot so a reader on another thread never sees a torn count: bit 31 set once
// seen, then emotes, effect emotes and animated runs a byte each, and the row count in bits 24-27.
std::array<std::atomic<uint32_t>, coop::players::kMaxPeers> g_bubbleProbe;
// The line each slot's probe is armed for, as its LineKey; 0 = not armed. The probe publishes for that line only.
std::array<std::atomic<uint64_t>, coop::players::kMaxPeers> g_bubbleArmed;

// FNV-1a over the line's bytes, never 0 (0 is "not armed").
uint64_t LineKey(std::string_view line) {
    uint64_t h = 1469598103934665603ull;
    for (const char ch : line) {
        h ^= static_cast<unsigned char>(ch);
        h *= 1099511628211ull;
    }
    return h | 1u;
}

void CountBubbleRows(BubbleCacheEntry& c) {
    c.emotes = c.effectEmotes = c.animatedRuns = 0;
    for (const auto& row : c.rows) {
        for (const auto& pc : row.pieces) {
            if (pc.isEmote) {
                ++c.emotes;
                if (pc.emoteEffect != coop::chat_rich::EmoteEffect::None) ++c.effectEmotes;
            } else if (pc.shake || pc.rainbow) {
                ++c.animatedRuns;
            }
        }
    }
}

void PublishBubbleProbe(int slot) {
    const uint64_t armed = g_bubbleArmed[static_cast<size_t>(slot)].load(std::memory_order_relaxed);
    if (armed == 0) return;
    const BubbleCacheEntry& c = g_bubbleCache[static_cast<size_t>(slot)];
    if (c.textKey != armed) return;  // another line's bubble: not the one the drill said
    const auto byte = [](unsigned v) { return static_cast<uint32_t>(std::min(v, 255u)); };
    const uint32_t word = 0x80000000u | byte(c.emotes) | (byte(c.effectEmotes) << 8) |
                          (byte(c.animatedRuns) << 16) | (std::min<uint32_t>(static_cast<uint32_t>(c.rows.size()), 15u) << 24);
    g_bubbleProbe[static_cast<size_t>(slot)].store(word, std::memory_order_relaxed);
}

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

const std::vector<ui::chat_emotes::RichRow>& ResolveBubbleRows(
    const coop::nameplate::Plate& p,
    ImFont* font,
    float baseBpx,
    float baseWrapW,
    float baseEmoteAdv,
    int maxRows,
    std::vector<ui::chat_emotes::RichRow>& scratch) {
    const uint32_t emoteRev = ui::chat_emotes::Revision();
    const std::string_view sv(p.bubble);

    // Dev red (chat_bubble_rich_off): the line is wrapped as plain text.
    static const bool plain = coop::config::ResolveFlag(::coop::config_registry::rows::chat_bubble_rich_off);

    if (p.slot >= 0 && p.slot < static_cast<int>(g_bubbleCache.size())) {
        BubbleCacheEntry& c = g_bubbleCache[static_cast<size_t>(p.slot)];
        if (c.font != font || c.emoteRev != emoteRev ||
            std::abs(c.basePx - baseBpx) > 0.25f ||
            std::abs(c.baseWrapW - baseWrapW) > 0.5f ||
            c.text != sv) {
            ui::chat_emotes::WrapRichText(sv, 0, 0, font, baseBpx, baseWrapW, baseEmoteAdv, maxRows, c.rows, plain);
            CountBubbleRows(c);
            c.textKey = LineKey(sv);
            c.text.assign(sv);
            c.font = font;
            c.basePx = baseBpx;
            c.baseWrapW = baseWrapW;
            c.emoteRev = emoteRev;
        }
        return c.rows;
    }

    ui::chat_emotes::WrapRichText(sv, 0, 0, font, baseBpx, baseWrapW, baseEmoteAdv, maxRows, scratch, plain);
    return scratch;
}

// Draw `text` at `size` with a cheap outline, a 4-way offset of about 1 px at 1080p and
// proportional above, so it stays legible over any scene.
void TextOutlined(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                  ImU32 col, ImU32 outline, const char* text) {
    const float o = std::max(1.f, S(1.f));
    dl->AddText(font, size, ImVec2(pos.x - o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x + o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y - o), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y + o), outline, text);
    dl->AddText(font, size, pos, col, text);
}

void DrawNameplate(ImDrawList* dl, const coop::nameplate::Plate& p) {
    // A plate has one parenthetical slot, so it cannot say "not applicable" the way the
    // scoreboard's cell can; it shows a number or nothing, and a negative ping renders as a bare
    // name, meaning not sampled yet. A client reads its own roster row for the host's ping, since
    // host and client are one link with one RTT; host-side the host's own row is local, and you
    // never see your own plate. The number is formatted by the shared renderer. The name and the
    // ping are drawn as two pieces (one colour each) but centred as one unit, see the anchor
    // below; the cost is that the nick's centre sits half the suffix's width left of the bar's
    // centre and slides sideways as the latency gains or loses a digit.
    char nickTxt[coop::text::kNickBufBytes];
    std::snprintf(nickTxt, sizeof(nickTxt), "%s", p.nick);
    char pingTxt[20] = {};
    if (p.linkKind != coop::net::LinkKind::Local && p.ping >= 0) {
        char pb[16];
        ui::link_format::FormatPing(p.ping, p.linkKind, pb, sizeof(pb));
        std::snprintf(pingTxt, sizeof(pingTxt), " (%s)", pb);
    }

    // Occlusion, the minecraft nametag shape: a peer behind world geometry keeps a readable plate,
    // but the whole unit (the nick and the health bar; the badge and the outline ride the same
    // alpha) goes grey and half-transparent, so behind-something reads at a glance and nothing
    // vanishes. The hurt flash keeps priority.
    const float a = std::clamp(p.alpha, 0.f, 1.f) * (p.occluded ? 0.5f : 1.f);
    const ImU32 white   = IM_COL32(255, 255, 255, static_cast<int>(a * 245.f));
    const ImU32 gray    = IM_COL32(158, 158, 164, static_cast<int>(a * 245.f));
    const ImU32 red     = IM_COL32(255, 48, 48, static_cast<int>(a * 255.f));
    const ImU32 outline = IM_COL32(0, 0, 0, static_cast<int>(a * 215.f));
    // The peer's custom nick colour replaces the white base; the flash and occluded colours keep
    // priority, since a hurt or hidden peer must read as such regardless of the cosmetic pick.
    const ImU32 base = coop::nick_color::IsCustom(p.colorRGB)
        ? IM_COL32(coop::nick_color::R(p.colorRGB), coop::nick_color::G(p.colorRGB),
                   coop::nick_color::B(p.colorRGB), static_cast<int>(a * 245.f))
        : white;
    const ImU32 textCol = p.flash ? red : (p.occluded ? gray : base);

    // The distance size scale: the whole plate (text, bar, box, gaps) scales as one unit, so a far
    // peer's label stays proportional to their shrunken body. The scale is 1 up close, capped, and
    // shrinks about 1/distance to a legible floor.
    const float s = std::clamp(p.scale, 0.20f, 1.f);
    const float px = S(kNickPx) * s;
    const float barW = S(44.f) * s, barH = S(5.f) * s;
    const float gap = S(10.f) * s;    // nick sits sz.y + gap above the head anchor
    const float barGap = S(4.f) * s;  // bar sits barGap below the anchor

    ImFont* font = ui::fonts::FontFor(ui::fonts::Role::Nameplate);  // per-role font (Settings > Multiplayer interface)
    if (!font) font = ImGui::GetFont();
    // Measured separately because they carry one colour each and are drawn as two calls, not
    // because the anchor centres the nick alone; it does not.
    const ImVec2 sz     = font->CalcTextSizeA(px, FLT_MAX, 0.f, nickTxt);
    const ImVec2 pingSz = pingTxt[0] ? font->CalcTextSizeA(px, FLT_MAX, 0.f, pingTxt)
                                     : ImVec2(0.f, 0.f);

    // Wrap the overhead chat bubble at unscaled base metrics before the on-screen clamp so line
    // breaks never jitter with distance or pop-in scaling, and the clamp reserves the full height;
    // an unclamped stack rendered off the top when looking up at a nearby peer.
    const float baseBpx      = S(kNickPx) * 0.88f;
    const float baseEmoteAdv = baseBpx + S(2.f);
    const float baseRowH     = baseBpx + S(2.f);
    const float baseWrapW    = S(240.f);
    const float rowH         = baseRowH * s;
    constexpr int kMaxRows   = 5;

    std::vector<ui::chat_emotes::RichRow> scratchRows;
    const std::vector<ui::chat_emotes::RichRow>* bubbleRows = nullptr;
    if (p.bubbleAlpha > 0.f && p.bubble[0]) {
        ui::chat_emotes::EnsureLoaded();
        bubbleRows = &ResolveBubbleRows(p, font, baseBpx, baseWrapW, baseEmoteAdv, kMaxRows, scratchRows);
    }
    const int nRows = bubbleRows ? static_cast<int>(bubbleRows->size()) : 0;
    const float bubbleH = nRows > 0 ? rowH * static_cast<float>(nRows) + S(4.f) * s : 0.f;

    // Keep the whole nameplate on-screen: a peer in front of you whose head sits past a screen
    // edge still shows the label at the edge instead of vanishing.
    const ImGuiIO& io = ImGui::GetIO();
    const float m = S(6.f);
    // The whole label is centred on the bar, the nick and the ping as one unit, so the plate is
    // symmetric about the anchor. The known cost is accepted: the nick shifts a few pixels when
    // the ping gains or loses a digit; do not change it back to nick-only centring. MTA's
    // nametags do the same, drawing the whole string centred on the health bar's X.
    const float labelW = sz.x + pingSz.x;
    const float ext = std::max(labelW, barW) * 0.5f;
    const float loX = m + ext, hiX = io.DisplaySize.x - m - ext;
    const float ax = (loX <= hiX) ? std::clamp(p.x, loX, hiX) : p.x;
    const float ay = std::clamp(p.y, m + sz.y + gap + bubbleH, io.DisplaySize.y - m - barH - barGap);
    const ImVec2 textPos(ax - labelW * 0.5f, ay - sz.y - gap);
    const ImVec2 bp(ax - barW * 0.5f, ay - barGap);

    // The plate extents (the nick and bar union), kept for the voice-badge anchor below. No
    // backing box is drawn: readability rides the text outline and the health bar's own outline.
    const float padX = S(6.f) * s, padY = S(3.f) * s;
    const ImVec2 boxMin(std::min(textPos.x, bp.x) - padX, textPos.y - padY);
    const ImVec2 boxMax(std::max(textPos.x + sz.x + pingSz.x, bp.x + barW) + padX,
                        bp.y + barH + padY);

    TextOutlined(dl, font, px, textPos, textCol, outline, nickTxt);
    // The annotation hangs off the nick's right edge, but the pair is centred as one unit (the
    // anchor above), so this is a layout continuation, not an exemption from the centring.
    if (pingTxt[0]) {
        TextOutlined(dl, font, px, ImVec2(textPos.x + sz.x, textPos.y),
                     textCol, outline, pingTxt);
    }

    // The overhead chat bubble, the MTA and SAMP shape: the peer's last chat message as rich rows
    // (inline emotes, [shake] and [rainbow], emote effects) centred above the nick, its own hold and
    // fade multiplied into the plate's distance and occlusion alpha, with a pop-in slide and scale on
    // arrival and a soft lift on the fade-out. Outlined text only, no backing box, like the plate.
    // The rows were wrapped above, before the clamp, which reserved their height; capped, so a
    // max-length line cannot tower over the scene.
    if (nRows > 0) {
        // The age is the snapshot's, read at the game tick, so the pop-in and the lift ease in tick-rate steps
        // between ticks; the plate's own fade already moves that way, and the effects run on the frame clock.
        constexpr float kAppearSec = 0.22f;
        const float popT      = std::clamp(p.bubbleAgeSec / kAppearSec, 0.f, 1.f);
        const float fadeIn    = EaseOutCubic(popT);
        const float fadeOut   = std::clamp(p.bubbleAlpha, 0.f, 1.f);
        const float popScale  = (0.82f + 0.18f * EaseOutBack(popT)) * (0.94f + 0.06f * fadeOut);
        const float enterDrop = S(10.f) * s * (1.f - fadeIn);
        const float exitLift  = S(6.f) * s * (1.f - fadeOut);

        // The probe's event: this frame has the armed line's bubble past its pop-in with the atlas settled, so
        // its emotes are known to be emotes (a shortcode is one only once the atlas is up). Unarmed, which is
        // every shipping frame, this is one atomic load.
        if (popT >= 1.f && p.slot >= 0 && p.slot < static_cast<int>(g_bubbleCache.size()) &&
            ui::chat_emotes::Status() != ui::chat_emotes::LoadStatus::Loading)
            PublishBubbleProbe(p.slot);

        const float ba = a * fadeOut * fadeIn;
        if (ba > 0.01f) {
            const ImU32 bCol = IM_COL32(255, 255, 255, static_cast<int>(ba * 235.f));
            const ImU32 bOut = IM_COL32(0, 0, 0, static_cast<int>(ba * 205.f));
            const float scaleMul   = s * popScale;
            const float scaledRowH = baseRowH * scaleMul;
            const float outlinePx  = std::max(1.f, S(1.f) * s);
            const float shakeAmp   = S(1.3f) * scaleMul;
            const double nowSec    = ImGui::GetTime();
            // One animation budget for every bubble of the frame (ui/chat_emotes), apart from the chat
            // feed's, so a [shake] bubble on every peer costs a bounded number of draws per frame and
            // never stills the feed's effects.
            ui::chat_emotes::AnimBudget& anim =
                ui::chat_emotes::FrameAnimBudget(ui::chat_emotes::Surface::Bubbles);

            const float bottomY = textPos.y - S(4.f) * s + enterDrop - exitLift;
            float y = bottomY - scaledRowH * static_cast<float>(nRows);
            int animCharIdx = 0;

            for (int r = 0; r < nRows; ++r) {
                const auto& row = (*bubbleRows)[static_cast<size_t>(r)];
                const float rowW = row.widthPx * scaleMul;
                ui::chat_emotes::DrawRichRow(
                    dl, row, font, baseBpx, baseRowH, baseBpx, baseEmoteAdv,
                    ImVec2(ax - rowW * 0.5f, y), bCol, bCol, bOut, outlinePx,
                    ba, nowSec, shakeAmp, anim, animCharIdx, scaleMul);
                y += scaledRowH;
            }
        }
    }

    // The health bar. While occluded the fill stays red, a darker and more transparent red than
    // the normal fill; `a` already carries the occlusion halving, so the lower constant stacks on
    // it. The nick takes the grey treatment; the hurt flash wins.
    const float frac = std::clamp(p.healthPct / 100.f, 0.f, 1.f);
    dl->AddRectFilled(bp, ImVec2(bp.x + barW, bp.y + barH), IM_COL32(0, 0, 0, static_cast<int>(a * 160.f)));
    const ImU32 fillCol = p.flash    ? red
                        : p.occluded ? IM_COL32(120, 18, 18, static_cast<int>(a * 220.f))
                                     : IM_COL32(190, 30, 30, static_cast<int>(a * 235.f));
    dl->AddRectFilled(bp, ImVec2(bp.x + barW * frac, bp.y + barH), fillCol);
    dl->AddRect(bp, ImVec2(bp.x + barW, bp.y + barH), IM_COL32(0, 0, 0, static_cast<int>(a * 200.f)));

    // The voice badge: right of the plate extents, scaled and faded with it.
    if (p.voiceIcon != 0) {
        const float ih = S(13.f) * s;
        ui::voice_icons::Draw(dl, ImVec2(boxMax.x + S(4.f) * s + ih * 0.5f,
                                         (boxMin.y + boxMax.y) * 0.5f),
                              ih, static_cast<coop::voice_chat::VoiceIcon>(p.voiceIcon), a);
    }
}

void DrawNameplates() {
    coop::nameplate::Snapshot ns;
    coop::nameplate::GetSnapshot(ns);
    if (ns.count <= 0) return;
    // The background draw list: over the game scene but under every ImGui window, since nameplates
    // are the lowest-priority layer and the scoreboard, the voice panel and the browser must never
    // be overdrawn by a plate. It renders in the same draw data as everything else, so the
    // screenshot grab captures it; it never hit-tests input.
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < ns.count; ++i) {
        const auto& p = ns.plates[i];
        if (!p.onScreen || p.alpha <= 0.02f) continue;
        DrawNameplate(dl, p);
    }
}

// The dev object-overlay labels: a small anchor dot at each projected object and up to three
// stacked text lines (names, net identity, physics layers; empty lines skipped). Line 1 is
// tinted by tracking kind, so the problem class jumps out: cyan is a wire mirror, green a
// tracked local, orange an untracked local-only object, the kind that cannot mirror-sync.
void DrawObjectOverlay() {
    namespace OO = coop::dev::object_overlay;
    if (!OO::IsEnabled()) return;
    OO::Snapshot os;
    OO::GetSnapshot(os);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();  // under windows, like the nameplates
    ImFont* font = ImGui::GetFont();
    const ImGuiIO& io = ImGui::GetIO();

    // The always-on status line, top right: proves the overlay is live and shows the in-range
    // tracked and untracked counts even when no label is on screen.
    if (os.status[0]) {
        const float statusPx = S(13.f);
        const ImVec2 sz = font->CalcTextSizeA(statusPx, FLT_MAX, 0.f, os.status);
        TextOutlined(dl, font, statusPx,
                     ImVec2(io.DisplaySize.x - sz.x - S(10.f), S(8.f)),
                     IM_COL32(255, 235, 130, 235), IM_COL32(0, 0, 0, 200), os.status);
    }

    for (int i = 0; i < os.count; ++i) {
        const auto& L = os.labels[i];
        if (L.alpha <= 0.02f) continue;
        // Cull labels projected outside the viewport; a small margin keeps a label attached to an
        // object sliding off the edge from popping.
        const float cm = S(60.f);
        if (L.x < -cm || L.y < -cm ||
            L.x > io.DisplaySize.x + cm || L.y > io.DisplaySize.y + cm) continue;

        // The same billboard shape as the nameplates: base size up close, about 1/distance shrink
        // to a legible floor.
        const float s = (L.dist <= 600.f) ? 1.f : std::max(600.f / L.dist, 0.45f);
        const float a = std::clamp(L.alpha, 0.f, 1.f);

        ImU32 kindCol;
        switch (L.kind) {
            case 0:  kindCol = IM_COL32(110, 205, 255, static_cast<int>(a * 245.f)); break;
            case 1:  kindCol = IM_COL32(150, 255, 150, static_cast<int>(a * 245.f)); break;
            default: kindCol = IM_COL32(255, 170, 64,  static_cast<int>(a * 255.f)); break;
        }
        const ImU32 grey    = IM_COL32(225, 225, 225, static_cast<int>(a * 225.f));
        const ImU32 outline = IM_COL32(0, 0, 0, static_cast<int>(a * 210.f));

        dl->AddCircleFilled(ImVec2(L.x, L.y), S(2.5f) * s, kindCol);

        const float px1 = S(13.f) * s, px2 = S(11.f) * s;
        float tx = L.x + S(7.f) * s;
        float ty = L.y - S(6.f) * s;
        if (L.line1[0]) { TextOutlined(dl, font, px1, ImVec2(tx, ty), kindCol, outline, L.line1); ty += px1 + S(1.f); }
        if (L.line2[0]) { TextOutlined(dl, font, px2, ImVec2(tx, ty), grey, outline, L.line2);   ty += px2 + S(1.f); }
        if (L.line3[0]) { TextOutlined(dl, font, px2, ImVec2(tx, ty), grey, outline, L.line3);   ty += px2 + S(1.f); }
        if (L.line4[0]) {
            // The health or process ramp: green when full, through yellow, red when empty; grey
            // when no maximum is known, since a bare pool has no meaningful fraction.
            ImU32 hcol = grey;
            if (L.healthFrac >= 0.f) {
                const float f = L.healthFrac;
                const int rr = static_cast<int>(255.f * std::min(1.f, 2.f - 2.f * f));
                const int gg = static_cast<int>(255.f * std::min(1.f, 2.f * f));
                hcol = IM_COL32(rr, gg, 40, static_cast<int>(a * 245.f));
            }
            TextOutlined(dl, font, px2, ImVec2(tx, ty), hcol, outline, L.line4);
        }
    }
}

}  // namespace

bool IsActive() {
    // The live-lines check covers only live lines; the reveal check is the other half: while the
    // chat history is on screen, including the fade-out after a close, the frame must keep being
    // built even if every live line expired, or the fade draws zero frames and the block vanishes
    // instead of dimming.
    return coop::nameplate::HasAny() || coop::chat_feed::HasAny() ||
           coop::chat_feed::RevealActive() ||
           coop::dev::object_overlay::IsEnabled() ||
           coop::dev::ragdoll_bone_overlay::IsEnabled() ||
           coop::content_policy::offer::MoreOffered() || coop::content_policy::transfer_hud::Active() ||
           coop::voice_chat::Enabled() ||  // the local mic indicator works before a join too
           coop::vidcam_hint::Current() != ue_wrap::video_camera::View::None;
}

// The video camera's hint, centred low on the screen while its overlay shows: how the overlay goes away, which the
// game never says (coop/player/vidcam_hint.h).
void DrawVidcamHint() {
    namespace VC = ue_wrap::video_camera;
    const VC::View v = coop::vidcam_hint::Current();
    if (v == VC::View::None) return;
    const char* lines[2] = {nullptr, nullptr};
    if (v == VC::View::Recording) {
        lines[0] = l10n::T("Recording: the camera keeps recording when dropped.");
        lines[1] = l10n::T("To stop, look at the camera and press Alt+E. A click or E alone only pauses it.");
    } else {
        lines[0] = l10n::T("Drop the camera or put it away to close this view.");
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const ImGuiIO& io = ImGui::GetIO();
    const float px = S(15.f);
    float y = io.DisplaySize.y * 0.80f;
    for (const char* line : lines) {
        if (!line) continue;
        const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0.f, line);
        TextOutlined(dl, font, px, ImVec2((io.DisplaySize.x - sz.x) * 0.5f, y), IM_COL32(255, 255, 255, 235),
                     IM_COL32(0, 0, 0, 210), line);
        y += px + S(4.f);
    }
}

// The custom-content line: a kind the host offered after this session's answer. Passive, never a second window; it
// names the way back (coop/content_policy/offer.h).
// And, while any kind has Wants in flight, the one transfer line (coop/content_policy/transfer_hud.h).
void DrawContentLines() {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const ImGuiIO& io = ImGui::GetIO();
    const float px = S(15.f);
    float y = io.DisplaySize.y * 0.12f;
    char transfer[256];
    const char* lines[2] = {nullptr, nullptr};
    if (coop::content_policy::offer::MoreOffered())
        lines[0] = l10n::T("More custom content is offered -- F1 > Custom content > From servers");
    if (coop::content_policy::transfer_hud::Line(transfer, sizeof(transfer)) > 0) lines[1] = transfer;
    for (const char* line : lines) {
        if (!line) continue;
        const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0.f, line);
        TextOutlined(dl, font, px, ImVec2((io.DisplaySize.x - sz.x) * 0.5f, y), IM_COL32(255, 255, 255, 235),
                     IM_COL32(0, 0, 0, 210), line);
        y += px + S(4.f);
    }
}

// The local voice indicator: a compact bottom-left icon (talking, whispering, muted,
// disconnected; push-to-talk idle shows nothing). Reads the published snapshot, since this
// runs on the render thread and the live chain walks game-thread state.
void DrawLocalVoiceIcon() {
    coop::voice_chat::UiSnapshot vs;
    coop::voice_chat::GetUiSnapshot(vs);
    if (!vs.enabled || !vs.started) return;
    const auto icon = static_cast<coop::voice_chat::VoiceIcon>(vs.localIcon);
    if (icon == coop::voice_chat::VoiceIcon::None) return;
    // Hide the disconnected badge when solo: a lone host or client has not failed at anything,
    // there is nobody to talk to yet, and the no-signal glyph was noise that vanished the instant
    // a peer joined. With a peer present the icon means a real transport-down state.
    if (icon == coop::voice_chat::VoiceIcon::Disconnected && !coop::nameplate::HasAny()) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();  // under windows, like the nameplates
    // Offset right of the left edge so it clears the game's native bottom-left vitals column (the
    // food and stamina icons and their numbers); a compact badge near the bottom edge.
    ui::voice_icons::Draw(dl, ImVec2(S(170.f), io.DisplaySize.y - S(36.f)), S(28.f), icon, 0.9f);
}

// The radio list: down the left edge, a sounding speaker and the name of each other player heard over the radio right
// now, in slot order. Reads the voice and roster snapshots, as this runs on the render thread.
void DrawRadioList() {
    coop::voice_chat::UiSnapshot vs;
    coop::voice_chat::GetUiSnapshot(vs);
    if (!vs.enabled || !vs.started) return;
    bool any = false;
    for (uint8_t on : vs.onRadio) any = any || on;
    if (!any) return;
    coop::roster::Snapshot rs;
    coop::roster::GetSnapshot(rs);
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float px = S(17.f), icon = S(22.f), row = S(28.f);
    float y = io.DisplaySize.y * 0.38f;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (!vs.onRadio[slot]) continue;
        const char* nick = nullptr;
        for (int i = 0; i < rs.count; ++i)
            if (rs.rows[i].slot == slot) nick = rs.rows[i].nick;
        char fallback[32];
        if (!nick || !nick[0]) {
            std::snprintf(fallback, sizeof(fallback), "%s %d", l10n::T("Player"), slot + 1);
            nick = fallback;
        }
        ui::voice_icons::Draw(dl, ImVec2(S(26.f), y + row * 0.5f), icon, coop::voice_chat::VoiceIcon::Radio, 0.95f);
        TextOutlined(dl, font, px, ImVec2(S(44.f), y + (row - px) * 0.5f), IM_COL32(255, 236, 200, 240),
                     IM_COL32(0, 0, 0, 210), nick);
        y += row;
    }
}

// The dev ragdoll skeleton overlay: bone-to-parent lines and joint dots for every active
// ragdoll body. Orange is the local player's own native ragdoll; cyan a remote peer's mirror
// body.
void DrawRagdollBones() {
    namespace RB = coop::dev::ragdoll_bone_overlay;
    if (!RB::IsEnabled()) return;
    RB::Snapshot rs;
    RB::GetSnapshot(rs);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const ImGuiIO& io = ImGui::GetIO();

    if (rs.status[0]) {
        const float statusPx = S(13.f);
        const ImVec2 sz = font->CalcTextSizeA(statusPx, FLT_MAX, 0.f, rs.status);
        TextOutlined(dl, font, statusPx,
                     ImVec2(io.DisplaySize.x - sz.x - S(10.f), S(26.f)),
                     IM_COL32(255, 190, 120, 235), IM_COL32(0, 0, 0, 200), rs.status);
    }

    for (int i = 0; i < rs.count; ++i) {
        const auto& L = rs.lines[i];
        // Cull segments fully outside the viewport; the margin keeps partially visible limbs.
        const float m = S(80.f);
        if ((L.x1 < -m && L.x2 < -m) || (L.y1 < -m && L.y2 < -m) ||
            (L.x1 > io.DisplaySize.x + m && L.x2 > io.DisplaySize.x + m) ||
            (L.y1 > io.DisplaySize.y + m && L.y2 > io.DisplaySize.y + m)) continue;
        const ImU32 col = (L.kind == 0) ? IM_COL32(255, 170, 64, 235)    // local native ragdoll
                                        : IM_COL32(110, 205, 255, 235);  // a fallen peer's body
        dl->AddLine(ImVec2(L.x1, L.y1), ImVec2(L.x2, L.y2), col, S(1.6f));
        dl->AddCircleFilled(ImVec2(L.x1, L.y1), S(2.2f), col);
        dl->AddCircleFilled(ImVec2(L.x2, L.y2), S(2.2f), col);
    }
}

void Render() {
    DrawObjectOverlay();   // first: debug labels sit UNDER the player nameplates
    DrawRagdollBones();    // skeleton lines under the nameplates too
    DrawNameplates();
    ui::chat_view::Draw();  // the feed + the T-activated history reveal (ui/chat_view.h)
    DrawLocalVoiceIcon();
    DrawRadioList();
    DrawVidcamHint();
    DrawContentLines();
}

void ArmBubbleProbe(int slot, std::string_view line) {
    if (slot < 0 || slot >= static_cast<int>(g_bubbleProbe.size())) return;
    const size_t i = static_cast<size_t>(slot);
    g_bubbleArmed[i].store(0, std::memory_order_relaxed);  // nothing publishes while the word is cleared
    g_bubbleProbe[i].store(0, std::memory_order_relaxed);
    g_bubbleArmed[i].store(LineKey(line), std::memory_order_relaxed);
}

void DisarmBubbleProbes() {
    for (size_t i = 0; i < g_bubbleProbe.size(); ++i) {
        g_bubbleArmed[i].store(0, std::memory_order_relaxed);
        g_bubbleProbe[i].store(0, std::memory_order_relaxed);
    }
}

BubbleProbe ReadBubbleProbe(int slot) {
    BubbleProbe out;
    if (slot < 0 || slot >= static_cast<int>(g_bubbleProbe.size())) return out;
    const uint32_t w = g_bubbleProbe[static_cast<size_t>(slot)].load(std::memory_order_relaxed);
    out.seen = (w & 0x80000000u) != 0;
    out.emotes = w & 0xFFu;
    out.effectEmotes = (w >> 8) & 0xFFu;
    out.animatedRuns = (w >> 16) & 0xFFu;
    out.rows = (w >> 24) & 0xFu;
    return out;
}

}  // namespace ui::hud
