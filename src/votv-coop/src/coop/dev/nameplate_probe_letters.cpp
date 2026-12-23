// coop/dev/nameplate_probe_letters.cpp -- the letters arm's second table (see nameplate_probe_detail.h): a name and a line of
// text per language, in font_ui, font_terminal and Roboto, and each judged line's twin of boxes.

#include "nameplate_probe_detail.h"

#include "ui/native_screen.h"

#include "ue_wrap/engine/umg_build.h"

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;

// A line and its twin: the same text with the box the engine draws (U+FFFD) for every letter font_ui and the engine's
// fallback face behind it lack, read off the faces' cmaps. A line with no twin is not judged and only stands in the picture:
// Russian, Czech and Latvian have no such letter, and the last four are for the eye.
struct Line {
    const char* name;
    const wchar_t* text;
    const wchar_t* twin;
};
constexpr Line kLines[] = {
    {"Russian", L"\u0421\u0435\u043C\u0451\u043D: \u0443\u0436\u0435 \u0438\u0434\u0443", nullptr},
    {"Czech", L"Ji\u0159\u00ED: u\u017E b\u011B\u017E\u00EDm", nullptr},
    {"Polish", L"\u017B\u00F3\u0142\u0107: id\u0119, cze\u015B\u0107",
     L"\uFFFD\u00F3\u0142\uFFFD: id\uFFFD, cze\uFFFD\uFFFD"},
    {"Turkish", L"\u015Eo\u011Fan \u0130\u015F: de\u011Fil", L"\uFFFDo\uFFFDan \uFFFD\uFFFD: de\uFFFDil"},
    {"Hungarian", L"Gy\u0151z\u0151: \u0151r\u00FClt id\u0151", L"Gy\uFFFDz\uFFFD: \uFFFDr\u00FClt id\uFFFD"},
    {"Romanian", L"\u0218tefan: \u00EEn baz\u0103", L"\uFFFDtefan: \u00EEn baz\uFFFD"},
    {"Latvian", L"J\u0101nis: n\u0101ku, \u0161eit", nullptr},
    {"Vietnamese", L"Tr\u1EA7n \u0110\u1EE9c: \u0111ang \u0111\u1EBFn",
     L"Tr\uFFFDn \uFFFD\uFFFDc: \u0111ang \u0111\uFFFDn"},
    {"Ukrainian", L"\u0407\u0436\u0430\u043A \u0404\u0432\u0433\u0435\u043D: \u0491\u0430\u043D\u043E\u043A",
     L"\uFFFD\u0436\u0430\u043A \uFFFD\u0432\u0433\u0435\u043D: \uFFFD\u0430\u043D\u043E\u043A"},
    {"Belarusian", L"\u040E\u043B\u0430\u0434\u0437\u0456\u043C\u0456\u0440: \u044F \u045E\u0436\u043E",
     L"\uFFFD\u043B\u0430\u0434\u0437\uFFFD\u043C\uFFFD\u0440: \u044F \uFFFD\u0436\u043E"},
    {"Kazakh", L"\u04D8\u043B\u0438\u044F \u049A\u0430\u043D\u0430\u0442: \u043C\u0435\u043D",
     L"\uFFFD\u043B\u0438\u044F \uFFFD\u0430\u043D\u0430\u0442: \u043C\u0435\u043D"},
    {"Serbian", L"\u0402\u043E\u0440\u0452\u0435 \u0409\u0443\u0431\u0438\u045B: \u0447\u0435\u043A\u0430\u0458",
     L"\uFFFD\u043E\u0440\uFFFD\u0435 \uFFFD\u0443\u0431\u0438\uFFFD: \u0447\u0435\u043A\u0430\uFFFD"},
    {"Armenian", L"\u0531\u0580\u0574\u0565\u0576: \u0563\u0561\u056C\u056B\u057D \u0565\u0574",
     L"\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD: \uFFFD\uFFFD\uFFFD\uFFFD\uFFFD \uFFFD\uFFFD"},
    {"Georgian", L"\u10D2\u10D8\u10DD\u10E0\u10D2\u10D8: \u10DB\u10DD\u10D5\u10D3\u10D8\u10D5\u10D0\u10E0",
     L"\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD: \uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD"},
    {"Signs", L"5 \u20BD 6 \u20B4 7 \u20BA 8 \u20AC", L"5 \uFFFD 6 \u20B4 7 \uFFFD 8 \u20AC"},
    // One word twice: whole letters, then the same as base letters and marks (or the jamo of a Hangul syllable).
    {"whole", L"\u00E9 \u017C \u0451 \uD55C\uAE00", nullptr},
    {"marks", L"e\u0301 z\u0307 \u0435\u0308 \u1112\u1161\u11AB\u1100\u1173\u11AF", nullptr},
    {"Marks", L"\u2605 \u266A \u2713 \u263A \u2665 \u2192", nullptr},
    {"Terminal", L"\u0398\u03A9\u03B8 \u0456\u0457 \u0105\u0107", nullptr},
};
constexpr int kLineCount = static_cast<int>(sizeof(kLines) / sizeof(kLines[0]));
constexpr int kColumns = 3;
constexpr const char* kColumn[kColumns] = {"font_ui", "font_terminal", "Roboto"};

constexpr int kSamplePx = 22, kLabelPx = 14;   // large enough for a mark over a letter to be read off a small window's shot
constexpr float kLabelW = 100.f, kSampleW = 430.f;

void* g_cell[kLineCount][kColumns] = {};
void* g_twin[kLineCount] = {};   // null for a line with no twin

bool AddRow(void* vbox, void* tree, const char* label, const wchar_t* const (&texts)[kColumns], void* labelFont,
            void* const (&fonts)[kColumns], void** outCells) {
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    wchar_t name[32] = {};
    for (int c = 0; c < 31 && label[c]; ++c) name[c] = static_cast<wchar_t>(label[c]);
    if (!row || !AddCell(row, tree, kLabelW, kLabelPx, name, labelFont)) return false;
    for (int f = 0; f < kColumns; ++f) {
        void* const cell = AddCell(row, tree, kSampleW, kSamplePx, texts[f], fonts[f]);
        if (!cell) return false;
        if (outCells) outCells[f] = cell;
    }
    return U::AddChild(vbox, row);
}

}  // namespace

bool BuildLetters(void* vbox, void* tree, void* twins, void* twinTree, void* fontUi, void* terminal, void* roboto) {
    static const wchar_t* const kHeader[kColumns] = {L"font_ui", L"font_terminal", L"Roboto"};
    void* const plain[kColumns] = {fontUi, fontUi, fontUi};
    void* const fonts[kColumns] = {fontUi, terminal, roboto};
    if (!AddRow(vbox, tree, "language", kHeader, fontUi, plain, nullptr)) return false;
    for (int i = 0; i < kLineCount; ++i) {
        const wchar_t* const texts[kColumns] = {kLines[i].text, kLines[i].text, kLines[i].text};
        if (!AddRow(vbox, tree, kLines[i].name, texts, fontUi, fonts, g_cell[i])) return false;
        g_twin[i] = nullptr;
        if (!kLines[i].twin) continue;
        g_twin[i] = AddCell(twins, twinTree, kSampleW, kSamplePx, kLines[i].twin, fontUi);
        if (!g_twin[i]) return false;
    }
    return true;
}

bool DrawnSize(void* cell, ue_wrap::FVector2D& out) {
    return U::WidgetDesiredSize(cell, out) && out.X > 0.f && out.Y > 0.f;
}

bool LettersDrawn() {
    ue_wrap::FVector2D sz{};
    for (int i = 0; i < kLineCount; ++i) {
        for (void* const cell : g_cell[i])
            if (!DrawnSize(cell, sz)) return false;
        if (g_twin[i] && !DrawnSize(g_twin[i], sz)) return false;
    }
    return true;
}

void JudgeLine(LettersRead& read, const char* line, const char* font, void* cell, void* twin) {
    ue_wrap::FVector2D sz{}, boxes{};
    if (!DrawnSize(cell, sz) || (twin && !DrawnSize(twin, boxes))) {
        Fact("letters line=%s font=%s drawn=unread", line, font);
        if (!read.unread) read.unread = line;
        return;
    }
    if (!twin) {
        Fact("letters line=%s font=%s drawn=%.0fx%.0f", line, font, static_cast<double>(sz.X), static_cast<double>(sz.Y));
        return;
    }
    Fact("letters line=%s font=%s drawn=%.0fx%.0f with boxes=%.0fx%.0f", line, font, static_cast<double>(sz.X),
         static_cast<double>(sz.Y), static_cast<double>(boxes.X), static_cast<double>(boxes.Y));
    ++read.judged;
    if (sz.X != boxes.X) return;
    ++read.boxed;
    if (read.plain) return;
    read.plain = line;
    read.plainFont = font;
}

void SayLetters(LettersRead& read) {
    for (int i = 0; i < kLineCount; ++i)
        for (int f = 0; f < kColumns; ++f)
            JudgeLine(read, kLines[i].name, kColumn[f], g_cell[i][f], f == 0 ? g_twin[i] : nullptr);
}

}  // namespace coop::dev::nameplate_probe::detail
