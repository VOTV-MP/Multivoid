// coop/dev/nameplate_probe_detail.h -- private to nameplate_probe*.cpp: what the probe's modules share. See
// coop/dev/nameplate_probe.h for the probe and its arms.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::nameplate_probe::detail {

// ---- the log and the verdict (nameplate_probe.cpp) ----------------------------------------------------------------------------
// A line of the probe, `[nameplate_probe] ...`.
void Fact(const char* fmt, ...);
// The verdict, said once and ending the probe (a second one is dropped by the rig's latch).
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);

// The arms: glyphs and letters from the frame tail, cost with the session, each while the row selects it.
void GlyphsTick();
void LettersArmTick();
void CostTick(coop::net::Session& session);

// ---- the sample rows (nameplate_probe_glyphs.cpp), shared by the glyphs and letters arms ---------------------------------------
// A sample nick per script, as universal character names so the source stays ASCII.
struct Script {
    const char* name;
    const wchar_t* text;
};
inline constexpr Script kScripts[] = {
    {"Latin", L"Player"},
    {"Cyrillic", L"\u0418\u0433\u0440\u043E\u043A"},
    {"Greek", L"\u03A0\u03B1\u03AF\u03BA\u03C4\u03B7\u03C2"},
    {"Arabic", L"\u0644\u0627\u0639\u0628"},
    {"Hebrew", L"\u05E9\u05D7\u05E7\u05DF"},
    {"Thai", L"\u0E1C\u0E39\u0E49\u0E40\u0E25\u0E48\u0E19"},
    {"CJK", L"\u73A9\u5BB6"},
    {"Hangul", L"\uD50C\uB808\uC774\uC5B4"},
    {"Kana", L"\u30D7\u30EC\u30A4\u30E4\u30FC"},
    {"Devanagari", L"\u0916\u093F\u0932\u093E\u0921\u093C\u0940"},
    {"Emoji", L"\U0001F642"},
};
inline constexpr int kRows = static_cast<int>(sizeof(kScripts) / sizeof(kScripts[0]));

// One cell: a text block of `px` in a SizeBox of `width`, added to `row`; `font` null keeps font_ui. The text block, or null.
void* AddCell(void* row, void* tree, float width, int px, const wchar_t* text, void* font);

// ---- the letters table (nameplate_probe_letters.cpp), under the letters arm's own rows -----------------------------------------
// A name and a line of text per language, in font_ui, font_terminal and Roboto: the picture says which letters come out as
// boxes and how the borrowed ones stand beside each font's own. Each judged line's twin of boxes goes to `twins`.
bool BuildLetters(void* vbox, void* tree, void* twins, void* twinTree, void* fontUi, void* terminal, void* roboto);
bool LettersDrawn();    // every cell and twin reports a drawn size
// A cell's drawn size; false when it cannot be read or is empty.
bool DrawnSize(void* cell, ue_wrap::FVector2D& out);
// What the judged lines of both tables say.
struct LettersRead {
    const char* unread = nullptr;     // the first line with a size that cannot be read
    const char* plain = nullptr;      // the first judged line as wide as its twin, and the font it is in
    const char* plainFont = nullptr;
    int judged = 0;                   // the lines that have a twin and were compared
    int boxed = 0;                    // those as wide as their twin
};
// One line in one font: its drawn size to the log and, when it has a `twin`, the twin's and the comparison.
void JudgeLine(LettersRead& read, const char* line, const char* font, void* cell, void* twin);
void SayLetters(LettersRead& read);   // JudgeLine over the letters table
// The dark backdrop of a panel: a Border is born white, as the sample text is.
bool DarkBackdrop(void* border);

// ---- the widgets (nameplate_probe_plates.cpp) -----------------------------------------------------------------------------------
// One plate's parts: a UserWidget whose tree is Border { VerticalBox { TextBlock nick, SizeBox { ProgressBar } } }.
struct PlateParts {
    void* root = nullptr;
    void* nick = nullptr;
};

// Builds the plate under `outer` (a persistent object, the GameInstance or an anchor actor). `fontPx` is the nick's size,
// `barW` x `barH` the health bar's, in Slate units.
bool BuildPlate(void* outer, int fontPx, float barW, float barH, PlateParts& out);

// Screen space: the plate on the viewport, input-transparent, pivoted at its bottom centre. Where it stands is
// ue_wrap::umg::SetPositionInViewport.
bool ShowOnViewport(void* root);

// World space: an anchor actor with one UWidgetComponent that holds a plate.
struct WorldPlate {
    ue_wrap::CachedObjRef anchor;
    ue_wrap::CachedObjRef comp;
};
// The recipe the first native plate was verified on: the component added deferred, blend and sidedness written before it
// registers, the draw workarounds after (tick enabled, a render update and a redraw requested, manual redraw off, no redraw
// interval). `extras` then applies that many steps of the ladder of further draw conditions, in order: 1 the component ticks
// off-screen, 2 it draws at a fixed size instead of its widget's desired size.
constexpr int kExtraSteps = 2;
bool BuildWorldPlate(const ue_wrap::FVector& at, float yawDeg, int extras, WorldPlate& out);
struct RenderState {
    bool readable = false;      // the component's RenderTarget property was found and read
    void* target = nullptr;     // its render target; null until the component has drawn
    void* material = nullptr;   // the material instance it draws the target with
    int blend = -1;             // its BlendMode (0 opaque, 1 masked, 2 transparent), -1 unread
    int drawW = -1, drawH = -1; // its DrawSize, -1 unread
    int atDesired = -1;         // bDrawAtDesiredSize, -1 unread
    int offscreen = -1;         // TickWhenOffscreen, -1 unread
};
RenderState ReadRender(void* comp);
// The state as one log fragment: `RenderTarget=NULL MaterialInstance=set BlendMode=2 DrawSize=0x0 ...`.
void FormatRender(const RenderState& s, char* out, size_t size);
void DestroyWorldPlate(WorldPlate& p);

}  // namespace coop::dev::nameplate_probe::detail
