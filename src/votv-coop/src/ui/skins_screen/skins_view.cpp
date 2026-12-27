// ui/skins_screen/skins_view.cpp -- see ui/skins_screen/skins_view.h.

#include "ui/skins_screen/skins_view.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <utility>

namespace ui::skins_view {
namespace {

namespace LB = coop::skin_file::library;
using coop::skins::Group;

bool SameName(const std::string& a, const std::string& b) { return ::_stricmp(a.c_str(), b.c_str()) == 0; }

Tile OfListed(const Listed& skin) {
    Tile t;
    t.name = skin.name;
    t.label = skin.label;
    return t;
}

Tile OfFile(const LB::Entry& e) {
    Tile t;
    t.name = e.name;
    t.label = e.title.empty() ? e.file : e.title;
    t.file = e.file;
    t.state = e.state;
    t.why = e.why;
    t.unread = e.unread;
    t.adult = e.adult;
    return t;
}

// A group's tiles, at least one, cut into rows, the first with its head.
void AddRows(std::vector<Row>& rows, Group group, const std::vector<Tile>& tiles) {
    for (size_t at = 0; at < tiles.size(); at += kTilesPerRow) {
        Row row;
        row.group = group;
        row.head = at == 0;
        row.tiles.assign(tiles.begin() + at, tiles.begin() + std::min(tiles.size(), at + kTilesPerRow));
        rows.push_back(std::move(row));
    }
}

}  // namespace

std::string KeyOf(const Tile& tile) {
    if (tile.kind == Kind::Add) return kAddKey;
    return tile.name.empty() ? "file:" + tile.file : tile.name;
}

std::vector<Row> Make(const std::vector<Listed>& skins, const std::vector<LB::Entry>& files, const std::string& worn,
                      bool moreFiles) {
    std::vector<Tile> own, scientists, game;
    for (const Listed& skin : skins) {
        std::vector<Tile>& into = skin.group == Group::Yours ? own : skin.group == Group::Scientists ? scientists : game;
        into.push_back(OfListed(skin));
    }
    std::vector<const LB::Entry*> ready;
    for (const LB::Entry& e : files)
        if (e.state == LB::State::Ready) ready.push_back(&e);
    std::stable_sort(ready.begin(), ready.end(), [](const LB::Entry* a, const LB::Entry* b) {
        return ::_stricmp(a->title.c_str(), b->title.c_str()) < 0;
    });
    for (const LB::Entry* e : ready) own.push_back(OfFile(*e));
    for (const LB::Entry& e : files)
        if (e.state != LB::State::Ready) own.push_back(OfFile(e));
    Tile add;
    add.kind = Kind::Add;
    own.push_back(std::move(add));
    if (!worn.empty())
        for (std::vector<Tile>* const group : {&own, &scientists, &game})
            for (Tile& t : *group)
                t.worn = t.kind == Kind::Skin && t.state == LB::State::Ready && SameName(t.name, worn);

    std::vector<Row> rows;
    AddRows(rows, Group::Yours, own);
    rows.back().more = moreFiles;
    if (!scientists.empty()) AddRows(rows, Group::Scientists, scientists);
    if (!game.empty()) AddRows(rows, Group::Game, game);
    return rows;
}

int RankOf(const std::vector<Row>& rows, const std::string& key) {
    if (key.empty()) return -1;
    for (size_t rank = 0; rank < rows.size(); ++rank)
        for (const Tile& t : rows[rank].tiles)
            if (SameName(KeyOf(t), key)) return static_cast<int>(rank);
    return -1;
}

const Tile* TileOf(const std::vector<Row>& rows, const std::string& key) {
    const int rank = RankOf(rows, key);
    if (rank < 0) return nullptr;
    for (const Tile& t : rows[static_cast<size_t>(rank)].tiles)
        if (SameName(KeyOf(t), key)) return &t;
    return nullptr;
}

const Tile* FirstSkin(const std::vector<Row>& rows) {
    for (const Row& row : rows)
        for (const Tile& t : row.tiles)
            if (t.kind == Kind::Skin) return &t;
    return nullptr;
}

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const char* what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };
        const std::vector<Listed> shipped{{"dr_kel", "Dr. Kel", Group::Game},
                                          {"walter_v1sc", "walter", Group::Scientists},
                                          {"kerfur_maid", "Maid", Group::Game}};
        const auto readyFile = [](int n) {
            LB::Entry e;
            e.name = "file-" + std::to_string(n);
            e.file = std::to_string(n) + ".mvskin";
            e.title = "t" + std::to_string(1000 + n);
            e.state = LB::State::Ready;
            return e;
        };
        const auto readyFiles = [&](int count) {
            std::vector<LB::Entry> files;
            for (int n = 0; n < count; ++n) files.push_back(readyFile(n));
            return files;
        };
        const auto wornMarks = [](const std::vector<Row>& rows) {
            int marks = 0;
            for (const Row& row : rows)
                for (const Tile& t : row.tiles) marks += t.worn ? 1 : 0;
            return marks;
        };

        const auto isAdd = [](const Row& row, size_t at) {
            return row.tiles.size() > at && row.tiles[at].kind == Kind::Add && KeyOf(row.tiles[at]) == kAddKey &&
                   !row.tiles[at].worn;
        };

        const std::vector<Row> none = Make(shipped, {}, "dr_kel", false);
        expect(none.size() == 3 && none[0].group == Group::Yours && none[0].head && none[0].tiles.size() == 1 &&
                   isAdd(none[0], 0) && !none[0].more,
               "with no own skin the own group is the Add tile alone");
        expect(FirstSkin(none) && FirstSkin(none)->name == "walter_v1sc" && !FirstSkin({}),
               "the Add tile is not the first skin");
        expect(none.size() == 3 && none[1].group == Group::Scientists && none[1].head && none[1].tiles.size() == 1 &&
                   none[2].group == Group::Game && none[2].head && none[2].tiles.size() == 2,
               "scientists then the game's own, each under its head");

        const std::vector<Row> one = Make(shipped, readyFiles(1), "", false);
        expect(one.size() == 3 && one[0].tiles.size() == 2 && one[0].tiles[0].name == "file-0" &&
                   one[0].tiles[0].file == "0.mvskin" && one[0].tiles[0].label == "t1000" && isAdd(one[0], 1) &&
                   FirstSkin(one)->name == "file-0",
               "one own file, the Add tile after it");
        expect(wornMarks(one) == 0, "nothing worn, no mark");
        const std::vector<Row> four = Make(shipped, readyFiles(4), "", false);
        expect(four.size() == 3 && four[0].tiles.size() == 5 && isAdd(four[0], 4), "the Add tile ends a row of four");
        const std::vector<Row> five = Make(shipped, readyFiles(5), "", false);
        expect(five.size() == 4 && five[0].tiles.size() == 5 && five[1].tiles.size() == 1 && isAdd(five[1], 0) &&
                   !five[1].head && five[1].group == Group::Yours,
               "after five own files the Add tile has a row of its own");
        const std::vector<Row> six = Make(shipped, readyFiles(6), "FILE-5", false);
        expect(six.size() == 4 && six[0].tiles.size() == 5 && six[0].head && six[1].tiles.size() == 2 && !six[1].head &&
                   six[1].group == Group::Yours && isAdd(six[1], 1),
               "a sixth own file starts a row without a head");
        const Tile* const worn = TileOf(six, "file-5");
        expect(wornMarks(six) == 1 && worn && worn->worn && RankOf(six, "file-5") == 1,
               "the worn mark is on one tile, found without case");
        expect(RankOf(six, "walter_v1sc") == 2 && RankOf(six, "kerfur_maid") == 3, "the row of a shipped skin");
        expect(RankOf(six, "file-9") == -1 && !TileOf(six, "file-9") && RankOf(six, "") == -1 && !TileOf(six, ""),
               "a name no tile has");

        std::vector<LB::Entry> mixed;
        LB::Entry checking;
        checking.file = "a.mvskin";
        mixed.push_back(checking);
        LB::Entry refused;
        refused.name = "file-bad";
        refused.file = "b.mvskin";
        refused.state = LB::State::Refused;
        refused.why = coop::skin_file::Refusal::Picture;
        mixed.push_back(refused);
        LB::Entry unread;
        unread.file = "c.mvskin";
        unread.state = LB::State::Refused;
        unread.unread = LB::Unread::TooLarge;
        mixed.push_back(unread);
        LB::Entry adult = readyFile(7);
        adult.adult = true;
        mixed.push_back(adult);
        const std::vector<Row> states = Make({{"pak_skin", "pak_skin", Group::Yours}}, mixed, "", false);
        const bool shape = states.size() == 2 && states[0].tiles.size() == 5 && states[1].tiles.size() == 1 &&
                           isAdd(states[1], 0);
        expect(shape && states[0].tiles[0].name == "pak_skin" && states[0].tiles[0].file.empty() &&
                   states[0].tiles[1].name == "file-7" && states[0].tiles[1].adult,
               "the pak skins, then the ready files, then the others");
        expect(shape && states[0].tiles[2].state == LB::State::Checking && states[0].tiles[2].label == "a.mvskin",
               "a file being checked goes by its file's name");
        expect(shape && states[0].tiles[3].state == LB::State::Refused &&
                   states[0].tiles[3].why == coop::skin_file::Refusal::Picture &&
                   states[0].tiles[4].unread == LB::Unread::TooLarge && states[0].tiles[4].name.empty(),
               "a refused file keeps its reason");
        const Tile* const nameless = TileOf(states, "file:c.mvskin");
        expect(shape && KeyOf(states[0].tiles[1]) == "file-7" && KeyOf(states[0].tiles[2]) == "file:a.mvskin" &&
                   nameless && nameless->unread == LB::Unread::TooLarge && RankOf(states, "file:c.mvskin") == 0,
               "a tile with no name is found by its file's name");

        expect(wornMarks(Make(shipped, mixed, "file-bad", false)) == 0, "a refused file that is the pick is not worn");

        const std::vector<Row> over = Make(shipped, readyFiles(201), "", true);
        int flagged = 0;
        for (const Row& row : over) flagged += row.more ? 1 : 0;
        expect(over.size() == 43 && flagged == 1 && over[40].more && over[40].tiles.size() == 2 && isAdd(over[40], 1),
               "more files than are listed is said on the own group's last row");
        const std::vector<Row> emptyOver = Make(shipped, {}, "", true);
        expect(!emptyOver.empty() && emptyOver[0].more, "... also when that row has no skin");

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("skins_view selftest: %d/%d PASS", pass, total);
        else UE_LOGE("skins_view selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace ui::skins_view
