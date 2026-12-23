// coop/dev/nameplate_probe_letters.cpp -- the fallback arm's second table (see nameplate_probe_detail.h): a name and a line of
// text per language, in font_ui, in the run-time font over it and in font_terminal.

#include "nameplate_probe_detail.h"

#include "ui/native_screen.h"

#include "ue_wrap/engine/umg_build.h"

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;

// The line's width in the run-time font against font_ui: the same (font_ui draws it whole from its own faces), another (font_ui
// draws boxes, wider than a letter), or not judged (Latvian is whole in both, its a with a macron from another face in each).
enum class Want { Same, Other, Unjudged };
struct Line {
    const char* name;
    const wchar_t* text;
    Want want;
};
constexpr Line kLines[] = {
    {"Russian", L"\u0421\u0435\u043C\u0451\u043D: \u0443\u0436\u0435 \u0438\u0434\u0443", Want::Same},
    {"Czech", L"Ji\u0159\u00ED: u\u017E b\u011B\u017E\u00EDm", Want::Same},
    {"Polish", L"\u017B\u00F3\u0142\u0107: id\u0119, cze\u015B\u0107", Want::Other},
    {"Turkish", L"\u015Eo\u011Fan \u0130\u015F: de\u011Fil", Want::Other},
    {"Hungarian", L"Gy\u0151z\u0151: \u0151r\u00FClt id\u0151", Want::Other},
    {"Romanian", L"\u0218tefan: \u00EEn baz\u0103", Want::Other},
    {"Latvian", L"J\u0101nis: n\u0101ku, \u0161eit", Want::Unjudged},
    {"Vietnamese", L"Tr\u1EA7n \u0110\u1EE9c: \u0111ang \u0111\u1EBFn", Want::Other},
    {"Ukrainian", L"\u0407\u0436\u0430\u043A \u0404\u0432\u0433\u0435\u043D: \u0491\u0430\u043D\u043E\u043A", Want::Other},
    {"Belarusian", L"\u040E\u043B\u0430\u0434\u0437\u0456\u043C\u0456\u0440: \u044F \u045E\u0436\u043E", Want::Other},
    {"Kazakh", L"\u04D8\u043B\u0438\u044F \u049A\u0430\u043D\u0430\u0442: \u043C\u0435\u043D", Want::Other},
    {"Serbian", L"\u0402\u043E\u0440\u0452\u0435 \u0409\u0443\u0431\u0438\u045B: \u0447\u0435\u043A\u0430\u0458", Want::Other},
    {"Armenian", L"\u0531\u0580\u0574\u0565\u0576: \u0563\u0561\u056C\u056B\u057D \u0565\u0574", Want::Other},
    {"Georgian", L"\u10D2\u10D8\u10DD\u10E0\u10D2\u10D8: \u10DB\u10DD\u10D5\u10D3\u10D8\u10D5\u10D0\u10E0", Want::Other},
    {"Signs", L"5 \u20BD 6 \u20B4 7 \u20BA 8 \u20AC", Want::Other},
    // One word twice: whole letters, then the same as base letters and marks (or the jamo of a Hangul syllable).
    {"whole", L"\u00E9 \u017C \u0451 \uD55C\uAE00", Want::Unjudged},
    {"marks", L"e\u0301 z\u0307 \u0435\u0308 \u1112\u1161\u11AB\u1100\u1173\u11AF", Want::Unjudged},
};
constexpr int kLineCount = static_cast<int>(sizeof(kLines) / sizeof(kLines[0]));
constexpr int kColumns = 3;
constexpr const char* kColumn[kColumns] = {"font_ui", "runtime", "font_terminal"};

constexpr int kSamplePx = 22, kLabelPx = 14;   // large enough for a mark over a letter to be read off a small window's shot
constexpr float kLabelW = 100.f, kSampleW = 430.f;

void* g_cell[kLineCount][kColumns] = {};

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

bool BuildLetters(void* vbox, void* tree, void* fontUi, void* runtime, void* terminal) {
    static const wchar_t* const kHeader[kColumns] = {L"font_ui", L"run-time", L"font_terminal"};
    void* const plain[kColumns] = {fontUi, fontUi, fontUi};
    void* const fonts[kColumns] = {fontUi, runtime, terminal};
    if (!AddRow(vbox, tree, "language", kHeader, fontUi, plain, nullptr)) return false;
    for (int i = 0; i < kLineCount; ++i) {
        const wchar_t* const texts[kColumns] = {kLines[i].text, kLines[i].text, kLines[i].text};
        if (!AddRow(vbox, tree, kLines[i].name, texts, fontUi, fonts, g_cell[i])) return false;
    }
    return true;
}

bool LettersDrawn() {
    for (const auto& row : g_cell)
        for (void* const cell : row) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(cell, sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
        }
    return true;
}

const char* SayLetters() {
    const char* wrong = nullptr;
    for (int i = 0; i < kLineCount; ++i) {
        float w[kColumns] = {};
        for (int f = 0; f < kColumns; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz)) sz = {};
            w[f] = sz.X;
            Fact("letters row %d language=%s font=%s drawn=%.0fx%.0f", i, kLines[i].name, kColumn[f], static_cast<double>(sz.X),
                 static_cast<double>(sz.Y));
        }
        const bool same = w[1] == w[0];
        const bool right = kLines[i].want == Want::Unjudged || same == (kLines[i].want == Want::Same);
        if (!right && !wrong) wrong = kLines[i].name;
    }
    return wrong;
}

}  // namespace coop::dev::nameplate_probe::detail
