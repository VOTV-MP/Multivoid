// coop/server_skins/skin_row_selftest.cpp -- the boot selftest of the skin row's receive checks, run once per process
// (shape: coop/session/player_prefs_wire_selftest.cpp). Pure: no engine, no session. Each way a row is refused is
// asserted here from a stated input.

#include "coop/server_skins/server_skins.h"

#include "coop/server_skins/skin_row.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <mutex>
#include <string>

namespace coop::server_skins {
namespace {

// A SkinRow as the host writes it, of a file of `bytes` bytes titled `title`.
coop::net::SkinRowPayload GoodRow(uint32_t bytes = 100, const std::string& title = "Sci") {
    Id id{};
    id.fill(7);
    return RowPayload(id, bytes, title);
}

// How many cases the judge answers as stated; `first` gets the first it does not.
int RowCases(const char*& first, int& total) {
    int pass = 0;
    const auto take = [&](const char* what, bool want, const coop::net::SkinRowPayload& p, bool isClient = true,
                          int sender = 0, size_t len = sizeof(coop::net::SkinRowPayload)) {
        ++total;
        Row row;
        if (AcceptRow(isClient, sender, &p, len, row) == want) ++pass;
        else if (!first) first = what;
    };
    take("a file", true, GoodRow());
    take("the longest title", true, GoodRow(100, std::string(48, 't')));
    take("taken back", true, GonePayload({}));
    take("on a host", false, GoodRow(), false);
    take("from a guest", false, GoodRow(), true, 1);
    take("a byte short", false, GoodRow(), true, 0, sizeof(coop::net::SkinRowPayload) - 1);
    auto p = GoodRow();
    p.flags = 2;
    take("an unknown flag", false, p);
    take("size 0", false, GoodRow(0));
    take("size past the bound", false, GoodRow(5u << 20));
    p = GoodRow();
    p.titleLen = 0;
    take("no title", false, p);
    p = GoodRow(100, std::string(48, 't'));
    p.titleLen = 49;
    take("a title length past the field", false, p);
    p = GoodRow();
    p.title[47] = 'x';
    take("something behind the title", false, p);
    p = GoodRow();
    p.title[0] = static_cast<char>(0xC3);
    p.title[1] = 'a';
    take("a title of bad UTF-8", false, p);
    p = GonePayload({});
    p.bytes = 1;
    take("taken back with a size", false, p);
    p = GonePayload({});
    p.titleLen = 1;
    p.title[0] = 't';
    take("taken back with a title", false, p);
    return pass;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        const char* firstFail = nullptr;
        int total = 0;
        const int pass = RowCases(firstFail, total);
        verdict = firstFail == nullptr;
        if (verdict) UE_LOGI("server_skins selftest: %d/%d PASS", pass, total);
        else UE_LOGE("server_skins selftest FAIL: %s (%d of %d passed)", firstFail, pass, total);
    });
    return verdict;
}

}  // namespace coop::server_skins
