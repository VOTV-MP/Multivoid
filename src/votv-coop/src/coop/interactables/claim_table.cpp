// coop/interactables/claim_table.cpp -- the device claim table: the host's arbitration and the client's mirror of it.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::device_occupancy {
namespace {

using coop::net::WireKeyFromString;
using coop::net::StringFromWireKey;

// One key's row: the holding peer slot, and the generation of the grant that wrote it. On the host this is the
// authoritative arbitration table; on a client it is the host-broadcast mirror the deny gate reads. All access is
// game-thread serial (the pump tick, the feed drain, the observers); the mutex is defensive.
struct Row {
    uint8_t slot = 0xFF;
    uint8_t gen = 0;
};
std::mutex g_mutex;
std::unordered_map<std::wstring, Row> g_rows;
// HOST: the last generation each key was granted at, kept when its row goes, so a key's generations rise across grants.
std::unordered_map<std::wstring, uint8_t> g_lastGen;

// HOST: what a client sent that no client may send (an op only the host sends, or none at all). Counted, said once
// per window, never answered.
coop::net::RefusalTally g_malformed{"device_claim"};

// A grant's generation: rising per key, wrapping 255 to 1 (0 is "none").
uint8_t NextGen(const std::wstring& key) {
    uint8_t& g = g_lastGen[key];
    g = g == 255 ? uint8_t{1} : static_cast<uint8_t>(g + 1);
    return g;
}

}  // namespace

namespace claim_table {

uint8_t Holder(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    return it == g_rows.end() ? uint8_t{0xFF} : it->second.slot;
}

uint8_t GenOf(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_lastGen.find(key);
    return it == g_lastGen.end() ? uint8_t{0} : it->second;
}

bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    if (it == g_rows.end()) return false;
    if (holder) *holder = it->second.slot;
    return it->second.slot != mySlot;
}

void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, uint8_t op, uint8_t gen) {
    coop::net::DeviceClaimPayload p{};
    WireKeyFromString(key, p.key);
    p.slot = slot;
    p.op = op;
    p.gen = gen;
    if (s->role() == coop::net::Role::Host) {
        s->SendReliable(coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));  // broadcast
    } else {
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
}

GrantResult Grant(coop::net::Session* s, const std::wstring& key, uint8_t slot, GrantCause cause) {
    GrantResult r;
    uint8_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_rows.find(key);
        if (it != g_rows.end() && it->second.slot != slot) {
            r.holder = it->second.slot;
            r.holderGen = it->second.gen;
            return r;
        }
        if (it == g_rows.end()) {
            Row row;
            row.slot = slot;
            row.gen = NextGen(key);
            it = g_rows.emplace(key, row).first;
        }
        gen = it->second.gen;  // a re-grant to the holder keeps the row and its generation
    }
    r.granted = true;
    // A physical grant of the desk supersedes an FSM-hold entry (the pinger sat back down): the entry is theirs now.
    if (cause == GrantCause::Claim && key == kDeskClaim) desk_fsm_hold::Clear();
    if (s && s->connected()) SendClaim(s, key, slot, coop::net::claim_op::kClaim, gen);
    return r;
}

bool End(coop::net::Session* s, const std::wstring& key, EndWhy) {
    uint8_t slot = 0xFF;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_rows.find(key);
        if (it == g_rows.end()) return false;
        slot = it->second.slot;
        g_rows.erase(it);
    }
    if (s && s->connected()) SendClaim(s, key, slot, coop::net::claim_op::kRelease, 0);
    return true;
}

// CLIENT: the host's verdict names `slot` the holder of `key`.
void MirrorSet(const std::wstring& key, uint8_t slot, uint8_t gen) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Row& row = g_rows[key];
    row.slot = slot;
    row.gen = gen;
}

// CLIENT: the host's verdict frees `key` when `slot` still holds it.
void MirrorFree(const std::wstring& key, uint8_t slot) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    if (it != g_rows.end() && it->second.slot == slot) g_rows.erase(it);
}

void FlushTally() { g_malformed.Flush(coop::net::RefusalTally::Clock::now()); }

void Clear() {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_rows.clear();
    g_lastGen.clear();
    g_malformed.Clear();
}

}  // namespace claim_table

namespace {

// HOST: arbitrate a claim or release request and broadcast the verdict.
void OnHostClaim(coop::net::Session* s, const coop::net::DeviceClaimPayload& p, const std::wstring& key,
                 uint8_t senderSlot) {
    // Arbitration. Trust the transport sender slot, not the payload slot (a client cannot claim
    // on another's behalf).
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) {
        UE_LOGW("device_occupancy: claim from invalid senderSlot=%u -- dropping",
                static_cast<unsigned>(senderSlot));
        return;
    }
    if (p.op == coop::net::claim_op::kClaim) {
        const claim_table::GrantResult g =
            claim_table::Grant(s, key, senderSlot, claim_table::GrantCause::Claim);  // broadcasts the verdict (acks the winner)
        if (g.granted) {
            UE_LOGI("device_occupancy: HOST grants '%ls' to slot %u",
                    key.c_str(), static_cast<unsigned>(senderSlot));
        } else {
            // Held by someone else: a point-to-point loss notice to the requester only (the
            // table is unchanged for everyone else).
            UE_LOGI("device_occupancy: HOST denies '%ls' to slot %u (held by %u)",
                    key.c_str(), static_cast<unsigned>(senderSlot),
                    static_cast<unsigned>(g.holder));
            coop::net::DeviceClaimPayload reply{};
            WireKeyFromString(key, reply.key);
            reply.slot = g.holder;
            reply.op = coop::net::claim_op::kClaim;
            reply.gen = g.holderGen;
            s->SendReliableToSlot(senderSlot, coop::net::ReliableKind::DeviceClaim,
                                  &reply, sizeof(reply));
        }
    } else if (claim_table::Holder(key) == senderSlot) {
        UE_LOGI("device_occupancy: slot %u released '%ls'",
                static_cast<unsigned>(senderSlot), key.c_str());
        claim_table::End(s, key, claim_table::EndWhy::Release);  // broadcasts the release
    }
}

// CLIENT: mirror the host's verdicts.
void OnClientVerdict(const coop::net::DeviceClaimPayload& p, const std::wstring& key, uint8_t senderSlot) {
    // The client mirrors the host's verdicts. Trust-gated to the host (slot 0): claims are never
    // client-relayed, so any other sender is bogus.
    if (senderSlot != 0) {
        UE_LOGW("device_occupancy: DeviceClaim from non-host senderSlot=%u -- dropping",
                static_cast<unsigned>(senderSlot));
        return;
    }
    const uint8_t mySlot = LocalSlot();
    switch (p.op) {
    case coop::net::claim_op::kClaim:
        claim_table::MirrorSet(key, p.slot, p.gen);
        if (p.slot == mySlot) {
            NoteGrant(key, p.gen);  // the echo of this peer's own claim: the grant's generation
        } else {
            // The verdict names another slot while this peer holds the key: it lost the race.
            Lose(key, LoseWhy::Race, p.slot);
        }
        break;
    case coop::net::claim_op::kRelease:
        claim_table::MirrorFree(key, p.slot);
        break;
    case coop::net::claim_op::kEndRequest:
        // The host asks the holder to end the claim of that generation; a claim of another generation is not the
        // one the host means.
        if (GenIs(key, p.gen)) EndLocal(key);
        else UE_LOGI("device_occupancy: end request for '%ls' gen %u ignored -- not this peer's claim",
                     key.c_str(), static_cast<unsigned>(p.gen));
        break;
    case coop::net::claim_op::kEnded:
        claim_table::MirrorFree(key, p.slot);
        if (p.slot == mySlot && GenIs(key, p.gen)) Lose(key, LoseWhy::EndedByHost, 0xFF);
        break;
    case coop::net::claim_op::kRefused:
        Refused(key, p.reason);
        break;
    default:
        break;
    }
}

}  // namespace

void OnReliable(const coop::net::DeviceClaimPayload& p, uint8_t senderSlot) {
    auto* s = ActiveSession();
    if (!s) return;
    const std::wstring key = StringFromWireKey(p.key);
    if (key.empty()) return;
    if (s->role() == coop::net::Role::Host) {
        // A client may send a claim or a release; the other ops are the host's.
        if (p.op != coop::net::claim_op::kClaim && p.op != coop::net::claim_op::kRelease) {
            g_malformed.Note(senderSlot, p.op <= coop::net::claim_op::kRefused ? "an op only the host sends"
                                                                                : "an op that does not exist",
                             coop::net::RefusalTally::Clock::now());
            return;
        }
        OnHostClaim(s, p, key, senderSlot);
        return;
    }
    if (p.op > coop::net::claim_op::kRefused) return;

    OnClientVerdict(p, key, senderSlot);
}

uint8_t HolderOf(const wchar_t* key) { return claim_table::Holder(key); }

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = ActiveSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    struct Item {
        std::wstring key;
        uint8_t slot;
        uint8_t gen;
    };
    std::vector<Item> items;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        items.reserve(g_rows.size());
        for (auto& kv : g_rows) items.push_back({kv.first, kv.second.slot, kv.second.gen});
    }
    for (auto& it : items) {
        coop::net::DeviceClaimPayload p{};
        WireKeyFromString(it.key, p.key);
        p.slot = it.slot;
        p.op = coop::net::claim_op::kClaim;
        p.gen = it.gen;
        s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
    if (!items.empty())
        UE_LOGI("device_occupancy: connect-snapshot -- %zu live claim(s) to slot %d",
                items.size(), peerSlot);
}

void OnDisconnectForSlot(int slot) {
    auto* s = ActiveSession();
    desk_fsm_hold::ForgetSlot(slot);
    std::vector<std::wstring> dropped;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (auto& kv : g_rows)
            if (kv.second.slot == static_cast<uint8_t>(slot)) dropped.push_back(kv.first);
    }
    if (dropped.empty()) return;
    UE_LOGI("device_occupancy: slot %d left -- released %zu claim(s)", slot, dropped.size());
    const bool host = s && s->role() == coop::net::Role::Host;
    for (auto& key : dropped) {
        if (host) claim_table::End(s, key, claim_table::EndWhy::Leaver);  // the host also broadcasts the release
        else claim_table::MirrorFree(key, static_cast<uint8_t>(slot));
    }
}

}  // namespace coop::device_occupancy
