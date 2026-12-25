// coop/comms/chat_words_selftest.cpp -- the selftest of the words of coop/comms/chat_words.h: the cut a long channel name
// takes in the bar's label (with a byte count in place of the widget's measure), the sentences a table is said in and what a
// refusal says. It looks for what no language changes: a number, a sign, a name, a length.

#include "coop/comms/chat_words.h"

#include "ue_wrap/core/log.h"

#include <cstddef>
#include <string>

namespace coop::chat_words {

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-words selftest FAIL: %s", what);
    };
    const auto within = [](size_t bytes) {
        return [bytes](const std::string& name) { return name.size() <= bytes; };
    };

    check(CutName("Friends", within(7)) == "Friends", "a name that fits stays whole");
    check(CutName("Friends", within(6)) == "Fri...", "a longer one keeps the longest start that fits");
    check(CutName("Friends", within(3)) == "...", "nothing of the name fits beside the dots");
    check(CutName("Friends", within(0)) == "...", "not even the dots fit");
    // Three letters of two bytes each: a cut never splits one.
    const std::string three = "\u0434\u043E\u043C";
    check(CutName(three, within(5)) == "\u0434...", "a character of two bytes goes whole");

    using coop::chat_channels::Preset;
    using coop::chat_channels::Table;
    using coop::chat_channels::Why;
    const Table play = coop::chat_channels::RowsOf(Preset::RolePlay);
    const auto says = [](const std::string& sentence, const std::string& part) {
        return sentence.find(part) != std::string::npos;
    };
    check(Sentences(play).size() == play.rows.size(), "one sentence a channel");
    check(Sentence(play, play.rows.size()).empty(), "no sentence past the last channel");
    check(says(Sentence(play, 0), "15"), "the main channel's metres are said");
    check(says(Sentence(play, 1), "!"), "the sign that reaches a channel is said");
    check(says(Sentence(play, 2), Name(play.rows[2])), "a channel's own tab is said by its name");
    Table both = play;
    both.rows[1].tab = true;
    check(says(Sentence(both, 1), "!") && says(Sentence(both, 1), Name(both.rows[1])), "a sign and a tab are both said");
    Table loud = play;
    loud.rows[2].overhead = true;
    check(Sentence(play, 2).size() > Sentence(loud, 2).size(), "words that do not show over the head are said so");

    check(RefusalText({}).empty(), "a table the check takes has nothing to say");
    check(says(RefusalText({3, Why::NameTwice}), "3"), "a refusal names its channel");
    check(RefusalText({2, Why::BadSign}) == RefusalText({2, Why::MainTab}),
          "the faults the editor cannot make share one sentence");
    check(RefusalText({2, Why::NoName}) != RefusalText({2, Why::Unwritable}), "the others do not");

    const std::string names[] = {PresetName(Preset::OneForEveryone), PresetName(Preset::NearbyAndEveryone),
                                 PresetName(Preset::RolePlay), PresetName(Preset::RussianAndEnglish),
                                 PresetName(Preset::Own)};
    bool apart = true;
    for (size_t i = 0; i < 5; ++i)
        for (size_t j = 0; j < i; ++j) apart = apart && !names[i].empty() && names[i] != names[j];
    check(apart, "each preset has a name of its own");

    if (pass == total) {
        UE_LOGI("chat-words selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-words selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_words
