// coop/model_catalog/catalog_selftest.cpp -- the boot selftest of the catalog, asking no site: where twelve names of the
// site are asked for, the names and lists that are refused, that the three lists are one set, what a picture may be, and
// the cache's own cases (coop/catalog_cache).

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
#include "catalog_list.h"
#include "parts.h"

#include "coop/catalog_cache/catalog_cache.h"
#include "coop/printer_model/model_png.h"
#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::model_catalog {
namespace {

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        UE_LOGE("model_catalog selftest FAIL: %s", what);
    }
};

void TestAddresses(Checker& check) {
    using coop::catalog_cache::Kind;
    using coop::catalog_cache::ListFile;
    // The name, and its folder and encoded name in the site's path.
    static const char* const kNames[][2] = {
        {"gordon", "/hlmodels_data_22/models/player/gordon/gordon"},
        {"!b", "/hlmodels_data_1/models/player/%21b/%21b"},
        {"$mile", "/hlmodels_data_11/models/player/%24mile/%24mile"},
        {"&uni_rejsyg_v1sc", "/hlmodels_data_28/models/player/%26uni_rejsyg_v1sc/%26uni_rejsyg_v1sc"},
        {"@ss@ssin2", "/hlmodels_data_22/models/player/%40ss%40ssin2/%40ss%40ssin2"},
        {"[kiss]ace", "/hlmodels_data_18/models/player/%5Bkiss%5Dace/%5Bkiss%5Dace"},
        {"=pc=", "/hlmodels_data_13/models/player/%3Dpc%3D/%3Dpc%3D"},
        {"57th platoon", "/hlmodels_data_25/models/player/57th%20platoon/57th%20platoon"},
        {"--soldier assassin--", "/hlmodels_data_17/models/player/--soldier%20assassin--/--soldier%20assassin--"},
        {"2d_gs_miku_@w@_v1sc", "/hlmodels_data_26/models/player/2d_gs_miku_%40w%40_v1sc/2d_gs_miku_%40w%40_v1sc"},
        {"=$irens=oz_v2sc", "/hlmodels_data_6/models/player/%3D%24irens%3Doz_v2sc/%3D%24irens%3Doz_v2sc"},
        {"!ps1playermodel!_v1sc",
         "/hlmodels_data_16/models/player/%21ps1playermodel%21_v1sc/%21ps1playermodel%21_v1sc"},
    };
    bool all = true;
    for (const auto& name : kNames) {
        const address::Url url = address::FileUrl({}, name[0], Kind::Model);
        all = all && url.hostPort == "wootdata.github.io:443" && url.path == std::string(name[1]) + ".mdl";
    }
    check(all, "twelve names are asked for where the site keeps them");
    const std::string gordon = kNames[0][1];
    check(address::FileUrl({}, "gordon", Kind::Small).path == gordon + "_small.png" &&
              address::FileUrl({}, "gordon", Kind::Large).path == gordon + "_large.png" &&
              address::FileUrl({}, "gordon", Kind::Textures).path == gordon + "t.mdl",
          "a model's four files");
    check(address::ListUrl({}, ListFile::Models).hostPort == "wootguy.github.io:443" &&
              address::ListUrl({}, ListFile::Models).path == "/pmodels/database/hl/models.json" &&
              address::ListUrl({}, ListFile::Tags).path == "/pmodels/database/hl/tags.json" &&
              address::ListUrl({}, ListFile::Versions).path == "/pmodels/database/hl/versions.json",
          "the three lists");
    check(address::Encode("a/b\\c%d?e#f\"g\n\xC3\xA9") == "a%2Fb%5Cc%25d%3Fe%23f%22g%0A%C3%A9" &&
              address::Encode("Az09-_.~") == "Az09-_.~",
          "every byte outside the plain ones is encoded");
    check(address::ListUrl("http://127.0.0.1:80", ListFile::Tags).hostPort == "http://127.0.0.1:80" &&
              address::FileUrl("http://[::1]:9", "a", Kind::Model).hostPort == "http://[::1]:9",
          "a developer's address stands in for both hosts");
    bool loopback = address::IsLoopbackBase("http://127.0.0.1:8123") && address::IsLoopbackBase("http://[::1]:65535");
    for (const char* bad : {"", "127.0.0.1:80", "https://127.0.0.1:80", "http://localhost:80", "http://127.0.0.1",
                            "http://127.0.0.1:", "http://127.0.0.1:0", "http://127.0.0.1:65536", "http://127.0.0.1:80/x",
                            "http://127.0.0.1.evil.test:80", "http://127.0.0.1:80@evil.test", "http://10.0.0.1:80"})
        loopback = loopback && !address::IsLoopbackBase(bad);
    check(loopback, "only a loopback literal with a port stands in");
}

const char* const kEntry = R"({"polys":1,"size":2,"date":3})";

lists::Bodies Set(const std::string& models, const std::string& tags = R"({"nsfw":["x"]})",
                  const std::string& versions = "[]") {
    return {models, tags, versions};
}

std::string Models(std::initializer_list<const char*> names) {
    std::string out = "{";
    for (const char* name : names) out += std::string(out.size() > 1 ? "," : "") + "\"" + name + "\":" + kEntry;
    return out + "}";
}

std::string Names(const lists::Parsed& parsed) {
    std::string out;
    if (parsed.list)
        for (const Entry& entry : *parsed.list) out += entry.name + ";";
    return out;
}

void TestNames(Checker& check) {
    const std::string longest(lists::kNameMax, 'a');
    bool ok = lists::NameOk(longest) && lists::NameOk("a b") && lists::NameOk("...") && lists::NameOk("$@[!=]~");
    for (const char* bad : {"", ".", "..", "a/b", "a\\b", "a%b", "a?b", "a#b", "a\"b", "a\x1F", "a\x7F", "\xC3\xA9"})
        ok = ok && !lists::NameOk(bad);
    check(ok && !lists::NameOk(longest + "a"), "a name is 1..32 printable bytes that can be no path");
}

void TestLists(Checker& check) {
    lists::Parsed p = lists::Parse(Set(Models({"b", "a", "x"})));
    check(Names(p) == "a;b;x;" && p.leftOut == 0, "a set is taken, sorted by name");
    check(p.list && (*p.list)[2].adult && !(*p.list)[0].adult && (*p.list)[0].polys == 1 && (*p.list)[0].size == 2 &&
              (*p.list)[0].date == 3,
          "an entry's numbers, and the mark of the tags");
    p = lists::Parse(Set(R"({"ok":{"polys":0,"size":33554432,"date":0},"a/b":{"polys":1,"size":2,"date":3},)"
                         R"("none":{"polys":1,"size":0,"date":3},"big":{"polys":1,"size":33554433,"date":3},)"
                         R"("neg":{"polys":-1,"size":2,"date":3},"text":{"polys":"1","size":2,"date":3},)"
                         R"("frac":{"polys":1,"size":2.5,"date":3},"wide":{"polys":4294967296,"size":2,"date":3},)"
                         R"("short":{"polys":1,"size":2},"list":[1]})"));
    check(Names(p) == "ok;" && p.leftOut == 9, "an entry that breaks a rule is left out and counted");
    const std::string one = Models({"a"});
    bool refused = true;
    for (const lists::Bodies& bad :
         {Set(""), Set("[]"), Set("{"), Set(one, "[]"), Set(one, "{}"), Set(one, R"({"nsfw":[]})"),
          Set(one, R"({"nsfw":"a"})"), Set(one, R"({"nsfw":[1]})"), Set(one, R"({"nsfw":["a"]})", "{}"),
          Set(one, R"({"nsfw":["a"]})", "[\"a\"]"), Set(one, std::string(lists::kBytesMax[1] + 1, ' ')),
          Set(one, R"({"nsfw":["a"]})", std::string(40, '[') + std::string(40, ']'))}) {
        const lists::Parsed out = lists::Parse(bad);
        refused = refused && !out.list && *out.why;
    }
    check(refused, "each broken list refuses the set");
    check(!lists::Parse(Set(Models({"a", "b"})), 1).list && lists::Parse(Set(Models({"a"})), 1).list,
          "too many entries refuse the set");
    check(lists::Parse(Set(R"({"a":{"polys":1,"size":2,"date":3,"note":"[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[\"{"}})"))
                  .list != nullptr,
          "brackets inside a text are no depth");
    p = lists::Parse(Set(Models({"new", "old", "older", "lone", "kept"}), R"({"nsfw":["x"]})",
                         R"([["new","old","older"],["gone","lone","kept"],[]])"));
    check(Names(p) == "kept;lone;new;", "older versions are left out, only when the first is listed");
}

void TestOneSet(Checker& check) {
    using fetch::Got;
    const lists::Bodies good = Set(Models({"a"})), newer = Set(Models({"b"}));
    const auto reply = [](Got got, const std::string& body) { return fetch::Reply{got, body, std::string()}; };
    std::array<fetch::Reply, lists::kSets> all{reply(Got::Ok, newer[0]), reply(Got::Ok, newer[1]), reply(Got::Ok, newer[2])};
    lists::Bodies taken;
    lists::Parsed out;
    check(lists::Take(all, nullptr, taken, out) && taken == newer && Names(out) == "b;", "three answers are one set");
    all[1] = reply(Got::NotModified, {});
    check(!lists::Take(all, nullptr, taken, out), "a 304 with nothing kept takes nothing");
    check(lists::Take(all, &good, taken, out) && taken[1] == good[1] && Names(out) == "b;", "a 304 takes the kept list");
    bool none = true;
    for (const Got got : {Got::Failed, Got::NotThere, Got::Refused, Got::TooBig, Got::Stopped}) {
        all[1] = reply(got, {});
        none = none && !lists::Take(all, &good, taken, out);
    }
    all[1] = reply(Got::Ok, "{}");
    check(none && !lists::Take(all, &good, taken, out), "one failure, or one bad body, takes nothing");
}

// A whole picture of this size.
std::string Png(uint32_t width, uint32_t height) {
    coop::printer_model::Picture picture;
    picture.width = width;
    picture.height = height;
    picture.rgba.assign(static_cast<size_t>(width) * height * 4, 0x80);
    std::vector<uint8_t> png;
    coop::printer_model::EncodePicture(picture, png);
    return std::string(png.begin(), png.end());
}

bool Taken(std::string bytes, Size size) { return parts::Redraw(bytes, size); }

void TestPictures(Checker& check) {
    check(Taken(Png(256, 320), Size::Small) && Taken(Png(1024, 1280), Size::Large) && !Taken(Png(257, 320), Size::Small) &&
              !Taken(Png(256, 321), Size::Small) && !Taken(Png(1025, 1280), Size::Large),
          "a picture is no larger than the site makes its size");
    const std::string whole = Png(16, 16);
    std::string other = whole;
    other[1] = 'X';
    check(!Taken(other, Size::Small) && !Taken("BM", Size::Small) && !Taken({}, Size::Large), "and is a PNG");
    // What ends the engine's decoder: a header alone, a bit depth no PNG has, picture data cut or broken.
    std::string depth = whole, broken = whole;
    depth[24] = 3;
    broken[whole.size() / 2] = static_cast<char>(broken[whole.size() / 2] ^ 0x55);
    check(!Taken(whole.substr(0, 33), Size::Small) && !Taken(whole.substr(0, whole.size() - 12), Size::Small) &&
              !Taken(whole + "x", Size::Small) && !Taken(depth, Size::Small) && !Taken(broken, Size::Small),
          "a PNG that is cut, broken or run on is refused before the engine sees it");
    std::string kept = broken;
    parts::Redraw(kept, Size::Small);
    check(kept == broken, "a refused picture's bytes stay as they were");
}

bool Body() {
    Checker check;
    TestAddresses(check);
    TestNames(check);
    TestLists(check);
    TestOneSet(check);
    TestPictures(check);
    int passed = 0, total = 0;
    coop::catalog_cache::RunSelftest(passed, total);
    check.pass += passed;
    check.total += total;
    if (check.pass != check.total) UE_LOGE("model_catalog selftest FAIL: %d of %d checks passed", check.pass, check.total);
    else UE_LOGI("model_catalog selftest: ALL PASS (%d checks)", check.total);
    return check.pass == check.total;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = Body(); });
    return verdict;
}

}  // namespace coop::model_catalog
