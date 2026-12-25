// coop/comms/chat_table_selftest.cpp -- the selftest of the channel table's packing and receive checks
// (coop/comms/chat_table.h): a round trip of six full rows, each refusal once, and the ids of the first host table. In
// memory; the live table is not touched.
//
// Red arm: the dev row selftest_break_chat_channels makes the table check answer yes, so the faulty table unpacks.

#include "coop/comms/chat_table.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <iterator>
#include <string>

namespace coop::chat_table {
namespace {

using coop::chat_channels::Channel;
using coop::chat_channels::Preset;
using coop::chat_channels::Table;
using coop::chat_channels::Word;
using Payload = coop::net::ChatChannelsPayload;

// Six rows with every field filled: names of thirty bytes, a distance, a sign each, both flags.
Table SixFullRows() {
    Table t;
    t.rows.push_back({1, Word::None, std::string(30, 'a'), 15, 0, false, true});
    const char signs[] = {'!', '#', '$', '%', '&'};
    for (int i = 0; i < 5; ++i)
        t.rows.push_back({static_cast<uint16_t>(2 + i), Word::None, std::string(30, static_cast<char>('b' + i)),
                          static_cast<uint16_t>(1000 - i), signs[i], true, true});
    return t;
}

bool Same(const Table& a, const Table& b) {
    if (a.rows.size() != b.rows.size()) return false;
    for (size_t i = 0; i < a.rows.size(); ++i) {
        const Channel& x = a.rows[i];
        const Channel& y = b.rows[i];
        if (x.id != y.id || x.word != y.word || x.name != y.name || x.metres != y.metres || x.sign != y.sign ||
            x.tab != y.tab || x.overhead != y.overhead)
            return false;
    }
    return true;
}

bool Unpacks(const Payload& p, size_t len) {
    uint8_t bytes[sizeof(Payload) + 1] = {};
    std::memcpy(bytes, &p, sizeof(p));
    Table out;
    const char* why = "";
    return Unpack(bytes, len, &out, &why);
}

bool Refused(const Payload& p) { return !Unpacks(p, sizeof(p)); }

}  // namespace

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-table selftest FAIL: %s", what);
    };

    const Table six = SixFullRows();
    const Payload full = Pack(six);
    {
        Table back;
        const char* why = "";
        check(Unpack(reinterpret_cast<const uint8_t*>(&full), sizeof(full), &back, &why) && Same(back, six),
              "six full rows come back as they went");
    }
    check(!Unpacks(full, sizeof(full) - 1) && !Unpacks(full, sizeof(full) + 1), "another size is refused");
    {
        Payload p = full;
        p.count = 0;
        check(Refused(p), "a count of none is refused");
        p.count = 7;
        check(Refused(p), "a count of seven is refused");
    }
    // Two rows, so the rest are unused; the cases below bend this one.
    const Payload two = Pack({{six.rows[0], six.rows[1]}});
    check(Unpacks(two, sizeof(two)), "two rows with four unused unpack");
    {
        Payload p = two;
        p.rows[2].name[29] = 'x';
        check(Refused(p), "a byte in an unused row is refused");
    }
    {
        Payload p = two;
        p.rows[0].id = 0;
        check(Refused(p), "a row with no id is refused");
        p.rows[0].id = two.rows[1].id;
        check(Refused(p), "two rows with one id are refused");
    }
    {
        Payload p = two;
        p.rows[1].flags |= 0x04;
        check(Refused(p), "an unknown flag is refused");
    }
    {
        Payload p = two;
        p.rows[1].word = 4;
        std::memset(p.rows[1].name, 0, sizeof(p.rows[1].name));
        check(Refused(p), "an unknown word is refused");
    }
    {
        Payload p = two;
        p.rows[1].name[10] = '\0';
        check(Refused(p), "bytes behind a name's end are refused");
    }
    {
        Payload p = two;
        p.rows[1].name[0] = static_cast<char>(0xFF);
        check(Refused(p), "a name of ill-formed UTF-8 is refused");
    }
    {
        Payload p = two;
        p.rows[0].sign = '!';
        p.rows[1].sign = '#';
        check(Refused(p), "a table the check refuses is refused: a sign on the main channel");
    }
    {
        const Table first = DefaultTable();
        const Payload p = Pack(first);
        check(first.rows.size() == 1 && first.rows[0].id == 1 && Unpacks(p, sizeof(p)),
              "the default table is one channel, id 1, and travels");
        Table after = coop::chat_channels::RowsOf(Preset::NearbyAndEveryone);
        uint16_t next = kNextAfterDefault;
        check(coop::chat_channels::Renumber(first, after, next) && after.rows.size() == 2 && after.rows[0].id == 2 &&
                  after.rows[1].id == 1,
              "nearby and everyone after the default: nearby gets 2, everyone keeps 1");
        check(Find(after, 2) == &after.rows[0] && Find(after, 3) == nullptr, "a channel is found by its id");
    }

    if (pass == total) {
        UE_LOGI("chat-table selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-table selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::chat_table
