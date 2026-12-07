// ui/chat_emotes.cpp -- see ui/chat_emotes.h.

#include "ui/chat_emotes.h"

#include "ue_wrap/chat/emoji_sheet.h"
#include "ue_wrap/core/log.h"
#include "ui/overlay_backend.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

namespace ui::chat_emotes {
namespace {

struct BuiltinEmote {
    std::string name;
    ImVec2      uv0;
    ImVec2      uv1;
};

void*                     g_atlasHandle = nullptr;
std::vector<BuiltinEmote> g_builtins;
uint32_t                  g_revision = 0;

char LowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c; }

bool EqNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (LowerAscii(a[i]) != LowerAscii(b[i])) return false;
    return true;
}

std::string LowerString(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = LowerAscii(c);
    return out;
}

int CategoryRank(std::string_view name) {
    static constexpr const char* kOrder[] = {
        // Faces
        "smile", "wink", "cool", "confused", "rolleyes", "shock",
        "sad", "cry", "angry", "gross", "idea", "star",
        // Hands, hearts, people
        "tup", "tdown", "hugL", "hugR", "heart", "bheart",
        "boy", "girl", "cat", "dog",
        // Food, objects, weather
        "coffee", "beer", "pizza", "gift", "money", "email",
        "pc", "note", "cloud",
        // Any currently-blank slots if painted in future VotV updates
        "alien", "ufo", "ghost", "skulls", "corpse",
    };
    const int n = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));
    for (int i = 0; i < n; ++i) {
        if (EqNoCase(name, kOrder[i])) return i;
    }
    return n;
}

void TryUploadBuiltinAtlas() {
    if (g_atlasHandle) return;
    ue_wrap::chat_emoji::RequestLoad();
    const auto snap = ue_wrap::chat_emoji::Snapshot();
    if (!snap || snap->bgra.empty() || snap->entries.empty()) return;

    void* handle = ui::overlay_backend::CreateTextureFromBgra(
        snap->bgra.data(), snap->width, snap->height);
    if (!handle) return;

    g_atlasHandle = handle;
    g_builtins.clear();
    g_builtins.reserve(snap->entries.size());
    for (const auto& e : snap->entries) {
        g_builtins.push_back(BuiltinEmote{e.name, ImVec2(e.u0, e.v0), ImVec2(e.u1, e.v1)});
    }
    std::sort(g_builtins.begin(), g_builtins.end(), [](const BuiltinEmote& a, const BuiltinEmote& b) {
        const int ra = CategoryRank(a.name);
        const int rb = CategoryRank(b.name);
        if (ra != rb) return ra < rb;
        return a.name < b.name;
    });
    ++g_revision;
    UE_LOGI("chat_emotes: uploaded %zu VotV emoji(s) to overlay texture", g_builtins.size());
}

bool HasEmoteCb(std::string_view name, void*) {
    return HasEmote(name);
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
                      ImU32 col, ImU32 outline, float o, const char* b, const char* e) {
    dl->AddText(font, px, ImVec2(pos.x - o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x + o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y - o), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y + o), outline, b, e);
    dl->AddText(font, px, pos, col, b, e);
}

}  // namespace

void EnsureLoaded() {
    TryUploadBuiltinAtlas();
}

uint32_t Revision() { return g_revision; }

bool HasEmote(std::string_view name) {
    if (!g_atlasHandle) return false;
    for (const auto& b : g_builtins)
        if (EqNoCase(b.name, name)) return true;
    return false;
}

bool ResolveFrame(std::string_view name, double /*timeSec*/, DrawFrame& out) {
    if (!g_atlasHandle) return false;
    for (const auto& b : g_builtins) {
        if (!EqNoCase(b.name, name)) continue;
        out.texHandle = g_atlasHandle;
        out.uv0 = b.uv0;
        out.uv1 = b.uv1;
        return true;
    }
    return false;
}

std::vector<EmoteInfo> All() {
    std::vector<EmoteInfo> out;
    if (!g_atlasHandle) return out;
    out.reserve(g_builtins.size());
    for (const auto& b : g_builtins) out.push_back(EmoteInfo{b.name, false, false});
    return out;
}

std::vector<EmoteInfo> Suggest(std::string_view prefix) {
    const std::string needle = LowerString(prefix);
    std::vector<EmoteInfo> pref;
    std::vector<EmoteInfo> sub;
    for (const EmoteInfo& info : All()) {
        const std::string low = LowerString(info.name);
        if (low.rfind(needle, 0) == 0) pref.push_back(info);
        else if (!needle.empty() && low.find(needle) != std::string::npos) sub.push_back(info);
    }
    pref.insert(pref.end(), sub.begin(), sub.end());
    return pref;
}

void Draw(ImDrawList* dl,
          const DrawFrame& frame,
          ImVec2 center,
          float sizePx,
          float alpha,
          coop::chat_rich::EmoteEffect effect,
          double timeSec) {
    if (!dl || !frame.texHandle || alpha <= 0.01f) return;
    const ImTextureRef ref = ui::overlay_backend::TextureRef(frame.texHandle);
    const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(std::clamp(alpha, 0.f, 1.f) * 255.f));

    float half = sizePx * 0.5f;
    ImVec2 c = center;

    if (effect == coop::chat_rich::EmoteEffect::Shake) {
        c.x += std::sin(static_cast<float>(timeSec) * 34.f + center.y) * (sizePx * 0.08f);
        c.y += std::cos(static_cast<float>(timeSec) * 41.f + center.x) * (sizePx * 0.08f);
    } else if (effect == coop::chat_rich::EmoteEffect::Pulse) {
        const float pulse = 1.0f + 0.16f * std::sin(static_cast<float>(timeSec) * 7.f);
        half *= pulse;
    }

    if (effect == coop::chat_rich::EmoteEffect::Spin) {
        const float ang = static_cast<float>(timeSec) * 4.5f;
        const float cs = std::cos(ang);
        const float sn = std::sin(ang);
        auto rot = [&](float dx, float dy) {
            return ImVec2(c.x + dx * cs - dy * sn, c.y + dx * sn + dy * cs);
        };
        dl->AddImageQuad(ref,
                         rot(-half, -half), rot(half, -half),
                         rot(half, half), rot(-half, half),
                         frame.uv0, ImVec2(frame.uv1.x, frame.uv0.y),
                         frame.uv1, ImVec2(frame.uv0.x, frame.uv1.y), tint);
        return;
    }

    dl->AddImage(ref, ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half),
                 frame.uv0, frame.uv1, tint);
}

void WrapRichText(std::string_view line,
                  size_t nickBegin,
                  size_t nickLen,
                  ImFont* font,
                  float px,
                  float wrapW,
                  float emoteAdvancePx,
                  int maxRows,
                  std::vector<RichRow>& outRows) {
    if (!font || maxRows <= 0 || line.empty()) return;

    const auto segs = coop::chat_rich::Parse(line, nickBegin, nickLen, &HasEmoteCb, nullptr);
    const float scale = px / font->LegacySize;

    RichRow cur;
    auto flushRow = [&]() {
        if (static_cast<int>(outRows.size()) >= maxRows) return false;
        outRows.push_back(std::move(cur));
        cur = RichRow{};
        return static_cast<int>(outRows.size()) < maxRows;
    };

    for (const auto& seg : segs) {
        if (static_cast<int>(outRows.size()) >= maxRows) break;

        if (seg.kind == coop::chat_rich::Segment::Kind::Emote) {
            if (cur.widthPx > 0.f && cur.widthPx + emoteAdvancePx > wrapW) {
                if (!flushRow()) break;
            }
            RichPiece vp;
            vp.isEmote = true;
            vp.emoteEffect = seg.emoteEffect;
            vp.text = seg.text;
            vp.widthPx = emoteAdvancePx;
            cur.pieces.push_back(std::move(vp));
            cur.widthPx += emoteAdvancePx;
            continue;
        }

        const char* p = seg.text.data();
        const char* end = p + seg.text.size();
        while (p < end) {
            if (static_cast<int>(outRows.size()) >= maxRows) break;
            const float avail = std::max(1.f, wrapW - cur.widthPx);
            const char* rowEnd = font->CalcWordWrapPositionA(scale, p, end, avail);
            if (rowEnd == p) {
                if (cur.widthPx > 0.f) {
                    if (!flushRow()) break;
                    continue;
                }
                rowEnd = NextUtf8(p, end);
            }
            const char* visEnd = rowEnd;
            if (rowEnd < end) {
                while (visEnd > p && visEnd[-1] == ' ') --visEnd;
            }
            if (visEnd > p) {
                const float w = font->CalcTextSizeA(px, FLT_MAX, 0.f, p, visEnd).x;
                RichPiece vp;
                vp.isEmote = false;
                vp.isNick  = seg.isNick;
                vp.shake   = seg.shake;
                vp.rainbow = seg.rainbow;
                vp.text.assign(p, static_cast<size_t>(visEnd - p));
                vp.widthPx = w;
                cur.widthPx += w;
                cur.pieces.push_back(std::move(vp));
            }
            p = rowEnd;
            if (p < end) {
                if (!flushRow()) break;
                while (p < end && *p == ' ') ++p;
            }
        }
    }

    if (!cur.pieces.empty() && static_cast<int>(outRows.size()) < maxRows) {
        outRows.push_back(std::move(cur));
    }
}

void DrawRichRow(ImDrawList* dl,
                 const RichRow& row,
                 ImFont* font,
                 float px,
                 float rowH,
                 float emoteSizePx,
                 float emoteAdvancePx,
                 ImVec2 pos,
                 ImU32 bodyCol,
                 ImU32 nickCol,
                 ImU32 outlineCol,
                 float outlinePx,
                 float alpha,
                 double timeSec,
                 float shakeAmpPx,
                 int& animCharIdx,
                 float scaleMul) {
    if (!dl || !font || alpha <= 0.004f) return;

    const float drawPx        = px * scaleMul;
    const float drawRowH      = rowH * scaleMul;
    const float drawEmotePx   = emoteSizePx * scaleMul;
    const float drawEmoteStep = emoteAdvancePx * scaleMul;
    const float t             = static_cast<float>(timeSec);
    const int   rainbowAlpha  = static_cast<int>((bodyCol >> IM_COL32_A_SHIFT) & 0xFFu);

    float x = pos.x;
    const float y = pos.y;

    for (const auto& pc : row.pieces) {
        if (pc.isEmote) {
            DrawFrame df;
            if (ResolveFrame(pc.text, timeSec, df)) {
                Draw(dl, df, ImVec2(x + drawEmotePx * 0.5f, y + drawRowH * 0.5f),
                     drawEmotePx, alpha, pc.emoteEffect, timeSec);
            }
            x += drawEmoteStep;
            continue;
        }

        const ImU32 col = pc.isNick ? nickCol : bodyCol;
        const char* b = pc.text.data();
        const char* e = b + pc.text.size();

        if (!pc.shake && !pc.rainbow) {
            DrawTextOutlined(dl, font, drawPx, ImVec2(x, y), col, outlineCol, outlinePx, b, e);
            x += font->CalcTextSizeA(drawPx, FLT_MAX, 0.f, b, e).x;
        } else {
            const char* gp = b;
            while (gp < e) {
                const char* gn = NextUtf8(gp, e);
                float dx = 0.f, dy = 0.f;
                if (pc.shake) {
                    dx = std::sin(t * 32.f + static_cast<float>(animCharIdx) * 1.7f) * shakeAmpPx;
                    dy = std::cos(t * 39.f + static_cast<float>(animCharIdx) * 2.3f) * shakeAmpPx;
                }
                ImU32 gCol = col;
                if (pc.rainbow) {
                    float rr = 1.f, gg = 1.f, bb = 1.f;
                    const float hue = std::fmod(
                        t * 0.65f + static_cast<float>(animCharIdx) * 0.08f, 1.0f);
                    ImGui::ColorConvertHSVtoRGB(hue < 0.f ? hue + 1.f : hue, 0.78f, 1.0f, rr, gg, bb);
                    gCol = IM_COL32(static_cast<int>(rr * 255.f),
                                    static_cast<int>(gg * 255.f),
                                    static_cast<int>(bb * 255.f), rainbowAlpha);
                }
                DrawTextOutlined(dl, font, drawPx, ImVec2(x + dx, y + dy), gCol, outlineCol, outlinePx, gp, gn);
                x += font->CalcTextSizeA(drawPx, FLT_MAX, 0.f, gp, gn).x;
                gp = gn;
                ++animCharIdx;
            }
        }
    }
}

}  // namespace ui::chat_emotes