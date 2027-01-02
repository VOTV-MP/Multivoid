// coop/dispatch/event_dispatch_prop_life.cpp -- a prop's beginning and its end: PropSpawn and PropDestroy. Each case
// validates at the trust boundary and hands off to its module (coop/props/remote_prop_spawn, coop/props/remote_prop).
// The switch below is the family's membership declaration; nothing re-lists it. Family contract per
// coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"
#include "coop/session/join_progress.h"
#include "coop/dev/dronesack_drill.h"  // NoteWirePropDestroy (the drone sack drill's record)
#include "coop/dev/end_drill.h"        // the two destroys' arrivals (the end drill's count)
#include "coop/dev/pile_take_drill.h"  // NoteWireSpawn (the pile take drill's count of pieces)
#include "coop/element/quiescence_drain.h"  // the pending position corrections
#include "coop/items/money_counts.h"      // a guest's money item born here, or taken back
#include "coop/net/wire_key_util.h"
#include "coop/props/placed_end_wait.h"  // a spawn of a prop this client took back
#include "coop/props/prop_element_tracker.h"  // SessionIsHost
#include "coop/props/remote_prop.h"
#include "coop/props/remote_prop_spawn.h"
#include "coop/props/bracket_position_wait.h"  // OnDestroy: a destroy of a waiting spawn

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace coop::event_feed {

namespace {

void ApplySpawn(const net::PropSpawnPayload& p, int senderPeerSlot, void* localPlayer) {
    // The host saying an identity is alive now retires that identity's deferred destroy. PropSpawn
    // and PropDestroy share the Default lane in order, and the host's snapshot drain re-validates
    // liveness per row, so a spawn received after a destroy is newer: applying the older destroy at
    // quiescence would kill the re-creation. Taken here, at the wire edge, since OnSpawn is also
    // replayed with an older arrival's payload (kerfur adoption), which proves nothing about order.
    // The deferred table is the client's.
    if (!coop::prop_element_tracker::SessionIsHost())
        coop::element::quiescence_drain::RetirePendingDestroyFor(p);
    remote_prop_spawn::OnSpawn(p, senderPeerSlot, localPlayer);
    coop::dev::pile_take_drill::NoteWireSpawn(p, senderPeerSlot);   // [dev] a latched read when off
    // Advance the join loading bar; outside a join this is one relaxed atomic load.
    coop::join_progress::NotePropApplied();
}

}  // namespace

bool HandlePropLifeEvent(net::Session& session, const net::Session::ReliableMessage& msg, void* localPlayer) {
    switch (msg.kind) {
    case net::ReliableKind::PropSpawn: {
        // A peer dropped an item: a matching prop is spawned locally, so later PropPose updates
        // resolve.
        if (msg.payloadLen < sizeof(net::PropSpawnPayload)) {
            UE_LOGW("event_feed: PropSpawn payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropSpawnPayload));
            break;
        }
        net::PropSpawnPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // All 18 floats (location, rotation, scale, two velocities, the save-time match key)
        // checked: a NaN match key would slip past the twin-destroy's distance guard (NaN compares
        // false) and destroy a wrong native pile. The match key is zero on an unstamped payload, so
        // checking all 18 is always safe.
        const float vals[18] = {
            p.locX, p.locY, p.locZ,
            p.rotPitch, p.rotYaw, p.rotRoll,
            p.scaleX, p.scaleY, p.scaleZ,
            p.initLinVelX, p.initLinVelY, p.initLinVelZ,
            p.initAngVelX, p.initAngVelY, p.initAngVelZ,
            p.matchX, p.matchY, p.matchZ  // the save-time match key
        };
        bool finite = true;
        for (int i = 0; i < 18; ++i) {
            if (!std::isfinite(vals[i])) { finite = false; break; }
        }
        if (!finite) {
            UE_LOGW("event_feed: PropSpawn floats non-finite -- dropping");
            break;
        }
        constexpr float kMaxCoord = 1.0e6f;
        constexpr float kMaxVel   = 1.0e6f;
        if (std::fabs(p.locX) > kMaxCoord || std::fabs(p.locY) > kMaxCoord ||
            std::fabs(p.locZ) > kMaxCoord) {
            UE_LOGW("event_feed: PropSpawn location out of bounds (%.1f, %.1f, %.1f)",
                    p.locX, p.locY, p.locZ);
            break;
        }
        if (std::fabs(p.initLinVelX) > kMaxVel || std::fabs(p.initLinVelY) > kMaxVel ||
            std::fabs(p.initLinVelZ) > kMaxVel ||
            std::fabs(p.initAngVelX) > kMaxVel || std::fabs(p.initAngVelY) > kMaxVel ||
            std::fabs(p.initAngVelZ) > kMaxVel) {
            UE_LOGW("event_feed: PropSpawn velocity out of bounds");
            break;
        }
        // The class and key lengths, clamped to the struct caps; the sender could lie.
        if (p.className.len > 63) {
            UE_LOGW("event_feed: PropSpawn className.len=%u > 63 -- dropping", p.className.len);
            break;
        }
        if (p.key.len > 31) {
            UE_LOGW("event_feed: PropSpawn key.len=%u > 31 -- dropping", p.key.len);
            break;
        }
        // The eid range. A client may only allocate in its own peer range (a client-sourced
        // PropSpawn carries a peer-range eid), and an eid outside its sender's range is forged or a
        // relay loop and must not reach the allocator. The host may send either range: a snapshot
        // bracket re-expresses existing entities, client-born ones included, and a re-bracket (a
        // cave travel, a host save load) must re-express a client's own dropped items back to it,
        // or the adoption sweep would destroy them as unclaimed.
        if (msg.senderPeerSlot >= 0) {
            const bool senderIsHost = (msg.senderPeerSlot == 0);
            const bool ok = senderIsHost
                ? (coop::element::Registry::IsAllowedHostAllocatedEid(p.elementId) ||
                   coop::element::Registry::IsAllowedPeerAllocatedEid(p.elementId))
                : coop::element::Registry::IsAllowedPeerAllocatedEid(p.elementId);
            if (!ok) {
                UE_LOGW("event_feed: PropSpawn elementId=0x%08x out of allowed "
                        "%s range (senderPeerSlot=%d) -- dropping",
                        p.elementId,
                        senderIsHost ? "host(any)" : "peer",
                        msg.senderPeerSlot);
                break;
            }
        }
        // Stale-generation defence lives in the packet header's sender epoch, latched in
        // Session::HandleMessage.
        // A prop this client placed and took back is judged by the host's answer, not by its key.
        if (session.role() == net::Role::Client && coop::props::placed_end_wait::Hold(p)) break;
        // A guest's: a money item is born here only out of the host's count for it (coop/items/money_counts).
        if (session.role() == net::Role::Host && msg.senderPeerSlot > 0) {
            namespace MC = coop::money_counts;
            const uint8_t slot = static_cast<uint8_t>(msg.senderPeerSlot);
            const std::wstring key = coop::net::StringFromWireKey(p.key), name = coop::net::StringFromWireKey(p.propName);
            const MC::Announced money = MC::JudgeAnnounced(slot, key, name);
            if (money == MC::Announced::Refused) break;
            ApplySpawn(p, msg.senderPeerSlot, localPlayer);
            if (money == MC::Announced::New) MC::SpendAnnounced(slot, key, name);
            break;
        }
        ApplySpawn(p, msg.senderPeerSlot, localPlayer);
        break;
    }
    case net::ReliableKind::PropDestroy: {
        // A peer destroyed a prop: the matching local actor is destroyed, echo-suppressed so it
        // does not bounce back. Trust: with a bidirectional destroy a client can command the host
        // to destroy any prop by key. Accepted for cooperative play among trusted peers; an
        // authority model (the host validating against world state) is the mitigation if that
        // changes.
        if (msg.payloadLen < sizeof(net::PropDestroyPayload)) {
            UE_LOGW("event_feed: PropDestroy payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropDestroyPayload));
            break;
        }
        net::PropDestroyPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > 31) {
            UE_LOGW("event_feed: PropDestroy key.len=%u > 31 -- dropping", p.key.len);
            break;
        }
        // The eid range: a destroy is not an allocation, it references an existing shared entity
        // the other peer may have allocated (whoever grabs a shared pile broadcasts its destroy by
        // an eid in the original owner's range), so either range is accepted; only an id in neither
        // is rejected.
        if (p.elementId != 0 && p.elementId != coop::element::kInvalidId &&
            !coop::element::Registry::IsAllowedHostAllocatedEid(p.elementId) &&
            !coop::element::Registry::IsAllowedPeerAllocatedEid(p.elementId)) {
            UE_LOGW("event_feed: PropDestroy elementId=0x%08x not a valid allocated id "
                    "(out of both ranges) -- dropping", p.elementId);
            break;
        }
        if (session.role() == net::Role::Client && msg.senderPeerSlot == 0 &&
            (p.flags & net::propdestroy_flags::kAnswersKeyOnly)) {
            // The element is ended by its id alone: its key may name a prop this client has placed since.
            net::PropDestroyPayload byId{};
            byId.elementId = p.elementId;
            if (byId.elementId != 0) {
                coop::props::bracket_position_wait::OnDestroy(byId.elementId, byId.key);
                remote_prop::OnDestroy(byId, localPlayer, msg.senderPeerSlot);
            }
            for (const net::PropSpawnPayload& kept : coop::props::placed_end_wait::TakeAnswered(p))
                ApplySpawn(kept, msg.senderPeerSlot, localPlayer);
            break;
        }
        // localPlayer is passed so OnDestroy can release a held physics-handle grab of the doomed
        // actor before K2_DestroyActor; the handle would otherwise read a dangling component next
        // frame.
        coop::dev::dronesack_drill::NoteWirePropDestroy(p.elementId, p.key.data, p.key.len, msg.senderPeerSlot);
        coop::dev::end_drill::NoteWirePropDestroy(p.elementId);   // [dev] the end drill's count, a latched read when off
        // A spawn waiting for the snapshot bracket's end is dropped by its own eid, or by its key for a key-only destroy.
        coop::props::bracket_position_wait::OnDestroy(p.elementId, p.key);
        if (coop::props::placed_end_wait::OnElementEnded(p.elementId)) break;   // a client's; nothing waits on the host
        // A client that places a prop and takes it back (a pocket, a reel into its slot) before the host's spawn of it is there
        // names no element. Money taken back so, a container's too, is counted again, read before the destroy ends the prop.
        const bool tookBack = session.role() == net::Role::Host && msg.senderPeerSlot > 0 && p.elementId == 0 && p.key.len != 0;
        const std::vector<std::wstring> taken =
            tookBack ? coop::money_counts::MoneyUnderKey(coop::net::StringFromWireKey(p.key)) : std::vector<std::wstring>();
        const coop::element::ElementId ended = remote_prop::OnDestroy(p, localPlayer, msg.senderPeerSlot);
        // It gets the answer, which its wait judges that spawn by (coop/props/placed_end_wait). The others get the end by its
        // element, behind the spawn on the same lane, since the relayed destroy may have overtaken it.
        if (tookBack) {
            net::PropDestroyPayload answer{};
            answer.key = p.key;
            answer.elementId = ended == coop::element::kInvalidId ? 0u : ended;
            answer.flags = net::propdestroy_flags::kAnswersKeyOnly;
            session.SendReliableToSlot(msg.senderPeerSlot, net::ReliableKind::PropDestroy, &answer, sizeof(answer));
            if (answer.elementId != 0) {
                for (const std::wstring& name : taken)
                    coop::money_counts::Add(static_cast<uint8_t>(msg.senderPeerSlot), name, "a placed item taken back");
                net::PropDestroyPayload gone{};
                gone.elementId = answer.elementId;
                session.SendReliable(net::ReliableKind::PropDestroy, &gone, sizeof(gone), msg.senderPeerSlot);
                UE_LOGI("event_feed: slot %d took back a placed prop before its element reached them -- eid=%u ended for all",
                        static_cast<int>(msg.senderPeerSlot), static_cast<unsigned>(ended));
            }
        }
        break;
    }
    default:
        return false;
    }
    return true;
}

}  // namespace coop::event_feed
