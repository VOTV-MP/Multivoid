// ui/nameplate_bubble.cpp -- see ui/nameplate_bubble.h.

#include "ui/nameplate_bubble.h"

#include "coop/comms/chat_rich.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"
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
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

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

// Sizes are Slate units at the base, times the size pref (the viewport's DPI scale supplies the resolution).
constexpr float kBasePx = 14.08f;        // the plate's 16, at 0.88
constexpr float kEmoteGapPx = 2.f;       // after each emote
constexpr float kWrapPx = 240.f;
constexpr float kGapPx = 4.f;            // between the bubble and the nick
constexpr unsigned kMaxRows = 5;
constexpr unsigned kAnimChars = 96;      // characters that are a piece of their own, per message
constexpr float kAppearSec = 0.22f;

// The one clock the effects run on.
float NowSec() {
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    return duration<float>(steady_clock::now() - t0).count();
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

void HsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    h = (h - std::floor(h)) * 6.f;
    const int i = static_cast<int>(h);
    const float f = h - static_cast<float>(i);
    const float p = v * (1.f - s), q = v * (1.f - s * f), t = v * (1.f - s * (1.f - f));
    switch (i % 6) {
        case 0:  r = v; g = t; b = p; break;
        case 1:  r = q; g = v; b = p; break;
        case 2:  r = p; g = v; b = t; break;
        case 3:  r = p; g = q; b = v; break;
        case 4:  r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

FLinearColor BodyColour() { return NS::Srgb(255, 255, 255, 235.f / 255.f); }
FLinearColor OutlineColour() { return FLinearColor{0.f, 0.f, 0.f, 205.f / 255.f}; }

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
    const uint32_t word = 0x80000000u | (failed ? 0x40000000u : 0u) | byte(s.emotes) | (byte(s.effectEmotes) << 8) | (byte(s.animatedRuns) << 16) |
                          (std::min<uint32_t>(s.rows, 15u) << 24);
    g_probe[i].store(word, std::memory_order_relaxed);
}

// ---- the build ---------------------------------------------------------------------------------------------------------
// A piece with its measured width: the desired width of the widget, and the gap after it.
struct Cell {
    void*  widget = nullptr;
    float  width = 0.f;
    float  padRight = 0.f;
};

struct Builder {
    State&               s;
    void*                tree = nullptr;
    void*                stage = nullptr;     // the live, collapsed box the pieces are measured in
    float                wrapPx = 0.f;
    std::vector<std::vector<Cell>> rows;
    float                rowW = 0.f;
    unsigned             animChars = 0;       // animated characters made so far
    unsigned             emoteCount = 0;
    bool                 full = false;        // the last row is full: no piece is made past it
    bool                 failed = false;      // a piece did not build or measure
};

// The piece's desired width, asked of the engine once the piece stands in the live stage (a widget that is in no live panel
// has no Slate widget to measure). Empty, with the piece taken back out, when it measures no width (a zero-width character
// takes no room, and is left out); Failed when it cannot be measured at all.
enum class Measured { Ok, Empty, Failed };

Measured Measure(Builder& b, void* w, float& width) {
    if (!w || !U::AddChild(b.stage, w)) return Measured::Failed;
    U::ForceLayoutPrepass(w);
    FVector2D d{};
    if (!U::WidgetDesiredSize(w, d)) {
        U::RemoveChild(b.stage, w);
        return Measured::Failed;
    }
    if (d.X <= 0.f) {
        U::RemoveChild(b.stage, w);
        return Measured::Empty;
    }
    width = d.X;
    return Measured::Ok;
}

void* MakeText(Builder& b, std::string_view utf8) {
    void* const tb = NS::Spawn(P::name::TextBlockClass, b.tree);
    if (!tb) return nullptr;
    const int px = std::max(1, static_cast<int>(std::lround(kBasePx * b.s.pref)));
    U::StyleTextBlock(tb, px, BodyColour(), NS::kJustLeft);
    U::SetTextOutline(tb, 1, OutlineColour());
    E::SetWidgetText(tb, coop::text::FromUtf8Lossy(utf8.data(), utf8.size()).c_str());
    return tb;
}

// A group of cells that must stay on one row (a word, or its characters), placed on the current row or a new one. False when
// the rows are full: nothing is placed and nothing more is made.
bool PlaceGroup(Builder& b, const std::vector<Cell>& group) {
    if (group.empty()) return true;
    float w = 0.f;
    for (const Cell& c : group) w += c.width + c.padRight;
    if (b.rows.empty()) b.rows.emplace_back();
    if (b.rowW > 0.f && b.rowW + w > b.wrapPx) {
        if (b.rows.size() >= kMaxRows) { b.full = true; return false; }
        b.rows.emplace_back();
        b.rowW = 0.f;
    }
    for (const Cell& c : group) b.rows.back().push_back(c);
    b.rowW += w;
    return true;
}

// The UTF-8 character that starts at `p`, as its byte length (a stray byte counts as one).
size_t CharLen(const char* p, const char* end) {
    const unsigned char c = static_cast<unsigned char>(*p);
    size_t n = 1;
    if ((c & 0xE0) == 0xC0) n = 2;
    else if ((c & 0xF0) == 0xE0) n = 3;
    else if ((c & 0xF8) == 0xF0) n = 4;
    return std::min<size_t>(n, static_cast<size_t>(end - p));
}

// Plain words: a TextBlock per word with the spaces after it. A word wider than a row is cut into rows' worth of characters
// by its measured width, so it never runs off the bubble.
void AddWords(Builder& b, std::string_view text) {
    size_t i = 0;
    while (i < text.size() && !b.full) {
        size_t j = i;
        while (j < text.size() && text[j] != ' ') ++j;
        while (j < text.size() && text[j] == ' ') ++j;
        const std::string_view word = text.substr(i, j - i);
        i = j;
        if (b.rowW <= 0.f && word.find_first_not_of(' ') == std::string_view::npos) continue;   // a row never starts on a space
        void* const w = MakeText(b, word);
        float width = 0.f;
        const Measured m = Measure(b, w, width);
        if (m == Measured::Failed) { b.failed = true; return; }
        if (m == Measured::Empty) continue;
        if (width <= b.wrapPx) {
            if (!PlaceGroup(b, {Cell{w, width, 0.f}})) return;
            continue;
        }
        // Too wide for a row: a TextBlock per slice of characters that fits, in the proportion of the whole measured width.
        U::RemoveChild(b.stage, w);
        size_t chars = 0;
        for (const char* p = word.data(); p < word.data() + word.size(); p += CharLen(p, word.data() + word.size())) ++chars;
        const size_t per = std::max<size_t>(1, static_cast<size_t>(static_cast<float>(chars) * b.wrapPx / width));
        const char* p = word.data();
        const char* const end = p + word.size();
        while (p < end && !b.full) {
            const char* q = p;
            for (size_t k = 0; k < per && q < end; ++k) q += CharLen(q, end);
            void* const piece = MakeText(b, std::string_view(p, static_cast<size_t>(q - p)));
            float pw = 0.f;
            const Measured pm = Measure(b, piece, pw);
            if (pm == Measured::Failed) { b.failed = true; return; }
            if (pm == Measured::Ok && !PlaceGroup(b, {Cell{piece, pw, 0.f}})) return;
            p = q;
        }
    }
}

// An animated run: a TextBlock per character while the message's budget lasts (a word's characters stay on one row), the rest
// of the run as plain words.
void AddAnimated(Builder& b, std::string_view text, bool shake, bool rainbow) {
    ++b.s.animatedRuns;
    size_t i = 0;
    while (i < text.size() && !b.full) {
        if (b.animChars >= kAnimChars) { AddWords(b, text.substr(i)); return; }
        size_t j = i;
        while (j < text.size() && text[j] != ' ') ++j;
        while (j < text.size() && text[j] == ' ') ++j;
        std::vector<Cell> group;
        std::vector<AnimPiece> pieces;
        const char* const wordEnd = text.data() + j;
        const char* p = text.data() + i;
        while (p < wordEnd && b.animChars + pieces.size() < kAnimChars) {
            const size_t n = CharLen(p, wordEnd);
            void* const w = MakeText(b, std::string_view(p, n));
            p += n;
            float width = 0.f;
            const Measured m = Measure(b, w, width);
            if (m == Measured::Failed) { b.failed = true; return; }
            if (m == Measured::Empty) continue;
            group.push_back(Cell{w, width, 0.f});
            AnimPiece a;
            a.widget = w;
            a.kind = AnimPiece::Kind::Char;
            a.shake = shake;
            a.rainbow = rainbow;
            a.index = static_cast<int>(b.animChars + pieces.size());
            pieces.push_back(a);
        }
        i = static_cast<size_t>(p - text.data());
        // A word wider than a row is cut by its measured width, as AddWords cuts one: each part is placed as a group of its own.
        size_t from = 0;
        float acc = 0.f;
        const auto place = [&](size_t end) {
            if (!PlaceGroup(b, std::vector<Cell>(group.begin() + static_cast<std::ptrdiff_t>(from),
                                                 group.begin() + static_cast<std::ptrdiff_t>(end))))
                return false;
            for (size_t k = from; k < end; ++k) b.s.anims.push_back(pieces[k]);
            b.animChars += static_cast<unsigned>(end - from);
            from = end;
            acc = 0.f;
            return true;
        };
        for (size_t k = 0; k < group.size(); ++k) {
            const float cw = group[k].width + group[k].padRight;
            if (k > from && acc + cw > b.wrapPx && !place(k)) return;
            acc += cw;
        }
        if (!place(group.size())) return;
    }
}

void AddEmote(Builder& b, const coop::chat_rich::Segment& seg) {
    const void* const brush = CE::BrushFor(seg.text);
    void* const img = brush ? NS::Spawn(L"Image", b.tree) : nullptr;
    const float px = kBasePx * b.s.pref;
    float width = 0.f;
    if (!img || !U::SetBrush(img, brush, px)) { b.failed = true; return; }
    const Measured m = Measure(b, img, width);
    if (m == Measured::Failed) { b.failed = true; return; }
    if (m == Measured::Empty) return;   // an emote that takes no room is left out
    if (!PlaceGroup(b, {Cell{img, width, kEmoteGapPx * b.s.pref}})) return;
    ++b.s.emotes;
    using EE = coop::chat_rich::EmoteEffect;
    if (seg.emoteEffect != EE::None) {
        ++b.s.effectEmotes;
        AnimPiece a;
        a.widget = img;
        a.kind = seg.emoteEffect == EE::Spin ? AnimPiece::Kind::EmoteSpin
               : seg.emoteEffect == EE::Shake ? AnimPiece::Kind::EmoteShake : AnimPiece::Kind::EmotePulse;
        a.index = static_cast<int>(b.emoteCount);
        b.s.anims.push_back(a);
    }
    ++b.emoteCount;
}

bool HasEmoteCb(std::string_view name, void*) { return CE::BrushFor(name) != nullptr; }

// The rows of `line` built into the holder in place of what it held. A failed build leaves the holder empty and says false.
bool Build(State& s, std::string_view line, bool plain) {
    void* const tree = s.tree;
    s.anims.clear();
    s.rows = s.emotes = s.effectEmotes = s.animatedRuns = s.animChars = 0;
    U::ClearChildren(s.holder);

    std::vector<coop::chat_rich::Segment> segs;
    if (plain) {
        coop::chat_rich::Segment whole;
        whole.text.assign(line);
        segs.push_back(std::move(whole));
    } else {
        segs = coop::chat_rich::Parse(line, 0, 0, &HasEmoteCb, nullptr);
    }

    Builder b{s};
    b.tree = tree;
    b.wrapPx = kWrapPx * s.pref;
    b.stage = NS::Spawn(L"HorizontalBox", tree);
    if (!b.stage || !U::AddChild(s.holder, b.stage)) { UE_LOGW("nameplate_bubble: the measuring stage did not build"); return false; }
    E::SetWidgetVisibility(b.stage, kCollapsed);

    for (const auto& seg : segs) {
        if (b.full || b.failed) break;
        if (seg.kind == coop::chat_rich::Segment::Kind::Emote) AddEmote(b, seg);
        else if (seg.shake || seg.rainbow) AddAnimated(b, seg.text, seg.shake, seg.rainbow);
        else AddWords(b, seg.text);
    }
    if (b.failed || b.rows.empty()) {
        if (b.failed) UE_LOGW("nameplate_bubble: a piece of the bubble did not build or measure; no bubble for this line");
        U::ClearChildren(s.holder);
        s.anims.clear();
        return !b.failed;
    }

    void* const rowsBox = NS::Spawn(P::name::VerticalBoxClass, tree);
    bool ok = rowsBox != nullptr;
    for (const auto& row : b.rows) {
        void* const hb = ok ? NS::Spawn(L"HorizontalBox", tree) : nullptr;
        if (!hb) { ok = false; break; }
        for (const Cell& c : row) {
            void* const slot = NS::AddHFill(hb, c.widget, 0.f, NS::kLeft, NS::kCenter);
            if (slot && c.padRight > 0.f) NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, c.padRight, 0.f);
        }
        ok = NS::AddVFill(rowsBox, hb, 0.f, NS::kCenter, NS::kFill) != nullptr;
    }
    U::ClearChildren(s.holder);   // the stage goes, its pieces now in the rows
    if (!ok || !U::AddChild(s.holder, rowsBox)) {
        UE_LOGW("nameplate_bubble: the rows of the bubble did not attach; no bubble for this line");
        s.anims.clear();
        return false;
    }
    s.rows = static_cast<unsigned>(b.rows.size());
    for (const AnimPiece& a : s.anims)
        if (a.kind == AnimPiece::Kind::Char) ++s.animChars;
    return true;
}

// ---- the tick ----------------------------------------------------------------------------------------------------------
void Hide(State& s) {
    if (s.vis == kCollapsed) return;
    E::SetWidgetVisibility(s.holder, kCollapsed);
    s.vis = kCollapsed;
    s.layoutDirty = true;
}

// The effects run in steps of 1/30 s, and the characters animated in one step, over every bubble, are at most this many
// (the overlay's per-frame cap of the same number): a bubble the step's budget does not reach is tried again next step.
constexpr float kEffectHz = 30.f;
constexpr unsigned kStepBudget = 96;
int64_t g_budgetStep = -1;
unsigned g_budgetUsed = 0;

// The effects of the animated pieces, from the one clock, once a step: only these are written, and a colour only when its
// 8-bit value moved.
void RunEffects(State& s) {
    if (s.anims.empty()) return;
    const float t = NowSec();
    const int64_t step = static_cast<int64_t>(t * kEffectHz);
    if (step == s.effectStep) return;
    if (g_budgetStep != step) {
        g_budgetStep = step;
        g_budgetUsed = 0;
    }
    if (g_budgetUsed > 0 && g_budgetUsed + s.animChars > kStepBudget) return;
    g_budgetUsed += s.animChars;
    s.effectStep = step;
    const float amp = 1.3f * s.pref;
    for (AnimPiece& a : s.anims) {
        const float idx = static_cast<float>(a.index);
        switch (a.kind) {
            case AnimPiece::Kind::Char:
                if (a.shake)
                    U::SetRenderTranslation(a.widget, FVector2D{std::sin(t * 32.f + idx * 1.7f) * amp, std::cos(t * 39.f + idx * 2.3f) * amp});
                if (a.rainbow) {
                    float r = 1.f, g = 1.f, bl = 1.f;
                    HsvToRgb(std::fmod(t * 0.65f + idx * 0.08f, 1.f), 0.78f, 1.f, r, g, bl);
                    const int r8 = static_cast<int>(r * 255.f), g8 = static_cast<int>(g * 255.f), b8 = static_cast<int>(bl * 255.f);
                    const uint32_t packed = (1u << 24) | (static_cast<uint32_t>(r8) << 16) | (static_cast<uint32_t>(g8) << 8) |
                                            static_cast<uint32_t>(b8);   // bit 24: a colour was written
                    if (packed != a.colour) {
                        a.colour = packed;
                        E::SetTextBlockColorDispatch(a.widget, NS::Srgb(r8, g8, b8, 235.f / 255.f));
                    }
                }
                break;
            case AnimPiece::Kind::EmoteShake: {
                // A phase from the emote's place in the line: the overlay's came from its screen position.
                const float size = kBasePx * s.pref * 0.08f;
                U::SetRenderTranslation(a.widget, FVector2D{std::sin(t * 34.f + idx * 2.1f) * size, std::cos(t * 41.f + idx * 1.3f) * size});
                break;
            }
            case AnimPiece::Kind::EmotePulse:
                U::SetRenderScale(a.widget, 1.f + 0.16f * std::sin(t * 7.f));
                break;
            case AnimPiece::Kind::EmoteSpin:
                U::SetRenderTransformAngle(a.widget, std::fmod(t * 4.5f, 6.2831853f) * 57.29578f);
                break;
        }
    }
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
        s.built = true;
        s.emoteRev = rev;
        s.plain = plain;
        s.line.assign(pl.bubble);
        s.layoutDirty = true;
        if (!Build(s, s.line, plain)) Publish(s, pl.slot, true);   // a drill armed for this line learns it will never show
    }
    if (s.rows == 0) { Hide(s); return; }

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
    }
    if (std::fabs(popScale - s.scale) > 0.002f) {
        s.scale = popScale;
        U::SetRenderScale(s.holder, popScale);
    }
    const float drop = enterDrop - exitLift;   // down is positive
    if (std::fabs(drop - s.dropPx) > 0.05f) {
        s.dropPx = drop;
        U::SetRenderTranslation(s.holder, FVector2D{0.f, drop});
    }
    if (std::fabs(opacity - s.opacity) > 0.01f) {
        s.opacity = opacity;
        E::SetWidgetRenderOpacity(s.holder, opacity);
    }

    // The probe's event: this tick shows the line past its pop-in with the emote table settled, so its emotes are known to be
    // emotes (a shortcode is one only once the table is up). Unarmed, which is every shipping tick, this is one atomic load.
    if (popT >= 1.f && CE::BrushTable() != CE::BrushState::Idle) Publish(s, pl.slot, false);

    RunEffects(s);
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
