// coop/skin_import/skin_import_selftest.cpp -- the boot selftest of skin import (RunSelftest in skin_import.h says what
// it holds). No file is read or written: the skin file is made of the converter's formula model.

#include "coop/skin_import/skin_import.h"

#include "file_stem.h"

#include "coop/skin_convert/formula_model.h"
#include "coop/skin_file/skin_file.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>
#include <vector>

namespace coop::skin_import {
namespace {

struct StemCase {
    std::wstring title;
    std::wstring stem;
};

std::vector<StemCase> StemCases() {
    return {
        {L"\u041f\u0440\u0438\u0432\u0435\u0442 \u043c\u0438\u0440", L"\u041f\u0440\u0438\u0432\u0435\u0442 \u043c\u0438\u0440"},
        {L"\u4e2d\u6587\u76ae\u80a4", L"\u4e2d\u6587\u76ae\u80a4"},
        {L"..\\..\\x", L"x"},
        {L"CON", L"_CON"},
        {L"con ", L"_con"},
        {L"COM1", L"_COM1"},
        {L"com\u00b9", L"_com\u00b9"},
        {std::wstring(200, L'a'), std::wstring(60, L'a')},
        {std::wstring(59, L'a') + L" b", std::wstring(59, L'a')},
        {L"\U0001F600smile", L"smile"},
        {L"...", L"skin"},
        {L"", L"skin"},
        {L"a.mvskin", L"amvskin"},
        {L"ab\u200fcd", L"abcd"},
        {L"  two   spaces  ", L"two spaces"},
    };
}

// `file` with its title replaced passes the check, holds that title, and nothing but the title and its length moved.
bool Retitled(const std::vector<uint8_t>& file, const std::string& title) {
    std::vector<uint8_t> copy = file;
    if (!coop::skin_file::Retitle(copy, title)) return false;
    coop::skin_file::Skin skin;
    if (coop::skin_file::Check(copy.data(), copy.size(), skin) != coop::skin_file::Refusal::None || skin.title != title)
        return false;
    const size_t before = file[7];
    return copy.size() == file.size() - before + title.size() &&
           std::vector<uint8_t>(copy.begin(), copy.begin() + 7) == std::vector<uint8_t>(file.begin(), file.begin() + 7) &&
           std::vector<uint8_t>(copy.begin() + 8 + title.size(), copy.end()) ==
               std::vector<uint8_t>(file.begin() + 8 + before, file.end());
}

// A title the file cannot hold leaves the bytes as they were.
bool Kept(const std::vector<uint8_t>& file, const std::string& title) {
    std::vector<uint8_t> copy = file;
    return !coop::skin_file::Retitle(copy, title) && copy == file;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const std::string& what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };
        const std::vector<StemCase> cases = StemCases();
        for (size_t i = 0; i < cases.size(); ++i)
            expect(FileStem(coop::text::ToUtf8(cases[i].title)) == cases[i].stem,
                   "the file name of title case " + std::to_string(i + 1));

        expect(TitleOfModel(L"C:\\models\\Some one.mdl") == "Some one", "the first title of a model");

        const coop::skin_convert::FormulaModel model = coop::skin_convert::MakeFormulaModel(false);
        coop::skin_convert::Options options;
        options.title = "Selftest";
        coop::skin_convert::Result made;
        const auto why = coop::skin_convert::Convert(model.model.data(), model.model.size(), nullptr, 0, options, made);
        expect(why == coop::skin_convert::Refusal::None, "the formula model made no skin file");
        if (why == coop::skin_convert::Refusal::None) {
            expect(Retitled(made.file, "a title longer than the one it had"), "a longer title");
            expect(Retitled(made.file, "x"), "a shorter title");
            expect(Retitled(made.file, std::string(48, 't')), "a title of 48 bytes");
            expect(Kept(made.file, std::string(49, 't')), "a title of 49 bytes");
            expect(Kept(made.file, ""), "an empty title");
        }

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("skin_import selftest: ALL PASS (%d checks)", total);
        else UE_LOGE("skin_import selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace coop::skin_import
