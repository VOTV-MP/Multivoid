// coop/comms/chat_log.cpp -- see coop/comms/chat_log.h.

#include "coop/comms/chat_log.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_table.h"

#include "ue_wrap/core/log.h"

#include <array>
#include <deque>

namespace coop::chat_log {
namespace {

// At most kMaxRows times kMaxRetained rows. The seed of a full record is that many ChatLine messages (213 bytes) and at
// most as many ChatSpeaker ones (88): under 215 KB with their headers, in at most 1200 messages on the default lane,
// sent at world-ready. The receiver's inbox pauses the receive past 6144 messages and drops nothing.
std::deque<Row> g_rows;
uint32_t        g_nextSeq = 1;   // 0 is reserved: it means "no line"

// Each channel keeps its last lines up to the feed's own cap, so a joiner's tabs hold what a resident's do. A line of a
// channel the table no longer has counts with the main channel's, as it stands in the main tab.
void Cap() {
    const size_t cap = static_cast<size_t>(coop::chat_feed::kMaxRetained);
    if (g_rows.size() <= cap) return;   // no channel can be over
    const auto table = coop::chat_table::Current();
    std::array<size_t, coop::chat_channels::kMaxRows> held{};
    // Newest first, so a line past its channel's cap is among that channel's oldest.
    for (size_t i = g_rows.size(); i-- > 0;) {
        size_t at = 0;
        for (size_t row = 1; row < table->rows.size(); ++row)
            if (table->rows[row].id == g_rows[i].channel) at = row;
        if (++held[at] > cap) g_rows.erase(g_rows.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

}  // namespace

uint32_t Append(uint8_t slot, const std::string& nick, uint32_t nickArgb, uint16_t channel,
                const std::string& text) {
    Row r;
    r.lineSeq  = g_nextSeq++;
    r.slot     = slot;
    r.nickArgb = nickArgb;
    r.channel  = channel;
    r.nick     = nick;
    r.text     = text;
    const uint32_t seq = r.lineSeq;
    g_rows.push_back(std::move(r));
    Cap();
    return seq;
}

void ForEach(const std::function<void(const Row&)>& fn) {
    for (const Row& r : g_rows) fn(r);
}

int Count() { return static_cast<int>(g_rows.size()); }

void Reset() {
    if (!g_rows.empty())
        UE_LOGI("chat_log: reset -- dropping %zu committed line(s)", g_rows.size());
    g_rows.clear();
    // g_nextSeq deliberately keeps counting. A restarted lobby that reused seq 1 would
    // hand a client that had not cleared the numbers it applied a "duplicate" it has
    // already seen, and the row would be silently dropped.
    g_nextSeq = g_nextSeq < 1 ? 1 : g_nextSeq;
}

}  // namespace coop::chat_log
