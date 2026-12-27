// coop/comms/chat_table.cpp -- see coop/comms/chat_table.h.

#include "coop/comms/chat_table.h"

#include "coop/comms/novelty_ledger.h"
#include "coop/net/refusal_tally.h"
#include "coop/subscription/subscriber_list.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>

namespace coop::chat_table {

using coop::chat_channels::Channel;
using coop::chat_channels::Preset;
using coop::chat_channels::Table;
using coop::chat_channels::Word;

namespace {

using Payload = coop::net::ChatChannelsPayload;
using Row = coop::net::ChatChannelRow;

static_assert(std::size(Payload{}.rows) == coop::chat_channels::kMaxRows, "the wire holds as many rows as a table");
static_assert(sizeof(Row{}.name) == coop::chat_channels::kMaxNameBytes, "the wire holds a name whole");

std::atomic<std::shared_ptr<const Table>>& Live() {
    static std::atomic<std::shared_ptr<const Table>> live{std::make_shared<const Table>(DefaultTable())};
    return live;
}

// The next id to give. Written at a session's start and then on the game thread.
uint16_t g_next = kNextAfterDefault;
std::atomic<bool> g_fromHost{false};
std::atomic<uint32_t> g_revision{0};
coop::net::RefusalTally g_refusals{"chat_table"};
coop::subscription::SubscriberList<> g_changed{"chat_table changed"};
coop::subscription::SubscriberList<> g_reset{"chat_table reset"};

// Puts `table` live and says whether it differs from the one that was, moving the revision when it does or `always`
// asks. The table is stored before the revision moves, so a reader that sees the new revision finds it.
bool Publish(Table table, bool always = false) {
    const Payload came = Pack(table), held = Pack(*Current());
    const bool differs = std::memcmp(&came, &held, sizeof(came)) != 0;
    Live().store(std::make_shared<const Table>(std::move(table)));
    if (differs || always) g_revision.fetch_add(1);
    return differs;
}

bool Refuse(const char* why) {
    g_refusals.Note(0, why, coop::net::RefusalTally::Clock::now());
    return false;
}

// A used row's own faults; what the rows mean together is chat_channels::Check's.
const char* RowFault(const Row& row, const Table& above, Channel* out) {
    if (row.id == 0) return "a channel has no id";
    if (Find(above, row.id)) return "two channels have one id";
    if (row.flags & ~(coop::net::kChatChannelTab | coop::net::kChatChannelOverhead)) return "an unknown flag";
    if (row.word > static_cast<uint8_t>(Word::OutOfCharacter)) return "an unknown word";
    size_t n = 0;
    while (n < sizeof(row.name) && row.name[n] != '\0') ++n;
    for (size_t i = n; i < sizeof(row.name); ++i)
        if (row.name[i] != '\0') return "bytes behind a name's end";
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(row.name, n, &wide)) return "a name of ill-formed UTF-8";
    out->id = row.id;
    out->word = static_cast<Word>(row.word);
    out->name.assign(row.name, n);
    out->metres = row.metres;
    out->sign = row.sign;
    out->tab = (row.flags & coop::net::kChatChannelTab) != 0;
    out->overhead = (row.flags & coop::net::kChatChannelOverhead) != 0;
    return nullptr;
}

}  // namespace

Table DefaultTable() {
    Table t = coop::chat_channels::RowsOf(Preset::OneForEveryone);
    t.rows.front().id = 1;
    return t;
}

std::shared_ptr<const Table> Current() { return Live().load(); }

const Channel* Find(const Table& table, uint16_t id) {
    for (const Channel& c : table.rows)
        if (c.id == id) return &c;
    return nullptr;
}

bool SetHost(Table table) {
    const coop::chat_channels::Refusal refusal = coop::chat_channels::Check(table);
    if (!refusal.ok()) {
        UE_LOGW("chat: the channel table is refused at row %d: %s -- the old one stands", refusal.row,
                coop::chat_channels::Describe(refusal.why));
        return false;
    }
    if (!coop::chat_channels::Renumber(*Current(), table, g_next)) {
        UE_LOGW("chat: no channel id is left -- the old channel table stands");
        return false;
    }
    UE_LOGI("chat: the channel table is set, %zu channel(s), the main one id %u", table.rows.size(),
            table.rows.empty() ? 0u : static_cast<unsigned>(table.rows.front().id));
    Publish(std::move(table));
    return true;
}

bool OnWire(const uint8_t* bytes, size_t len) {
    Table table;
    const char* why = "";
    if (!Unpack(bytes, len, &table, &why)) return Refuse(why);
    // A name is the host's text on this screen, so it is charged to the host's novelty budget like a line of its own.
    for (const Channel& c : table.rows) {
        std::wstring wide;
        if (c.name.empty()) continue;
        if (!coop::text::FromUtf8Strict(c.name.data(), c.name.size(), &wide) || !coop::novelty_ledger::AdmitRemoteText(0, wide))
            return Refuse("a name past the novelty budget");
    }
    // Said only for a change, so a host that sends one table again and again does not fill the log.
    const size_t channels = table.rows.size();
    const bool differs = Publish(std::move(table));
    if (differs) UE_LOGI("chat: the host's channel table came, %zu channel(s)", channels);
    // The first table is news to a listener even when it is the default one over again.
    const bool first = !g_fromHost.exchange(true);
    if (differs || first) g_changed.Call();
    return true;
}

void Subscribe(void (*fn)()) { g_changed.Add(fn); }

void SubscribeReset(void (*fn)()) { g_reset.Add(fn); }

void Changed() { g_changed.Call(); }

bool FromHost() { return g_fromHost.load(); }

uint32_t Revision() { return g_revision.load(); }

Payload Pack(const Table& table) {
    Payload p{};
    const size_t n = (std::min)(table.rows.size(), std::size(p.rows));
    p.count = static_cast<uint8_t>(n);
    for (size_t i = 0; i < n; ++i) {
        const Channel& c = table.rows[i];
        Row& row = p.rows[i];
        row.id = c.id;
        row.metres = c.metres;
        row.sign = c.sign;
        row.flags = static_cast<uint8_t>((c.tab ? coop::net::kChatChannelTab : 0) |
                                         (c.overhead ? coop::net::kChatChannelOverhead : 0));
        row.word = static_cast<uint8_t>(c.word);
        std::memcpy(row.name, c.name.data(), (std::min)(c.name.size(), sizeof(row.name)));
    }
    return p;
}

bool Unpack(const uint8_t* bytes, size_t len, Table* out, const char** why) {
    auto bad = [&](const char* what) { *why = what; return false; };
    if (len != sizeof(Payload)) return bad("a table of another size");
    Payload p;
    std::memcpy(&p, bytes, sizeof(p));
    if (p.count == 0 || p.count > std::size(p.rows)) return bad("a count of channels out of range");
    const Row unused{};
    for (size_t i = p.count; i < std::size(p.rows); ++i)
        if (std::memcmp(&p.rows[i], &unused, sizeof(unused)) != 0) return bad("bytes in an unused channel");
    Table table;
    for (size_t i = 0; i < p.count; ++i) {
        Channel c;
        if (const char* fault = RowFault(p.rows[i], table, &c)) return bad(fault);
        table.rows.push_back(std::move(c));
    }
    const coop::chat_channels::Refusal refusal = coop::chat_channels::Check(table);
    if (!refusal.ok()) return bad(coop::chat_channels::Describe(refusal.why));
    *out = std::move(table);
    return true;
}

void Tick() {
    g_refusals.Flush(coop::net::RefusalTally::Clock::now());
}

void Reset() {
    g_next = kNextAfterDefault;
    g_fromHost.store(false);
    Publish(DefaultTable(), /*always=*/true);
    g_refusals.Clear();
    g_reset.Call();
    // A session starts on its bring-up thread, and what listens draws.
    if (ue_wrap::game_thread::IsGameThread()) g_changed.Call();
    else ue_wrap::game_thread::Post([] { g_changed.Call(); });
}

}  // namespace coop::chat_table
