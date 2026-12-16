// ui/ping_view.cpp -- see ui/ping_view.h.

#include "ui/ping_view.h"

#include "coop/comms/ping.h"
#include "coop/dev/perf_probe.h"
#include "coop/player/nick_color.h"
#include "ui/fonts.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

namespace ui::ping_view {
namespace {

using ui::scale::S;  // 1080p-authored px -> live-resolution px

constexpr int   kRipples    = 3;
constexpr float kRippleGap  = 0.55f;  // s between two ripples' starts
constexpr float kRippleLife = 1.6f;   // s a ripple takes to spread and fade
constexpr float kRingMaxPx  = 46.f;   // a ripple's last radius at full size (1080p px)
constexpr float kEdgePx     = 48.f;   // the arrow's inset from the screen's edge

ImU32 Colour(uint32_t rgb, float alpha) {
    const int a = static_cast<int>(std::clamp(alpha, 0.f, 1.f) * 255.f);
    if (!coop::nick_color::IsCustom(rgb)) return IM_COL32(255, 255, 255, a);
    return IM_COL32(coop::nick_color::R(rgb), coop::nick_color::G(rgb), coop::nick_color::B(rgb), a);
}

// The whole ping's fade: full until its last half second.
float LifeAlpha(float age) { return std::clamp((coop::ping::kLifeSec - age) / 0.5f, 0.f, 1.f); }

void Label(ImDrawList* dl, ImVec2 at, ImU32 col, float alpha, float distM) {
    char text[24];
    std::snprintf(text, sizeof(text), "%.0f m", distM);
    ImFont* font = ui::fonts::FontFor(ui::fonts::Role::Nameplate);
    const float size = ui::fonts::PxFor(ui::fonts::Role::Nameplate) * 0.85f;
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    const ImVec2 pos(at.x - ts.x * 0.5f, at.y);
    const float o = std::max(1.f, S(1.f));
    const ImU32 outline = IM_COL32(0, 0, 0, static_cast<int>(alpha * 200.f));
    dl->AddText(font, size, ImVec2(pos.x - o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x + o, pos.y), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y - o), outline, text);
    dl->AddText(font, size, ImVec2(pos.x, pos.y + o), outline, text);
    dl->AddText(font, size, pos, col, text);
}

// Three ripples spreading out from the point, each thinning and fading as it grows, and a dot at the centre.
void Ring(ImDrawList* dl, const coop::ping::Mark& m) {
    const ImVec2 c(m.x, m.y);
    const float life = LifeAlpha(m.ageSec);
    const float maxR = S(kRingMaxPx) * m.scale;
    for (int i = 0; i < kRipples; ++i) {
        const float t = (m.ageSec - i * kRippleGap) / kRippleLife;
        if (t < 0.f || t > 1.f) continue;
        const float ease = 1.f - (1.f - t) * (1.f - t);  // fast out, slow at the end, as water spreads
        const float r = std::max(S(3.f), maxR * ease);
        const float a = (1.f - t) * life;
        dl->AddCircle(c, r, IM_COL32(0, 0, 0, static_cast<int>(a * 140.f)), 48, S(4.f) * m.scale * (1.f - t) + S(1.5f));
        dl->AddCircle(c, r, Colour(m.colorRGB, a), 48, S(2.5f) * m.scale * (1.f - t) + S(1.f));
    }
    const float dot = std::max(S(2.5f), S(5.f) * m.scale);
    dl->AddCircleFilled(c, dot + S(1.f), IM_COL32(0, 0, 0, static_cast<int>(life * 160.f)), 16);
    dl->AddCircleFilled(c, dot, Colour(m.colorRGB, life), 16);
    Label(dl, ImVec2(c.x, c.y + dot + S(6.f)), Colour(m.colorRGB, life), life, m.distM);
}

// An arrow on the screen's edge, pointing the way to a ping off screen or behind the camera.
void Arrow(ImDrawList* dl, const coop::ping::Mark& m, ImVec2 screen) {
    const ImVec2 mid(screen.x * 0.5f, screen.y * 0.5f);
    float dx = m.dirX, dy = m.dirY;
    if (dx == 0.f && dy == 0.f) dy = 1.f;
    // From the centre along the direction to the inset rectangle's border.
    const float hx = mid.x - S(kEdgePx), hy = mid.y - S(kEdgePx);
    const float k = std::min(dx != 0.f ? hx / std::fabs(dx) : FLT_MAX, dy != 0.f ? hy / std::fabs(dy) : FLT_MAX);
    const ImVec2 tip(mid.x + dx * k, mid.y + dy * k);
    const float life = LifeAlpha(m.ageSec);
    const float pulse = 0.75f + 0.25f * std::sin(m.ageSec * 8.f);
    const float len = S(18.f), half = S(10.f);
    const ImVec2 back(tip.x - dx * len, tip.y - dy * len);
    const ImVec2 a(back.x - dy * half, back.y + dx * half), b(back.x + dy * half, back.y - dx * half);
    dl->AddTriangleFilled(tip, a, b, Colour(m.colorRGB, life * pulse));
    dl->AddTriangle(tip, a, b, IM_COL32(0, 0, 0, static_cast<int>(life * 180.f)), S(1.5f));
    Label(dl, ImVec2(back.x - dx * S(14.f), back.y - dy * S(14.f) - S(8.f)), Colour(m.colorRGB, life), life, m.distM);
}

}  // namespace

void Draw() {
    coop::dev::perf_probe::Scope perf(coop::dev::perf_probe::Bucket::PingDraw);
    coop::ping::Snapshot snap;
    coop::ping::GetSnapshot(snap);
    if (snap.count <= 0) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    for (int i = 0; i < snap.count; ++i) {
        const coop::ping::Mark& m = snap.marks[i];
        const bool onScreen = m.inFront && m.x >= 0.f && m.y >= 0.f && m.x <= screen.x && m.y <= screen.y;
        if (onScreen) Ring(dl, m);
        else Arrow(dl, m, screen);
    }
}

}  // namespace ui::ping_view
