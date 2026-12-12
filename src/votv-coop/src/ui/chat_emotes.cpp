// ui/chat_emotes.cpp -- see ui/chat_emotes.h.

#include "ui/chat_emotes.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/chat/emoji_sheet.h"
#include "ue_wrap/core/log.h"
#include "ui/overlay_backend.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace ui::chat_emotes {
namespace {

// An upload the backend refuses (a lost device, a full descriptor heap) is tried again after a wait that
// doubles, and after kMaxUploadTries the atlas is off for the run: a null upload is "not drawable", never a
// state to retry on every frame.
constexpr unsigned kMaxUploadTries = 5;
constexpr uint64_t kFirstBackoffMs = 2000;

struct BuiltinEmote {
    std::string name;
    std::string key;   // the name lower-cased: what a lookup compares
    int         rank = 0;
    ImVec2      uv0;
    ImVec2      uv1;
};

// Render thread only, except the three atomics, which the chat drill reads from the game thread.
void*                     g_atlasHandle = nullptr;
std::vector<BuiltinEmote> g_builtins;
std::vector<std::string>  g_names;
// Keys view into g_builtins, which is built once and never resized after the index is.
std::unordered_map<std::string_view, size_t> g_index;
std::atomic<uint32_t>     g_revision{0};
std::atomic<LoadStatus>   g_status{LoadStatus::Loading};
std::atomic<unsigned>     g_uploads{0};
unsigned                  g_uploadFails = 0;
uint64_t                  g_uploadNotBefore = 0;
bool                      g_devApplied = false;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch()).count());
}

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

// The index of the emote `name` names, case-insensitively, or npos. A name longer than any emote's is
// refused before it is lower-cased.
size_t Find(std::string_view name) {
    constexpr size_t kMaxName = 32;
    if (!g_atlasHandle || name.empty() || name.size() > kMaxName) return std::string_view::npos;
    char buf[kMaxName];
    for (size_t i = 0; i < name.size(); ++i) buf[i] = LowerAscii(name[i]);
    const auto it = g_index.find(std::string_view(buf, name.size()));
    return it == g_index.end() ? std::string_view::npos : it->second;
}

void GiveUp(const char* why) {
    g_status.store(LoadStatus::Off, std::memory_order_release);
    UE_LOGW("chat_emotes: OFF (%s); the emoji stay unavailable this run", why);
}

void TryUploadBuiltinAtlas() {
    if (g_status.load(std::memory_order_acquire) != LoadStatus::Loading) return;

    switch (ue_wrap::chat_emoji::GetState()) {
    case ue_wrap::chat_emoji::State::Off:
        GiveUp("the extraction gave up");
        return;
    case ue_wrap::chat_emoji::State::Ready:
        break;
    case ue_wrap::chat_emoji::State::Idle:
    case ue_wrap::chat_emoji::State::Loading:
        ue_wrap::chat_emoji::RequestLoad();
        return;
    }

    const uint64_t now = NowMs();
    if (now < g_uploadNotBefore) return;
    const auto snap = ue_wrap::chat_emoji::Snapshot();
    if (!snap || snap->bgra.empty() || snap->entries.empty()) {
        GiveUp("the extracted atlas is empty");
        return;
    }

    void* handle = ui::overlay_backend::CreateTextureFromBgra(
        snap->bgra.data(), snap->bgra.size(), snap->width, snap->height);
    if (!handle) {
        ++g_uploadFails;
        if (g_uploadFails >= kMaxUploadTries) {
            GiveUp("the overlay refused the atlas upload on every attempt");
            return;
        }
        const uint64_t wait = kFirstBackoffMs << (g_uploadFails - 1);
        g_uploadNotBefore = now + wait;
        UE_LOGW("chat_emotes: the atlas upload was refused (attempt %u of %u); the next is %llu ms away",
                g_uploadFails, kMaxUploadTries, static_cast<unsigned long long>(wait));
        return;
    }

    g_builtins.clear();
    g_builtins.reserve(snap->entries.size());
    for (const auto& e : snap->entries) {
        g_builtins.push_back(BuiltinEmote{e.name, LowerString(e.name), CategoryRank(e.name),
                                          ImVec2(e.u0, e.v0), ImVec2(e.u1, e.v1)});
    }
    std::sort(g_builtins.begin(), g_builtins.end(), [](const BuiltinEmote& a, const BuiltinEmote& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.name < b.name;
    });
    g_names.clear();
    g_index.clear();
    g_names.reserve(g_builtins.size());
    for (size_t i = 0; i < g_builtins.size(); ++i) {
        g_names.push_back(g_builtins[i].name);
        g_index.emplace(std::string_view(g_builtins[i].key), i);
    }
    g_atlasHandle = handle;
    g_uploads.fetch_add(1, std::memory_order_relaxed);
    g_revision.fetch_add(1, std::memory_order_relaxed);
    g_status.store(LoadStatus::Ready, std::memory_order_release);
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

// A four-way outline that reads over any scene, then the ink.
void DrawTextOutlined(ImDrawList* dl, ImFont* font, float px, ImVec2 pos,
                      ImU32 col, ImU32 outline, float o, const char* b, const char* e) {
    dl->AddText(font, px, ImVec2(pos.x - o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x + o, pos.y), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y - o), outline, b, e);
    dl->AddText(font, px, ImVec2(pos.x, pos.y + o), outline, b, e);
    dl->AddText(font, px, pos, col, b, e);
}

}  // namespace

AnimBudget& FrameAnimBudget(Surface surface) {
    struct Slot {
        AnimBudget budget;
        int frame = -1;
    };
    static Slot slots[2];
    // Dev red (chat_view_nobudget): every surface's per-frame animation budget is lifted.
    static const bool noBudget = coop::config::ResolveFlag(::coop::config_registry::rows::chat_view_nobudget);
    Slot& s = slots[surface == Surface::ChatLog ? 0 : 1];
    const int now = ImGui::GetFrameCount();
    if (now != s.frame) {
        s.frame = now;
        s.budget = AnimBudget{};
        s.budget.unlimited = noBudget;
    }
    return s.budget;
}

void EnsureLoaded() {
    if (g_status.load(std::memory_order_acquire) != LoadStatus::Loading) return;
    if (!g_devApplied) {
        g_devApplied = true;
        // Dev red (chat_emoji_fail): every extraction fails, so the bounded retries end in Off.
        if (coop::config::ResolveFlag(::coop::config_registry::rows::chat_emoji_fail))
            ue_wrap::chat_emoji::SetForcedFailure(true);
    }
    TryUploadBuiltinAtlas();
}

LoadStatus Status() { return g_status.load(std::memory_order_acquire); }

uint32_t Revision() { return g_revision.load(std::memory_order_relaxed); }

unsigned UploadCount() { return g_uploads.load(std::memory_order_relaxed); }

bool HasEmote(std::string_view name) { return Find(name) != std::string_view::npos; }

bool ResolveFrame(std::string_view name, DrawFrame& out) {
    const size_t i = Find(name);
    if (i == std::string_view::npos) return false;
    out.texHandle = g_atlasHandle;
    out.uv0 = g_builtins[i].uv0;
    out.uv1 = g_builtins[i].uv1;
    return true;
}

const std::vector<std::string>& Names() { return g_names; }

std::vector<std::string> Suggest(std::string_view prefix) {
    const std::string needle = LowerString(prefix);
    std::vector<std::string> pref;
    std::vector<std::string> sub;
    for (const BuiltinEmote& b : g_builtins) {
        if (b.key.rfind(needle, 0) == 0) pref.push_back(b.name);
        else if (!needle.empty() && b.key.find(needle) != std::string::npos) sub.push_back(b.name);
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
                  std::vector<RichRow>& outRows,
                  bool plainText) {
    outRows.clear();
    if (!font || maxRows <= 0) return;

    std::vector<coop::chat_rich::Segment> segs;
    if (plainText) {
        coop::chat_rich::Segment whole;
        whole.text.assign(line);
        segs.push_back(std::move(whole));
    } else {
        segs = coop::chat_rich::Parse(line, nickBegin, nickLen, &HasEmoteCb, nullptr);
    }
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
                rowEnd = NextUtf8(p, end);  // never stall on a single overlong glyph
            }
            RichPiece vp;
            vp.isNick  = seg.isNick;
            vp.shake   = seg.shake;
            vp.rainbow = seg.rainbow;
            vp.text.assign(p, static_cast<size_t>(rowEnd - p));
            vp.widthPx = font->CalcTextSizeA(px, FLT_MAX, 0.f, p, rowEnd).x;
            if (vp.shake || vp.rainbow) {
                // An animated piece is drawn a character at a time: each advance is measured here.
                for (const char* g = p; g < rowEnd;) {
                    const char* gn = NextUtf8(g, rowEnd);
                    vp.glyphWidth.push_back(font->CalcTextSizeA(px, FLT_MAX, 0.f, g, gn).x);
                    g = gn;
                }
            }
            cur.widthPx += vp.widthPx;
            cur.pieces.push_back(std::move(vp));
            p = rowEnd;
            if (p < end) {
                if (!flushRow()) break;
                while (p < end && *p == ' ') ++p;  // swallow the wrap-point space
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
                 AnimBudget& budget,
                 int& animCharIdx,
                 float scaleMul) {
    if (!dl || !font) return;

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
            if (ResolveFrame(pc.text, df)) {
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
            x += pc.widthPx * scaleMul;
            continue;
        }

        const char* gp = b;
        size_t gi = 0;
        while (gp < e) {
            if (!budget.unlimited && budget.drawn >= kAnimGlyphBudget) {
                // The frame's animation budget is spent: what is left of the piece is drawn as one still
                // run, so a line of effects costs a bounded number of draws however long it is.
                DrawTextOutlined(dl, font, drawPx, ImVec2(x, y), col, outlineCol, outlinePx, gp, e);
                for (size_t k = gi; k < pc.glyphWidth.size(); ++k) x += pc.glyphWidth[k] * scaleMul;
                budget.capped = true;
                break;
            }
            ++budget.drawn;
            const char* gn = NextUtf8(gp, e);
            float dx = 0.f, dy = 0.f;
            if (pc.shake) {
                dx = std::sin(t * 32.f + static_cast<float>(animCharIdx) * 1.7f) * shakeAmpPx;
                dy = std::cos(t * 39.f + static_cast<float>(animCharIdx) * 2.3f) * shakeAmpPx;
            }
            ImU32 gCol = col;
            if (pc.rainbow) {
                float rr = 1.f, gg = 1.f, bb = 1.f;
                const float hue = std::fmod(t * 0.65f + static_cast<float>(animCharIdx) * 0.08f, 1.0f);
                ImGui::ColorConvertHSVtoRGB(hue < 0.f ? hue + 1.f : hue, 0.78f, 1.0f, rr, gg, bb);
                gCol = IM_COL32(static_cast<int>(rr * 255.f),
                                static_cast<int>(gg * 255.f),
                                static_cast<int>(bb * 255.f), rainbowAlpha);
            }
            DrawTextOutlined(dl, font, drawPx, ImVec2(x + dx, y + dy), gCol, outlineCol, outlinePx, gp, gn);
            x += pc.glyphWidth[gi] * scaleMul;
            gp = gn;
            ++gi;
            ++animCharIdx;
        }
    }
}

}  // namespace ui::chat_emotes
