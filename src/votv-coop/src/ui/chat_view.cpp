// ui/chat_view.cpp -- see ui/chat_view.h.

#include "ui/chat_view.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_rich.h"
#include "ui/chat_emotes.h"
#include "ui/chat_input.h"
#include "ui/fonts.h"
#include "ui/scale.h"

#include "ue_wrap/core/log.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_view {
namespace {

using ui::scale::S;

constexpr float kBottomFrac = 0.5f;
constexpr float kAlphaFloor = 1.f / 255.f;

using Clock = std::chrono::steady_clock;

float   g_revealValue = 0.f;
float   g_revealFrom  = 0.f;
float   g_revealTo    = 0.f;
int64_t g_revealStart = 0;
bool    g_openLogged  = false;
int64_t g_openedAtMs  = 0;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               Clock::now().time_since_epoch()).count();
}

float Ramp(float target) {
    const int64_t now = NowMs();
    if (target != g_revealTo) {
        g_revealFrom  = g_revealValue;
        g_revealTo    = target;
        g_revealStart = now;
    }
    const int64_t elapsed = now - g_revealStart;
    if (elapsed >= static_cast<int64_t>(coop::chat_feed::kRevealMs)) {
        g_revealValue = g_revealTo;
    } else {
        const float t = static_cast<float>(elapsed) /
                        static_cast<float>(coop::chat_feed::kRevealMs);
        g_revealValue = g_revealFrom + (g_revealTo - g_revealFrom) * t;
    }
    return std::clamp(g_revealValue, 0.f, 1.f);
}

bool     g_pinned = false;
uint64_t g_anchorKey = 0;
int      g_anchorSub = 0;
bool     g_frozenPublished = false;

void SetPinned(bool pinned) {
    g_pinned = pinned;
    if (pinned != g_frozenPublished) {
        UE_LOGI("chat_view: %s", pinned ? "PINNED (paged back; retention frozen)"
                                        : "FOLLOW (retention live)");
        coop::chat_feed::SetRetentionFrozen(pinned);
        g_frozenPublished = pinned;
    }
}

constexpr int kEntryRowCap = 16;

struct VisualPiece {
    bool isEmote = false;
    bool isNick  = false;
    bool shake   = false;
    bool rainbow = false;
    coop::chat_rich::EmoteEffect emoteEffect = coop::chat_rich::EmoteEffect::None;
    std::string text;
};

struct VisualRow {
    int line = 0;
    int sub  = 0;
    std::vector<VisualPiece> pieces;
};

std::vector<VisualRow> g_rows;
uint32_t g_rowsGen      = 0xFFFFFFFFu;
float    g_rowsWrapW    = -1.f;
float    g_rowsPx       = -1.f;
void*    g_rowsFont     = nullptr;
bool     g_rowsHistory  = false;
uint32_t g_rowsEmoteRev = 0xFFFFFFFFu;
bool     g_rowsValid    = false;

bool HasEmoteCb(std::string_view name, void*) {
    return ui::chat_emotes::HasEmote(name);
}

const char* NextUtf8(const char* p, const char* end) {
    if (p >= end) return end;
    const unsigned char c = static_cast<unsigned char>(*p);
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    const char* n = p + len;
    return (n <= end) ? n : end;
}

void DrawTextOutlined(ImDrawList* dl, ImFont* font, float px, ImVec2 pos,
                      ImU32 col, ImU32 outline, const char* b, const char* e) {
    const float o = std::max(1.f, S(1.f));
    dl->AddText(font, px, ImVec2(pos.x - o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x + o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y - o), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y + o), outline, b, e);
    dl->AddText(font, px, pos, col, b, e);
}

void BuildWrappedEntry(int lineIdx,
                       const coop::chat_feed::Line& l,
                       ImFont* font,
                       float px,
                       float wrapW,
                       std::vector<VisualRow>& outRows) {
    const size_t textLen = std::strlen(l.text);
    const bool span = l.nickLen > 0 && static_cast<size_t>(l.nickBegin) + l.nickLen <= textLen;
    const auto segs = coop::chat_rich::Parse(
        std::string_view(l.text, textLen),
        span ? static_cast<size_t>(l.nickBegin) : 0,
        span ? static_cast<size_t>(l.nickLen) : 0,
        &HasEmoteCb, nullptr);

    const float scale = px / font->LegacySize;
    const float emoteStep = px + S(2.f);

    VisualRow cur;
    cur.line = lineIdx;
    cur.sub = 0;
    float curX = 0.f;

    auto flushRow = [&]() {
        if (static_cast<int>(outRows.size()) >= kEntryRowCap) return false;
        outRows.push_back(std::move(cur));
        cur = VisualRow{lineIdx, static_cast<int>(outRows.size()), {}};
        curX = 0.f;
        return static_cast<int>(outRows.size()) < kEntryRowCap;
    };

    for (const auto& seg : segs) {
        if (static_cast<int>(outRows.size()) >= kEntryRowCap) break;

        if (seg.kind == coop::chat_rich::Segment::Kind::Emote) {
            if (curX > 0.f && curX + emoteStep > wrapW) {
                if (!flushRow()) break;
            }
            VisualPiece vp;
            vp.isEmote = true;
            vp.emoteEffect = seg.emoteEffect;
            vp.text = seg.text;
            cur.pieces.push_back(std::move(vp));
            curX += emoteStep;
            continue;
        }

        const char* p = seg.text.data();
        const char* end = p + seg.text.size();
        while (p < end) {
            if (static_cast<int>(outRows.size()) >= kEntryRowCap) break;
            const float avail = std::max(1.f, wrapW - curX);
            const char* rowEnd = font->CalcWordWrapPositionA(scale, p, end, avail);
            if (rowEnd == p) {
                if (curX > 0.f) {
                    if (!flushRow()) break;
                    continue;
                }
                rowEnd = NextUtf8(p, end);
            }
            VisualPiece vp;
            vp.isEmote = false;
            vp.isNick  = seg.isNick;
            vp.shake   = seg.shake;
            vp.rainbow = seg.rainbow;
            vp.text.assign(p, static_cast<size_t>(rowEnd - p));
            curX += font->CalcTextSizeA(px, FLT_MAX, 0.f, p, rowEnd).x;
            cur.pieces.push_back(std::move(vp));
            p = rowEnd;
            if (p < end) {
                if (!flushRow()) break;
                while (p < end && *p == ' ') ++p;
            }
        }
    }

    if (!cur.pieces.empty() && static_cast<int>(outRows.size()) < kEntryRowCap) {
        outRows.push_back(std::move(cur));
    }
}

}  // namespace

void Draw() {
    static coop::chat_feed::Snapshot s;
    static uint32_t gen = 0;
    coop::chat_feed::GetSnapshotIfNewer(s, gen);

    const bool open = ui::chat_input::IsOpen();
    if (open || s.count > 0) ui::chat_emotes::EnsureLoaded();

    const float reveal = Ramp(open ? 1.f : 0.f);
    if (!open) {
        SetPinned(false);
        if (g_openLogged) {
            UE_LOGI("chat_view: reveal closed -- held %lld ms",
                    static_cast<long long>(NowMs() - g_openedAtMs));
        }
        g_openLogged = false;
    }
    if (open && reveal >= 1.f && !g_openLogged) {
        g_openLogged = true;
        g_openedAtMs = NowMs();
        UE_LOGI("chat_view: reveal open -- history=%d live=%d",
                s.count - s.liveCount, s.liveCount);
    }
    if (s.count <= 0) return;

    const ImGuiIO& io = ImGui::GetIO();
    const float pad = S(14.f);
    const float anchorBottomY = io.DisplaySize.y * kBottomFrac;

    ImFont* font = ui::fonts::FontFor(ui::fonts::Role::Chat);
    if (!font) font = ImGui::GetFont();
    if (!font) return;
    const float px = ui::fonts::PxFor(ui::fonts::Role::Chat);
    const float wrapW = std::min(io.DisplaySize.x * 0.42f, S(640.f));
    const float rowH = px + S(2.f);

    constexpr float kRevealHeightFrac = 2.f / 3.f;
    const float budget = (anchorBottomY - pad) * kRevealHeightFrac;
    const float topLimit = anchorBottomY - budget;
    const int maxRows = std::max(1, static_cast<int>(budget / rowH));

    auto drawnAlpha = [&](int i) {
        return std::clamp(std::max(s.lines[i].alpha, reveal), 0.f, 1.f);
    };

    const bool showHistory = reveal > 0.f;
    const int  firstLive   = s.count - s.liveCount;
    const uint32_t emoteRev = ui::chat_emotes::Revision();

    if (!g_rowsValid || g_rowsGen != s.gen || g_rowsWrapW != wrapW ||
        g_rowsPx != px || g_rowsFont != font || g_rowsHistory != showHistory ||
        g_rowsEmoteRev != emoteRev) {
        g_rows.clear();
        std::vector<std::vector<VisualRow>> blocks;
        std::vector<VisualRow> tmp;
        for (int i = s.count - 1; i >= 0; --i) {
            if (i < firstLive && !showHistory) continue;
            tmp.clear();
            BuildWrappedEntry(i, s.lines[i], font, px, wrapW, tmp);
            if (!tmp.empty()) blocks.push_back(std::move(tmp));
        }
        for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) {
            for (auto& r : *it) g_rows.push_back(std::move(r));
        }
        g_rowsGen      = s.gen;
        g_rowsWrapW    = wrapW;
        g_rowsPx       = px;
        g_rowsFont     = font;
        g_rowsHistory  = showHistory;
        g_rowsEmoteRev = emoteRev;
        g_rowsValid    = true;
    }

    const int nRows = static_cast<int>(g_rows.size());
    if (nRows <= 0) return;

    int bottom = nRows - 1;
    if (g_pinned) {
        int found = -1;
        for (int i = 0; i < nRows; ++i) {
            if (s.lines[g_rows[static_cast<size_t>(i)].line].key == g_anchorKey &&
                g_rows[static_cast<size_t>(i)].sub == g_anchorSub) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            for (int i = 0; i < nRows; ++i) {
                if (s.lines[g_rows[static_cast<size_t>(i)].line].key >= g_anchorKey) {
                    found = i;
                    break;
                }
            }
        }
        bottom = (found >= 0) ? found : nRows - 1;
    }

    bool wantPin = g_pinned;
    if (open) {
        const int page = std::max(1, maxRows - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) {
            bottom -= page;
            wantPin = true;
        }
        if (g_pinned && ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) {
            bottom += page;
        }
    }
    const int floorBottom = std::min(nRows - 1, maxRows - 1);
    if (bottom < floorBottom) bottom = floorBottom;
    if (bottom >= nRows - 1) {
        bottom = nRows - 1;
        wantPin = false;
    }
    SetPinned(wantPin);
    if (g_pinned) {
        g_anchorKey = s.lines[g_rows[static_cast<size_t>(bottom)].line].key;
        g_anchorSub = g_rows[static_cast<size_t>(bottom)].sub;
    }

    const int top = std::max(0, bottom - maxRows);
    const int shown = bottom - top + 1;
    const double nowSec = ImGui::GetTime();
    const float t = static_cast<float>(nowSec);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2(0.f, topLimit), ImVec2(io.DisplaySize.x, anchorBottomY + rowH), true);
    float y = anchorBottomY - rowH * static_cast<float>(shown);

    for (int r = top; r <= bottom; ++r) {
        const VisualRow& vr = g_rows[static_cast<size_t>(r)];
        const auto& l = s.lines[vr.line];
        const float a = drawnAlpha(vr.line);
        if (a < kAlphaFloor) { y += rowH; continue; }

        const int alpha255 = static_cast<int>(a * 245.f);
        const ImU32 outline = IM_COL32(0, 0, 0, static_cast<int>(a * 200.f));
        const ImU32 body = l.action
            ? IM_COL32(255, 214,  80, alpha255)
            : IM_COL32(236, 236, 236, alpha255);
        ImU32 nickCol = body;
        if (l.nickLen > 0) {
            nickCol = IM_COL32((l.nickArgb >> 16) & 0xFFu, (l.nickArgb >> 8) & 0xFFu,
                               l.nickArgb & 0xFFu, static_cast<int>(a * 255.f));
        }

        float x = pad;
        int animCharIdx = 0;

        for (const auto& pc : vr.pieces) {
            if (pc.isEmote) {
                ui::chat_emotes::DrawFrame df;
                if (ui::chat_emotes::ResolveFrame(pc.text, nowSec, df)) {
                    ui::chat_emotes::Draw(dl, df, ImVec2(x + px * 0.5f, y + rowH * 0.5f),
                                          px, a, pc.emoteEffect, nowSec);
                }
                x += px + S(2.f);
                continue;
            }

            const ImU32 col = pc.isNick ? nickCol : body;
            const char* b = pc.text.data();
            const char* e = b + pc.text.size();

            if (!pc.shake && !pc.rainbow) {
                DrawTextOutlined(dl, font, px, ImVec2(x, y), col, outline, b, e);
                x += font->CalcTextSizeA(px, FLT_MAX, 0.f, b, e).x;
            } else {
                const char* gp = b;
                while (gp < e) {
                    const char* gn = NextUtf8(gp, e);
                    float dx = 0.f, dy = 0.f;
                    if (pc.shake) {
                        dx = std::sin(t * 32.f + static_cast<float>(animCharIdx) * 1.7f) * S(1.3f);
                        dy = std::cos(t * 39.f + static_cast<float>(animCharIdx) * 2.3f) * S(1.3f);
                    }
                    ImU32 gCol = col;
                    if (pc.rainbow) {
                        float rr = 1.f, gg = 1.f, bb = 1.f;
                        const float hue = std::fmod(
                            t * 0.65f + static_cast<float>(animCharIdx) * 0.08f, 1.0f);
                        ImGui::ColorConvertHSVtoRGB(hue < 0.f ? hue + 1.f : hue, 0.78f, 1.0f, rr, gg, bb);
                        gCol = IM_COL32(static_cast<int>(rr * 255.f),
                                        static_cast<int>(gg * 255.f),
                                        static_cast<int>(bb * 255.f), alpha255);
                    }
                    DrawTextOutlined(dl, font, px, ImVec2(x + dx, y + dy), gCol, outline, gp, gn);
                    x += font->CalcTextSizeA(px, FLT_MAX, 0.f, gp, gn).x;
                    gp = gn;
                    ++animCharIdx;
                }
            }
        }
        y += rowH;
    }
    dl->PopClipRect();
}

}  // namespace ui::chat_view