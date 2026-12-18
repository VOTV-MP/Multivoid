// ui/hud.cpp -- see ui/hud.h.

#include "ui/hud.h"

#include "coop/comms/chat_feed.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/dev/object_overlay.h"
#include "coop/dev/ragdoll_bone_overlay.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"   // the radio list's names
#include "coop/player/vidcam_hint.h"
#include "coop/voice/voice_chat.h"
#include "ui/chat_view.h"
#include "ui/scale.h"
#include "ui/voice_icons.h"

#include "imgui.h"
#include "l10n/l10n.h"

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <cstdio>

namespace ui::hud {
namespace {

using ui::scale::S;  // 1080p-authored px -> live-resolution px (ui/scale.h)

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

// The dev object-overlay labels: a small anchor dot at each projected object and up to three
// stacked text lines (names, net identity, physics layers; empty lines skipped). Line 1 is
// tinted by tracking kind, so the problem class jumps out: cyan is a wire mirror, green a
// tracked local, orange an untracked local-only object, the kind that cannot mirror-sync.
void DrawObjectOverlay() {
    namespace OO = coop::dev::object_overlay;
    if (!OO::IsEnabled()) return;
    OO::Snapshot os;
    OO::GetSnapshot(os);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();  // under every window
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
    return coop::chat_feed::HasAny() ||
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
    ImDrawList* dl = ImGui::GetBackgroundDrawList();  // under every window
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
    DrawObjectOverlay();   // first: debug labels sit UNDER the chat feed
    DrawRagdollBones();    // skeleton lines too
    ui::chat_view::Draw();  // the feed + the T-activated history reveal (ui/chat_view.h)
    DrawLocalVoiceIcon();
    DrawRadioList();
    DrawVidcamHint();
    DrawContentLines();
}

}  // namespace ui::hud
