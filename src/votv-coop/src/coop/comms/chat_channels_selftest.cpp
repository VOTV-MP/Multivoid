// coop/comms/chat_channels_selftest.cpp -- the selftest of the channel table (coop/comms/chat_channels.h): each refusal
// by its row, the presets, and the ids. In memory, on made-up rows.
//
// Red arm: the dev row selftest_break_chat_channels makes Check answer yes to every table, so the refusal cases fail.

#include "coop/comms/chat_channels.h"

#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::chat_channels {
namespace {

Channel Named(const char* name, char sign = 0, bool tab = true) {
    return {0, Word::None, name, 0, sign, tab, true};
}

// A main channel and one more, the shape most cases bend.
Table Two(Channel second) {
    Table t = RowsOf(Preset::OneForEveryone);
    t.rows.push_back(std::move(second));
    return t;
}

std::vector<uint16_t> Ids(const Table& t) {
    std::vector<uint16_t> ids;
    for (const Channel& c : t.rows) ids.push_back(c.id);
    return ids;
}

}  // namespace

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-channels selftest FAIL: %s", what);
    };
    auto refused = [](const Table& t, int row, Why why) {
        const Refusal r = Check(t);
        return r.row == row && r.why == why;
    };

    for (const Preset p : {Preset::OneForEveryone, Preset::NearbyAndEveryone, Preset::RolePlay,
                           Preset::RussianAndEnglish})
        check(Check(RowsOf(p)).ok(), "a preset passes the check");
    check(RowsOf(Preset::Own).rows.empty(), "the host's own preset has no rows of its own");
    for (const Preset p : {Preset::OneForEveryone, Preset::NearbyAndEveryone, Preset::RolePlay,
                           Preset::RussianAndEnglish})
        check(PresetOf(RowsOf(p)) == p, "a preset's rows are that preset's");
    {
        Table numbered = RowsOf(Preset::RolePlay);
        uint16_t n = 1;
        Renumber(Table{}, numbered, n);
        check(PresetOf(numbered) == Preset::RolePlay, "ids do not tell a table from its preset");
        numbered.rows[0].metres += 1;
        check(PresetOf(numbered) == Preset::Own, "a changed row makes the table the host's own");
        check(!SameRows(RowsOf(Preset::OneForEveryone), Table{}), "a table of one row is not an empty one");
    }

    check(refused(Table{}, 0, Why::NoRows), "an empty table is refused");
    {
        Table t = RowsOf(Preset::OneForEveryone);
        for (const char* n : {"b", "c", "d", "e", "f"}) t.rows.push_back(Named(n));
        check(Check(t).ok(), "six channels pass");
        t.rows.push_back(Named("g"));
        check(refused(t, 7, Why::TooManyRows), "a seventh channel is refused");
    }
    check(refused(Two(Named("")), 2, Why::NoName), "a row with neither a word nor a name is refused");
    {
        Channel both = Named("x");
        both.word = Word::Nearby;
        check(refused(Two(both), 2, Why::WordAndName), "a row with a word and a name is refused");
        Channel unknown = Named("");
        unknown.word = static_cast<Word>(200);
        check(refused(Two(unknown), 2, Why::NoName), "a word the mod does not have is no name");
    }

    const std::string fifteen = "\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430\u0430";
    check(fifteen.size() == 30 && Check(Two(Named(fifteen.c_str()))).ok(), "fifteen Cyrillic letters fit");
    check(Check(Two(Named(std::string(30, 'a').c_str()))).ok(), "thirty bytes fit");
    check(refused(Two(Named(std::string(31, 'a').c_str())), 2, Why::NameTooLong), "thirty one bytes are refused");
    for (const char* n : {"a ", " a", "a  b", "a\tb", "a\xE2\x80\xAE" "b", "a\xFF", "   ", "\u00A0", "a\u3000",
                          "\u2003a"})
        check(refused(Two(Named(n)), 2, Why::NameUnclean), "an unclean name is refused");
    check(Check(Two(Named("a b"))).ok(), "one space inside a name passes");
    for (const char* n : {"a[", "]a", "<a", "a>", "a:b", "a/b"})
        check(refused(Two(Named(n)), 2, Why::NameBadChar), "a bracket, a colon or a slash is refused");

    {
        Table t = Two(Named("English"));
        t.rows.push_back(Named("ENGLISH"));
        check(refused(t, 3, Why::NameTwice), "two names alike but for case are refused");
    }
    check(refused(Two(Named("everyone")), 2, Why::NameTwice), "a name alike with a word's English is refused");
    {
        Table t = Two(Named("Ren\u00E9"));
        t.rows.push_back(Named("Rene\u0301"));
        check(refused(t, 3, Why::NameTwice), "a composed letter and the same letter with a loose accent are alike");
    }

    {
        Channel far = Named("x");
        far.metres = 1000;
        check(Check(Two(far)).ok(), "a thousand metres pass");
        far.metres = 1001;
        check(refused(Two(far), 2, Why::MetresTooFar), "a thousand and one metres are refused");
    }

    check(Check(Two(Named("x", '~', false))).ok(), "a sign with no tab passes");
    check(refused(Two(Named("x", '?', true)), 2, Why::BadSign), "a sign outside the list is refused");
    {
        Table t = Two(Named("x", '!', false));
        t.rows.push_back(Named("y", '!', false));
        check(refused(t, 3, Why::SignTwice), "two rows with one sign are refused");
    }
    check(refused(Two(Named("x", 0, false)), 2, Why::Unwritable), "a channel with no sign and no tab is refused");
    {
        Table t = RowsOf(Preset::OneForEveryone);
        t.rows[0].sign = '!';
        check(refused(t, 1, Why::MainSign), "a sign on the main channel is refused");
        t.rows[0].sign = 0;
        t.rows[0].tab = true;
        check(refused(t, 1, Why::MainTab), "a tab of its own on the main channel is refused");
    }

    // The ids, one history from the first table on.
    uint16_t next = 1;
    Table live = RowsOf(Preset::NearbyAndEveryone);
    check(Renumber(Table{}, live, next) && Ids(live) == std::vector<uint16_t>{1, 2} && next == 3,
          "the first table is numbered from 1");

    Table again = RowsOf(Preset::NearbyAndEveryone);
    check(Renumber(live, again, next) && Ids(again) == Ids(live) && next == 3,
          "the same rows without ids take the old ones");

    Table renamed = live;
    renamed.rows[1].word = Word::None;
    renamed.rows[1].name = "Shout";
    check(Renumber(live, renamed, next) && Ids(renamed) == std::vector<uint16_t>{1, 2} && next == 3,
          "a new name keeps the id");

    Table farther = renamed;
    farther.rows[0].metres = 30;
    check(Renumber(renamed, farther, next) && Ids(farther) == std::vector<uint16_t>{3, 2} && next == 4,
          "a change of who hears gives a new id");

    Table gone = farther;
    gone.rows.pop_back();
    check(Renumber(farther, gone, next) && Ids(gone) == std::vector<uint16_t>{3}, "a row left out loses its id");
    Table back = farther;
    back.rows[1].id = 0;
    check(Renumber(gone, back, next) && Ids(back) == std::vector<uint16_t>{3, 4} && next == 5,
          "a row brought back gets an id never given before");

    Table twice = back;
    twice.rows.push_back(back.rows[1]);
    check(Renumber(back, twice, next) && Ids(twice) == std::vector<uint16_t>{3, 4, 5},
          "an id carried twice stays with the first row");

    {
        Table before = Two(Named("a"));
        uint16_t n = 1;
        Renumber(Table{}, before, n);
        // A row without an id stands above the one that carries the alike row's id.
        Table after = before;
        Channel copy = after.rows[1];
        copy.id = 0;
        after.rows.insert(after.rows.begin() + 1, copy);
        check(Renumber(before, after, n) && Ids(after) == std::vector<uint16_t>{1, 3, 2},
              "a row without an id cannot take a carried one");
    }
    {
        uint16_t last = 65535;
        Table t = RowsOf(Preset::NearbyAndEveryone);
        check(!Renumber(Table{}, t, last) && last == 65535 && Ids(t) == std::vector<uint16_t>{0, 0},
              "with one id left a table of two new rows stays as it was");
        Table one = RowsOf(Preset::OneForEveryone);
        check(Renumber(Table{}, one, last) && Ids(one) == std::vector<uint16_t>{65535} && last == 0,
              "the last id is given once");
        Table more = RowsOf(Preset::OneForEveryone);
        check(!Renumber(Table{}, more, last) && last == 0, "after the last id none is given");
    }

    if (pass == total) {
        UE_LOGI("chat-channels selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-channels selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_channels
