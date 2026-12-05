// coop/world/bury/bury_use_host.cpp -- see coop/world/bury/bury_use_host.h.

#include "coop/world/bury/bury_use_host.h"

#include "coop/world/bury/bury_use_wire.h"

#include "ue_wrap/core/log.h"

namespace coop::bury_use_host {
namespace {

namespace N = coop::net;

N::Session* g_session = nullptr;
uint32_t g_uses = 0, g_fills = 0, g_tails = 0, g_malformed = 0;

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnAsk(uint8_t, const coop::bury_wire::Ask& ask) {
    if (ask.op == N::bury_ask_op::kUse) ++g_uses;
    else if (ask.op == N::bury_ask_op::kFill) ++g_fills;
}

void OnCarryChunk(uint8_t slot, const coop::net::BlobChunkPayload& chunk) {
    uint32_t requestId = 0;
    ue_wrap::save_record::SaveRecord record;
    const char* why = "";
    switch (coop::bury_use_wire::OnChunk(chunk, slot, requestId, record, &why)) {
    case coop::bury_use_wire::Feed::Incomplete: return;
    case coop::bury_use_wire::Feed::Malformed: ++g_malformed; return;
    case coop::bury_use_wire::Feed::Ok: ++g_tails; return;
    }
}

void Tick() { coop::bury_use_wire::Sweep(); }

void OnPeerGone(uint8_t slot) { coop::bury_use_wire::OnPeerGone(slot); }

void OnDisconnect() {
    if (g_uses != 0 || g_fills != 0 || g_tails != 0 || g_malformed != 0)
        UE_LOGI("bury: this session the host received %u use ask(s), %u fill ask(s), %u tail(s), %u malformed tail(s)", g_uses, g_fills,
                g_tails, g_malformed);
    g_uses = g_fills = g_tails = g_malformed = 0;
    coop::bury_use_wire::OnDisconnect();
    g_session = nullptr;
}

}  // namespace coop::bury_use_host
