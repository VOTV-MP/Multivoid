// coop/mod_data/place_record_selftest.cpp -- the record on a scratch file and the record's lock under a name of
// the selftest's own: what is read from another PC's file, a bad one and a bad row, and what a write keeps,
// refuses and sets aside.

#include "selftest_checks.h"

#include "coop/atomic_file/scratch_tree.h"
#include "coop/mod_data/place_record.h"
#include "coop/mod_data/place_rules.h"
#include "coop/text/utf8_codec.h"

#include <nlohmann/json.hpp>

#include <thread>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace rec = coop::place_record;
namespace scratch_tree = coop::atomic_file::scratch;
using Json = nlohmann::ordered_json;

std::string Bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void Put(const fs::path& file, const std::string& text) { scratch_tree::Put(file, text.c_str()); }

std::string Doc(const Json& rows, const char* pc = "pc-a", int version = 1) {
    return Json{{"version", version}, {"pc", pc}, {"installs", rows}}.dump();
}

Json Installs(int count, const std::string& stem) {
    Json rows = Json::array();
    for (int i = 0; i < count; ++i)
        rows.push_back(Json{{"mod", stem + std::to_string(i)}, {"personal", "D:\\p" + std::to_string(i)}});
    return rows;
}

void Path(Checks& check) {
    const std::wstring local = L"C:\\L", named = L"C:\\rig.json";
    const std::wstring live = L"C:\\L\\VotV\\Saved\\SaveGames\\multivoid-places.json";
    check(rec::FileFor(L"", named, local) == live && rec::FileFor(L"1", L"", local) == live &&
              rec::FileFor(L"1", named, local) == named && rec::FileFor(L"", L"", L"").empty(),
          "another record is named only in a process the rig started");
}

void RoundTrip(Checks& check, const rec::Place& at) {
    const rec::Reading none = rec::Read(at);
    check(none.status == rec::Status::Absent && !none.row, "no file is no row");
    rec::Row row;
    row.personal = L"D:\\Файлы игрока";
    row.downloaded = L"E:\\cache";
    row.leaving = L"mod";
    row.personalChange = rec::Change{L"F:\\next", rec::How::Use, true};
    row.downloadedChange = L"mod";
    row.undone = rec::Undone{L"D:\\left", L"mod"};
    const bool wrote = rec::Write(at, &row, false) == rec::Written::Done;
    const rec::Reading back = rec::Read(at);
    check(wrote && back.status == rec::Status::Ok && back.row && back.row->personal == row.personal &&
              back.row->downloaded == row.downloaded && back.row->leaving == L"mod" && back.row->personalChange &&
              back.row->personalChange->to == L"F:\\next" && back.row->personalChange->how == rec::How::Use &&
              back.row->personalChange->key && back.row->downloadedChange == std::optional<std::wstring>(L"mod"),
          "a row does not read back as it was written");
    check(back.row && back.row->undone && back.row->undone->folder == L"D:\\left" && back.row->undone->to == L"mod",
          "a void mark does not read back as it was written");
    rec::Row empty;
    std::error_code ec;
    check(rec::Write(at, &empty, false) == rec::Written::Done && !fs::exists(at.file, ec),
          "a row left with nothing goes, and the empty file with it");
}

void Others(Checks& check, const rec::Place& at) {
    // Another install's row, with a value that fails and a member nobody knows.
    const Json other = Json{{"mod", "c:\\games\\other"}, {"personal", "\\\\server\\x"}, {"later", Json{{"n", 7}}}};
    Put(at.file, Doc(Json::array({other})));
    rec::Row row;
    row.personal = L"D:\\mine";
    const bool wrote = rec::Write(at, &row, false) == rec::Written::Done;
    const Json after = Json::parse(Bytes(at.file), nullptr, false);
    const rec::Reading mine = rec::Read(at);
    check(wrote && !after.is_discarded() && after["installs"].size() == 2 && after["installs"][0].dump() == other.dump() &&
              mine.status == rec::Status::Ok && mine.otherDownloads == std::vector<std::wstring>{L"c:\\games\\other"},
          "a bad row of another install is not kept as it stands");
    const bool dropped = rec::Write(at, nullptr, false) == rec::Written::Done;
    const Json left = Json::parse(Bytes(at.file), nullptr, false);
    check(dropped && !left.is_discarded() && left["installs"].size() == 1 && left["installs"][0].dump() == other.dump(),
          "removing this install's row does not keep the others");
}

void BadRows(Checks& check, const rec::Place& at, const std::string& mod) {
    Put(at.file, Doc(Json::array({Json{{"mod", mod}, {"personal", "\\\\server\\x"}, {"downloaded", "E:\\ok"}}})));
    const rec::Reading net = rec::Read(at);
    check(net.status == rec::Status::BadRow && net.row && net.row->personal.empty() && net.row->downloaded == L"E:\\ok",
          "a network path in this install's row is not a bad row that keeps its good values");
    Put(at.file, Doc(Json::array({Json{{"mod", mod}, {"personalChange", Json{{"to", "D:\\x"}, {"how", "copy"}}}}})));
    const rec::Reading how = rec::Read(at);
    Put(at.file, Doc(Json::array({Json{{"mod", mod}, {"personal", "relative"}}})));
    check(how.status == rec::Status::BadRow && !how.row->personalChange && rec::Read(at).status == rec::Status::BadRow,
          "an unknown way of a change, or a relative path, is not a bad row");
    bool refused = true;
    for (const Json& value : {Json{{"folder", "\\\\server\\x"}, {"to", "mod"}}, Json{{"folder", "mod"}, {"to", "relative"}}}) {
        Put(at.file, Doc(Json::array({Json{{"mod", mod}, {"undone", value}}})));
        const rec::Reading read = rec::Read(at);
        refused = refused && read.status == rec::Status::BadRow && read.row && !read.row->undone;
    }
    check(refused, "a bad path in a void mark is not a bad row");
    Put(at.file, Doc(Json::array({Json{{"mod", mod}, {"personal", "Q:\\unplugged"}, {"leaving", "mod"}}})));
    check(rec::Read(at).status == rec::Status::Ok, "a folder that is not there is judged by the record");
}

void Trouble(Checks& check, const rec::Place& at, const std::string& mod) {
    const auto status = [&](const std::string& text) {
        Put(at.file, text);
        return rec::Read(at).status;
    };
    const Json mine = Json::array({Json{{"mod", mod}, {"personal", "D:\\p"}}});
    check(status("not json") == rec::Status::BadRecord && status(Doc(mine, "pc-a", 2)) == rec::Status::BadRecord &&
              status("{\"version\":1,\"pc\":\"pc-a\"}") == rec::Status::BadRecord && status("") == rec::Status::BadRecord,
          "no JSON, another version or no list of installs is not a bad record");
    check(status(Doc(mine, "pc-b")) == rec::Status::OtherPc && !rec::Read(at).row,
          "a record of another PC has rows here");
    rec::Place noId = at;
    noId.pc = "none";
    Put(at.file, Doc(mine, "pc-b"));
    const bool mineNone = rec::Read(noId).row.has_value();
    check(mineNone, "on a PC with no machine id the rows do not count");
    check(status(Doc(mine, "none")) == rec::Status::OtherPc && !rec::Read(at).row,
          "a record that names no machine counts on a PC that has an id");
    Json others = Installs(2, "c:\\same");
    others[1]["mod"] = others[0]["mod"];
    others.push_back(mine[0]);
    check(status(Doc(Json::array({mine[0], mine[0]}))) == rec::Status::BadRecord && status(Doc(others)) == rec::Status::Ok,
          "two rows of this install are not a bad record, or two of another are one");
    check(status(Doc(Installs(33, "c:\\m"))) == rec::Status::BadRecord && status(Doc(Installs(32, "c:\\m"))) == rec::Status::Ok,
          "33 rows are not a bad record, or 32 are one");
}

// A record a hostile hand nested deep is bad before anything copies or writes its values.
void Deep(Checks& check, const rec::Place& at, const std::string& mod) {
    const auto status = [&](const std::string& text) {
        Put(at.file, text);
        return rec::Read(at).status;
    };
    check(status(std::string(30000, '[') + std::string(30000, ']')) == rec::Status::BadRecord,
          "a 60 KB nest is not a bad record");
    Json rows = Json::array({Json{{"mod", mod}, {"personal", "D:\\p"}}});
    Json inner = Json::array();
    for (int i = 0; i < 20; ++i) inner = Json::array({inner});
    rows[0]["later"] = inner;
    check(status(Doc(rows)) == rec::Status::BadRecord, "a record with a deep member it does not know is read");
    rows[0]["later"] = Json::array({Json::array({Json::array()})});
    check(status(Doc(rows)) == rec::Status::Ok, "a member it does not know, nested a little, makes a record bad");
}

// Another install's folders are only texts to a read: one that names a server or a device opens nothing. A
// device's path stands for them, so that a failing run asks no network.
void Strangers(Checks& check, const rec::Place& at) {
    Put(at.file, Doc(Json::array({Json{{"mod", "\\\\?\\multivoid-selftest\\a"}, {"downloaded", "//./multivoid-selftest/b"}}})));
    const uint64_t before = coop::place_rules::LongNameAsks();
    const rec::Reading read = rec::Read(at);
    check(read.status == rec::Status::Ok && coop::place_rules::LongNameAsks() == before,
          "a read asks the disk for another install's folders");
}

void Bounds(Checks& check, const rec::Place& at) {
    rec::Row row;
    row.personal = L"D:\\mine";
    const std::string full = Doc(Installs(32, "c:\\m"));
    Put(at.file, full);
    check(rec::Write(at, &row, true) == rec::Written::Full && Bytes(at.file) == full, "a 33rd row is not refused");
    Json rows = Installs(1, "c:\\m");
    rows[0]["later"] = std::string(rec::kMaxBytes - 200, 'x');
    const std::string big = Doc(rows);
    Put(at.file, big);
    check(rec::Read(at).status == rec::Status::Ok && rec::Write(at, &row, true) == rec::Written::Full &&
              Bytes(at.file) == big,
          "a write past 64 KB is not refused");
    Put(at.file, big + std::string(400, ' '));
    check(rec::Read(at).status == rec::Status::BadRecord, "a file over 64 KB is not a bad record");

    const std::string junk = "not json";
    Put(at.file, junk);
    const bool refused = rec::Write(at, &row, false) == rec::Written::Refused && Bytes(at.file) == junk;
    const bool wrote = rec::Write(at, &row, true) == rec::Written::Done;
    std::error_code ec;
    int aside = 0;
    for (fs::directory_iterator it(fs::path(at.file).parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().native().rfind(L"multivoid-places.unread-", 0) == 0 && Bytes(it->path()) == junk) ++aside;
    check(refused && wrote && aside == 1 && rec::Read(at).row.has_value(),
          "a bad record is written over, or not kept aside by an order");
}

void Named(Checks& check) {
    // A name of this process: a second game boots its selftest at the same time.
    const std::wstring own = L"Local\\multivoid-selftest-places." + std::to_wstring(::GetCurrentProcessId());
    const wchar_t* const name = own.c_str();
    bool other = true, later = false;
    {
        const rec::Mutex held(name, 0);
        std::thread([&] { other = rec::Mutex(name, 0).held(); }).join();
        check(held.held() && !other, "the record's lock is not held by one at a time");
    }
    std::thread([&] { later = rec::Mutex(name, 0).held(); }).join();
    check(later, "a released record lock is not to be had");
}

}  // namespace

void RunRecordCases(Checks& check, const fs::path& scratch) {
    const fs::path folder = scratch / L"record";
    rec::Place at;
    at.file = (folder / L"deeper" / L"multivoid-places.json").native();  // the folders are made by the write
    at.mod = coop::place_rules::Canonical((scratch / L"mod").native());
    at.pc = "pc-a";
    const std::string mod = coop::text::ToUtf8Exact(at.mod);

    Path(check);
    RoundTrip(check, at);
    Others(check, at);
    BadRows(check, at, mod);
    Trouble(check, at, mod);
    Bounds(check, at);
    Deep(check, at, mod);
    Strangers(check, at);
    Named(check);
}

}  // namespace coop::data_place::selftest
