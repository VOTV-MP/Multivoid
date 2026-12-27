// ui/skins_screen/catalog_filter.cpp -- see ui/skins_screen/catalog_filter.h.

#include "ui/skins_screen/catalog_filter.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace ui::catalog_filter {
namespace {

namespace MC = coop::model_catalog;

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// The search's words, lower-cased.
std::vector<std::string> Words(const std::string& search) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : search) {
        if (c != ' ' && c != '\t') {
            word += Lower(c);
            continue;
        }
        if (!word.empty()) words.push_back(std::move(word));
        word.clear();
    }
    if (!word.empty()) words.push_back(std::move(word));
    return words;
}

// Whether `name` holds `word`, which is already lower-cased.
bool Holds(const std::string& name, const std::string& word) {
    return std::search(name.begin(), name.end(), word.begin(), word.end(),
                       [](char a, char b) { return Lower(a) == b; }) != name.end();
}

MC::Entry Named(const std::string& name, bool adult) { return {name, 1, 1, 1, adult}; }

// The names that `search` shows of `list`, joined by '|'.
std::string Shown(const MC::List& list, const char* search, bool showAdult) {
    std::string out;
    for (const uint32_t i : Indices(list, search, showAdult)) out += list[i].name + '|';
    return out;
}

}  // namespace

std::vector<uint32_t> Indices(const MC::List& list, const std::string& search, bool showAdult) {
    const std::vector<std::string> words = Words(search);
    std::vector<uint32_t> out;
    out.reserve(list.size());
    for (size_t i = 0; i < list.size(); ++i) {
        const MC::Entry& e = list[i];
        if (e.adult && !showAdult) continue;
        const bool all = std::all_of(words.begin(), words.end(), [&](const std::string& w) { return Holds(e.name, w); });
        if (all) out.push_back(static_cast<uint32_t>(i));
    }
    return out;
}

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](const std::string& got, const char* want, const char* what) {
            ++total;
            if (got == want) ++pass;
            else if (firstFail.empty()) firstFail = std::string(what) + ": got " + got;
        };
        const MC::List list = {Named("Cat_Orange", false), Named("a b$@[!=x", false), Named("blackcat", false),
                               Named("cat_black", false), Named("kerfur", false), Named("night_cat", true)};
        expect(Shown(list, "", false), "Cat_Orange|a b$@[!=x|blackcat|cat_black|kerfur|", "no words, adult hidden");
        expect(Shown(list, "", true), "Cat_Orange|a b$@[!=x|blackcat|cat_black|kerfur|night_cat|", "no words, adult shown");
        expect(Shown(list, "cat", false), "Cat_Orange|blackcat|cat_black|", "one word");
        expect(Shown(list, "CAT", true), "Cat_Orange|blackcat|cat_black|night_cat|", "case ignored");
        expect(Shown(list, "  black   cat ", false), "blackcat|cat_black|", "every word, in any order");
        expect(Shown(list, "cat orange", false), "Cat_Orange|", "a name's case ignored");
        expect(Shown(list, "$@[", false), "a b$@[!=x|", "signs are letters like any");
        expect(Shown(list, "cat zzz", false), "", "a word no name holds");
        expect(Shown(list, "night", false), "", "an adult one is hidden from a search too");

        MC::List many;
        many.reserve(16000);
        for (int i = 0; i < 16000; ++i) {
            char name[40];
            std::snprintf(name, sizeof(name), "model_%05d_%s", i, i % 2 ? "cat_v1sc" : "soldier");
            many.push_back(Named(name, i % 20 == 0));
        }
        const auto start = std::chrono::steady_clock::now();
        const size_t found = Indices(many, "cat v1", false).size();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        expect(std::to_string(found), "8000", "16000 names");
        UE_LOGI("catalog_filter selftest: a search over 16000 names took %.3f ms (goal under 2 ms)", ms);

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("catalog_filter selftest: %d/%d PASS", pass, total);
        else UE_LOGE("catalog_filter selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace ui::catalog_filter
