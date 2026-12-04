// coop/interactables/claim_table.cpp -- the device claim table: the host's arbitration and the client's mirror of it.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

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

// The busy table: claim key to holding peer slot. On the host this is the authoritative
// arbitration table; on a client it is the host-broadcast mirror the deny gate reads. All
// access is game-thread serial (the pump tick, the feed drain, the observers); the mutex is
// defensive.
std::mutex g_mutex;
std::unordered_map<std::wstring, uint8_t> g_busy;

}  // namespace

namespace claim_table {

std::mutex& Mutex() { return g_mutex; }

std::unordered_map<std::wstring, uint8_t>& Busy() { return g_busy; }

bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_busy.find(key);
    if (it == g_busy.end()) return false;
    if (holder) *holder = it->second;
    return it->second != mySlot;
}

void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, bool busy) {
    coop::net::DeviceClaimPayload p{};
    WireKeyFromString(key, p.key);
    p.slot = slot;
    p.busy = busy ? 1 : 0;
    if (s->role() == coop::net::Role::Host) {
        s->SendReliable(coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));  // broadcast
    } else {
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
}

void Clear() {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_busy.clear();
}

}  // namespace claim_table

using claim_table::SendClaim;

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
    if (p.busy) {
        uint8_t cur = 0xFF;
        bool free = true;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_busy.find(key);
            if (it != g_busy.end()) { cur = it->second; free = false; }
            if (free || cur == senderSlot) g_busy[key] = senderSlot;
        }
        if (free || cur == senderSlot) {
            // A physical grant of the desk supersedes an FSM-hold entry (the pinger sat back
            // down): the entry is theirs now.
            if (desk_fsm_hold::Active() && key == kDeskClaim) desk_fsm_hold::Clear();
            UE_LOGI("device_occupancy: HOST grants '%ls' to slot %u",
                    key.c_str(), static_cast<unsigned>(senderSlot));
            SendClaim(s, key, senderSlot, true);  // broadcast the verdict (acks the winner)
        } else {
            // Held by someone else: a point-to-point loss notice to the requester only (the
            // table is unchanged for everyone else).
            UE_LOGI("device_occupancy: HOST denies '%ls' to slot %u (held by %u)",
                    key.c_str(), static_cast<unsigned>(senderSlot),
                    static_cast<unsigned>(cur));
            coop::net::DeviceClaimPayload reply{};
            WireKeyFromString(key, reply.key);
            reply.slot = cur;
            reply.busy = 1;
            s->SendReliableToSlot(senderSlot, coop::net::ReliableKind::DeviceClaim,
                                  &reply, sizeof(reply));
        }
    } else {
        bool held = false;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_busy.find(key);
            if (it != g_busy.end() && it->second == senderSlot) {
                g_busy.erase(it);
                held = true;
            }
        }
        if (held) {
            UE_LOGI("device_occupancy: slot %u released '%ls'",
                    static_cast<unsigned>(senderSlot), key.c_str());
            SendClaim(s, key, senderSlot, false);  // broadcast the release
        }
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
    if (p.busy) {
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_busy[key] = p.slot;
        }
        LostRace(p, key, mySlot);
    } else {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_busy.find(key);
        if (it != g_busy.end() && it->second == p.slot) g_busy.erase(it);
    }
}

}  // namespace

void OnReliable(const coop::net::DeviceClaimPayload& p, uint8_t senderSlot) {
    auto* s = ActiveSession();
    if (!s) return;
    const std::wstring key = StringFromWireKey(p.key);
    if (key.empty()) return;
    if (p.busy != 0 && p.busy != 1) return;

    if (s->role() == coop::net::Role::Host) {
        OnHostClaim(s, p, key, senderSlot);
        return;
    }

    OnClientVerdict(p, key, senderSlot);
}

uint8_t HolderOf(const wchar_t* key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_busy.find(key);
    return it == g_busy.end() ? 0xFF : it->second;
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = ActiveSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    std::vector<std::pair<std::wstring, uint8_t>> items;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        items.reserve(g_busy.size());
        for (auto& kv : g_busy) items.emplace_back(kv.first, kv.second);
    }
    for (auto& it : items) {
        coop::net::DeviceClaimPayload p{};
        WireKeyFromString(it.first, p.key);
        p.slot = it.second;
        p.busy = 1;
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
        for (auto it = g_busy.begin(); it != g_busy.end();) {
            if (it->second == static_cast<uint8_t>(slot)) {
                dropped.push_back(it->first);
                it = g_busy.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (dropped.empty()) return;
    UE_LOGI("device_occupancy: slot %d left -- released %zu claim(s)", slot, dropped.size());
    if (s && s->role() == coop::net::Role::Host && s->connected()) {
        for (auto& key : dropped) SendClaim(s, key, static_cast<uint8_t>(slot), false);
    }
}

}  // namespace coop::device_occupancy
