// ui/chat_line.cpp -- see ui/chat_line.h.

#include "ui/chat_line.h"

#include "coop/comms/chat_rich.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"

#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace ui::chat_line {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace CE = ue_wrap::chat_emoji;
using ue_wrap::FLinearColor;
using ue_wrap::FVector2D;

// ESlateVisibility: Collapsed takes no room and draws nothing.
constexpr uint8_t kCollapsed = 1;

// An emote's square, in text sizes. The game's pictures are 32 pixels wide: at the size of the text they are not readable.
constexpr float kEmoteInText = 1.6f;     // among words
constexpr float kEmoteAlone = 2.5f;      // in a line of nothing else
constexpr float kEmoteGapPx = 2.f;       // after each emote, at the effect base size
constexpr unsigned kAnimChars = 96;      // characters that are a piece of their own, per line
constexpr float kEffectBasePx = 14.08f;  // the size the gap and the effect travel are tuned at

// The one clock the effects run on.
float NowSec() {
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    return duration<float>(steady_clock::now() - t0).count();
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

FLinearColor OutlineColour() { return FLinearColor{0.f, 0.f, 0.f, 205.f / 255.f}; }

// ---- the build ---------------------------------------------------------------------------------------------------------
// A piece with its measured width: the desired width of the widget, and the gap after it.
struct Cell {
    void*  widget = nullptr;
    float  width = 0.f;
    float  padRight = 0.f;
};

struct Builder {
    Built&               s;
    const Style&         style;
    void*                tree = nullptr;
    void*                stage = nullptr;     // the live, collapsed box the pieces are measured in
    float                emotePx = 0.f;       // an emote's square in this line
    FLinearColor         colour;              // the colour of the run being added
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
    const int px = std::max(1, b.style.px);
    U::StyleTextBlock(tb, px, b.colour, NS::kJustLeft);
    U::SetTextOutline(tb, 1, OutlineColour());
    // A line's words are a person's own text, kept from the interface-text log; the mod's lines were logged as they
    // entered the chat feed.
    E::SetWidgetText(tb, coop::text::FromUtf8Lossy(utf8.data(), utf8.size()).c_str(), true);
    return tb;
}

// A group of cells that must stay on one row (a word, or its characters), placed on the current row or a new one. False when
// the rows are full: nothing is placed and nothing more is made.
bool PlaceGroup(Builder& b, const std::vector<Cell>& group) {
    if (group.empty()) return true;
    float w = 0.f;
    for (const Cell& c : group) w += c.width + c.padRight;
    if (b.rows.empty()) b.rows.emplace_back();
    if (b.rowW > 0.f && b.rowW + w > b.style.wrapPx) {
        if (b.rows.size() >= b.style.maxRows) { b.full = true; return false; }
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
// by its measured width, so it never runs off its box.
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
        if (width <= b.style.wrapPx) {
            if (!PlaceGroup(b, {Cell{w, width, 0.f}})) return;
            continue;
        }
        // Too wide for a row: a TextBlock per slice of characters that fits, in the proportion of the whole measured width.
        U::RemoveChild(b.stage, w);
        size_t chars = 0;
        for (const char* p = word.data(); p < word.data() + word.size(); p += CharLen(p, word.data() + word.size())) ++chars;
        const size_t per = std::max<size_t>(1, static_cast<size_t>(static_cast<float>(chars) * b.style.wrapPx / width));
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

// An animated run: a TextBlock per character while the line's budget lasts (a word's characters stay on one row), the rest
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
            if (k > from && acc + cw > b.style.wrapPx && !place(k)) return;
            acc += cw;
        }
        if (!place(group.size())) return;
    }
}

void AddEmote(Builder& b, const coop::chat_rich::Segment& seg) {
    const void* const brush = CE::BrushFor(seg.text);
    void* const img = brush ? NS::Spawn(L"Image", b.tree) : nullptr;
    float width = 0.f;
    if (!img || !U::SetBrush(img, brush, b.emotePx)) { b.failed = true; return; }
    const Measured m = Measure(b, img, width);
    if (m == Measured::Failed) { b.failed = true; return; }
    if (m == Measured::Empty) return;   // an emote that takes no room is left out
    if (!PlaceGroup(b, {Cell{img, width, kEmoteGapPx * (static_cast<float>(b.style.px) / kEffectBasePx)}})) return;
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

// Whether the line says nothing but emotes: past the speaker's nick, its text is spaces and the nick's colon.
bool OnlyEmotes(const std::vector<coop::chat_rich::Segment>& segs) {
    bool any = false;
    for (const auto& seg : segs) {
        if (seg.kind == coop::chat_rich::Segment::Kind::Emote) any = true;
        else if (!seg.isNick && seg.text.find_first_not_of(" :") != std::string::npos) return false;
    }
    return any;
}

bool HasEmoteCb(std::string_view name, void*) { return CE::BrushFor(name) != nullptr; }

}  // namespace

bool Build(void* tree, void* holder, std::string_view tag, std::string_view line, size_t nickBegin, size_t nickLen,
           const Style& style, bool plain, Built& out) {
    out.anims.clear();
    out.rows = out.emotes = out.effectEmotes = out.animatedRuns = out.animChars = 0;
    out.fault = Fault::None;
    U::ClearChildren(holder);

    std::vector<coop::chat_rich::Segment> segs;
    if (plain) {
        coop::chat_rich::Segment whole;
        whole.text.assign(line);
        segs.push_back(std::move(whole));
    } else {
        segs = coop::chat_rich::Parse(line, nickBegin, nickLen, &HasEmoteCb, nullptr);
    }

    Builder b{out, style};
    b.tree = tree;
    b.emotePx = out.emotePx = static_cast<float>(style.px) * (OnlyEmotes(segs) ? kEmoteAlone : kEmoteInText);
    b.stage = NS::Spawn(L"HorizontalBox", tree);
    if (!b.stage || !U::AddChild(holder, b.stage)) { out.fault = Fault::Stage; return false; }
    E::SetWidgetVisibility(b.stage, kCollapsed);

    if (!tag.empty()) {
        b.colour = style.tag;
        AddWords(b, "[" + std::string(tag) + "] ");
    }
    for (const auto& seg : segs) {
        if (b.full || b.failed) break;
        b.colour = seg.isNick ? style.nick : style.body;
        if (seg.kind == coop::chat_rich::Segment::Kind::Emote) AddEmote(b, seg);
        else if (seg.shake || seg.rainbow) AddAnimated(b, seg.text, seg.shake, seg.rainbow);
        else AddWords(b, seg.text);
    }
    if (b.failed || b.rows.empty()) {
        if (b.failed) out.fault = Fault::Piece;
        U::ClearChildren(holder);
        out.anims.clear();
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
        ok = NS::AddVFill(rowsBox, hb, 0.f, style.rowAlign, NS::kFill) != nullptr;
    }
    U::ClearChildren(holder);   // the stage goes, its pieces now in the rows
    if (!ok || !U::AddChild(holder, rowsBox)) {
        out.fault = Fault::Attach;
        out.anims.clear();
        return false;
    }
    out.rows = static_cast<unsigned>(b.rows.size());
    for (const AnimPiece& a : out.anims)
        if (a.kind == AnimPiece::Kind::Char) ++out.animChars;
    return true;
}

// The effects run in steps of 1/30 s, and the characters animated in one step, over every line of one budget, are at most
// kStepBudget: a line the step's budget does not reach is tried again next step.
constexpr float kEffectHz = 30.f;

void RunEffects(Built& built, float px, Budget& budget) {
    if (built.anims.empty()) return;
    // Developer red arm: the step's budget is lifted.
    static const bool s_noBudget = coop::config::ResolveFlag(::coop::config_registry::rows::chat_line_nobudget);
    const float t = NowSec();
    const int64_t step = static_cast<int64_t>(t * kEffectHz);
    if (step == built.effectStep) return;
    if (budget.step != step) {
        budget.step = step;
        budget.used = 0;
    }
    if (!s_noBudget && budget.used > 0 && budget.used + built.animChars > kStepBudget) return;
    budget.used += built.animChars;
    budget.peak = std::max(budget.peak, budget.used);
    built.effectStep = step;
    const float amp = 1.3f * (px / kEffectBasePx);
    for (AnimPiece& a : built.anims) {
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
                // A phase from the emote's place in the line.
                const float size = built.emotePx * 0.08f;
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

}  // namespace ui::chat_line
