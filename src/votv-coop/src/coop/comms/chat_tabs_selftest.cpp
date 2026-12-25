// coop/comms/chat_tabs_selftest.cpp -- the selftest of the chat's tabs (coop/comms/chat_tabs.h): which lines stand
// where, the unread counts, and what goes on when the table changes. A drill meets only a few of the changes.

#include "coop/comms/chat_tabs.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::chat_tabs {

bool RunSelftest() {
    using coop::chat_channels::Channel;
    using coop::chat_channels::Table;
    using coop::chat_channels::Word;

    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-tabs selftest FAIL: %s", what);
    };

    const Channel everyone{.id = 1, .word = Word::Everyone};
    const Channel nearby{.id = 2, .word = Word::Nearby, .metres = 15};
    const Channel bySign{.id = 1, .word = Word::Everyone, .sign = '!'};
    const Channel ooc{.id = 3, .word = Word::OutOfCharacter, .tab = true};
    const Table one{{everyone}};
    const Table play{{nearby, bySign, ooc}};

    {
        Model m;
        m.Follow(one);
        m.Born(1);
        m.Born(9);
        check(m.Count() == 1 && !m.Drawn() && m.Open() == 1 && m.TabOf(9) == 1 && m.Unread(1) == 0,
              "one tab is not drawn and counts nothing");
        check(m.Follow(play).empty() && m.Open() == 2, "after one tab the main one is open");
    }
    Model m;
    m.Follow(play);
    check(m.Count() == 2 && m.Drawn() && m.Id(0) == 2 && m.Id(1) == 3 && m.Open() == 2,
          "the main row and each row with a tab make the tabs, the main one open");
    check(m.TabOf(1) == 2 && m.TabOf(3) == 3 && m.TabOf(9) == 2 && m.TabOf(0) == 2,
          "a line stands in its channel's tab, else in the main one");
    m.Born(3);
    check(m.Unread(3) == 1 && m.Unread(2) == 0, "a line born with the bar shut is unread");
    m.SetBarOpen(true);
    m.Born(3);
    m.Born(1);
    check(m.Unread(3) == 2 && m.Unread(2) == 0, "with the bar up a line of the open tab is read, one of another is not");
    m.Next();
    check(m.Open() == 3 && m.Unread(3) == 0, "the next tab opens, and nothing in it is unread");
    m.Born(1);
    check(m.Unread(2) == 1, "a line of a channel without a tab counts in the main one");
    m.Next();
    check(m.Open() == 2 && m.Unread(2) == 0, "after the last tab comes the main one");
    m.SetOpen(9);
    check(m.Open() == 2, "no tab opens that the table lacks");
    m.SetOpen(3);
    m.SetBarOpen(false);
    m.Born(3);
    check(m.Unread(3) == 1, "with the bar shut the open tab counts too");
    check(m.Follow(play).empty() && m.Open() == 3 && m.Unread(3) == 1, "the same table carries all");

    {
        Table renamed = play;
        renamed.rows[2].word = Word::None;
        renamed.rows[2].name = "Side talk";
        Model r = m;
        check(r.Follow(renamed).empty() && r.Open() == 3 && r.Unread(3) == 1, "a new name on an id is the same tab");
    }
    {
        Table moved = play;
        moved.rows[2] = {.id = 7, .name = "out of CHARACTER", .tab = true};
        Model r = m;
        const std::vector<Rename> lines = r.Follow(moved);
        check(r.Open() == 7 && r.Unread(7) == 1 && lines.size() == 1 && lines[0].from == 3 && lines[0].to == 7,
              "a new id with the old name is the successor");
    }
    {
        Table gone = play;
        gone.rows[2] = {.id = 8, .name = "Elsewhere", .tab = true};
        Model r = m;
        check(r.Follow(gone).empty() && r.Open() == 2 && r.Unread(8) == 0, "a tab with no successor goes");
    }
    {
        // "Farm" goes and "Side" takes its name under its own id: the id is the claim, so "Farm" has no successor.
        const Table two{{nearby, {.id = 3, .name = "Farm", .tab = true}, {.id = 4, .name = "Side", .tab = true}}};
        const Table left{{nearby, {.id = 4, .name = "Farm", .tab = true}}};
        Model r;
        r.Follow(two);
        r.SetOpen(3);
        r.Born(4);
        check(r.Follow(left).empty() && r.Open() == 2 && r.Unread(4) == 1,
              "a row another tab has by id is no successor by name");
    }
    {
        Table untabbed = play;
        untabbed.rows[2] = {.id = 3, .word = Word::OutOfCharacter, .sign = '#'};
        Model r = m;
        check(r.Follow(untabbed).empty() && !r.Drawn() && r.Open() == 2 && r.Unread(2) == 0 && r.Unread(3) == 0,
              "a successor without a tab leaves the main tab open and counts nothing");
    }
    {
        Table further = play;
        further.rows[0] = {.id = 5, .word = Word::Nearby, .metres = 20};
        Model r = m;
        r.SetOpen(2);
        r.Born(1);
        const std::vector<Rename> lines = r.Follow(further);
        check(r.Open() == 5 && r.Unread(5) == 1 && lines.size() == 1 && lines[0].from == 2 && lines[0].to == 5,
              "the main tab goes on under a new main row of its name");
    }

    if (pass == total) {
        UE_LOGI("chat-tabs selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-tabs selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_tabs
