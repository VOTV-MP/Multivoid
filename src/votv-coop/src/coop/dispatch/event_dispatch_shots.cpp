// coop/dispatch/event_dispatch_shots.cpp -- a client's gun shot and what its hits counted, and the host's cue for a judged
// shot: ShotReport and ShotHit (client to host, handed to coop::shots::OnReport and OnHit) and ShotCue (host to clients,
// handed to coop::shots::OnCue). This is the receive boundary of the three: the role, the sender, the length, and every
// field, before any queue, and each refusal is counted by the lane (coop/shots/shot_wire). GarbageShot (client to host),
// a client's garbage gun, is handed to coop::garbage_gun_sync::OnAsk. The switch below is the family's
// membership declaration; nothing re-lists it. Family contract per coop/dispatch/event_dispatch.h: returns true iff
// msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"  // kInvalidId
#include "coop/props/garbage_gun_sync.h"  // a client's garbage gun, asked of the host
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_wire.h"

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace coop::event_feed {
namespace {

constexpr uint8_t kUnknownSlot = 0xFF;

// The largest damage or impulse part a hit may carry: the bound of a HitIntent (event_dispatch_intent.cpp).
constexpr float kMaxHitValue = 1e7f;

uint8_t SlotOf(const net::Session::ReliableMessage& msg) {
    return (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers) ? static_cast<uint8_t>(msg.senderPeerSlot)
                                                                              : kUnknownSlot;
}

// Developer red arm: the impulse's magnitude bound is not applied, so an entry of 1e9 reaches the judge. A part that is
// not finite is still refused.
bool ImpactBoundOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_impact_bound_off);
    return s;
}

bool PointOk(const float (&v)[3], float limit = net::kMaxCoord) {
    for (float c : v)
        if (!std::isfinite(c) || std::fabs(c) > limit) return false;
    return true;
}

// A non-finite part makes the length NaN, which fails both compares.
bool DirOk(const float (&d)[3]) {
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return len >= shots::kDirMinLen && len <= shots::kDirMaxLen;
}

bool RotationOk(const float (&rotation)[3]) {
    for (float angle : rotation)
        if (!std::isfinite(angle) || std::fabs(angle) > 180.f) return false;
    return true;
}

bool PartOk(float v) { return std::isfinite(v) && std::fabs(v) <= kMaxHitValue; }

bool ImpactPartOk(float v) { return ImpactBoundOff() ? std::isfinite(v) : PartOk(v); }

// One entry's fields; `row` is the report's row, null for a ShotHit, which names its shot by number alone (the shot's
// row is the judge's).
const char* EntryRefusal(const net::ShotHitEntry& e, const shots::Row* row) {
    if (e.targetEid == coop::element::kInvalidId) return "hit entry names no target";
    if (!PartOk(e.damage) || e.damage < 0.f) return "hit entry damage out of range";
    if (!ImpactPartOk(e.impact[0]) || !ImpactPartOk(e.impact[1]) || !ImpactPartOk(e.impact[2]))
        return "hit entry impact out of range";
    if (!PointOk(e.hitLoc)) return "hit entry point out of range";
    if (e.pad != 0) return "hit entry padding set";
    if (e.count == 0) return "hit entry count of 0";
    if (row && e.count > row->hitsPerShot) return "hit entry count over the row's shot";
    return nullptr;
}

const char* EntriesRefusal(const net::ShotHitEntry* hits, uint8_t n, const shots::Row* row) {
    for (uint8_t i = 0; i < n; ++i)
        if (const char* why = EntryRefusal(hits[i], row)) return why;
    return nullptr;
}

// Reads a ShotReport into `p` (zero-filled past the entries the wire carried); the refusal, or null.
const char* ReadReport(const net::Session::ReliableMessage& msg, net::ShotReportPayload& p) {
    constexpr size_t kHead = offsetof(net::ShotReportPayload, hits);
    if (msg.payloadLen < kHead) return "ShotReport shorter than its fixed part";
    std::memcpy(&p, msg.payload, kHead);
    if (p.nHits > net::kShotReportMaxHits) return "ShotReport hit count over its cap";
    if (msg.payloadLen != kHead + sizeof(net::ShotHitEntry) * p.nHits)
        return "ShotReport length does not match its hit count";
    std::memcpy(p.hits, msg.payload + kHead, sizeof(net::ShotHitEntry) * p.nHits);
    if (p.shotSeq == 0) return "ShotReport seq of 0";   // 0 is the wire's "no shot"
    const shots::Row* row = shots::FindRow(p.row);
    if (!row) return "ShotReport row not in the table";
    if (!PointOk(p.origin) || !PointOk(p.end)) return "ShotReport point out of range";
    if (p.row == shots::kRpgRow && !RotationOk(p.end)) return "ShotReport invalid RPG rotation";
    if (!DirOk(p.dir)) return "ShotReport direction is not a unit vector";
    return EntriesRefusal(p.hits, p.nHits, row);
}

// Reads a ShotHit into `p`; the refusal, or null.
const char* ReadHit(const net::Session::ReliableMessage& msg, net::ShotHitPayload& p) {
    constexpr size_t kHead = offsetof(net::ShotHitPayload, hits);
    if (msg.payloadLen < kHead) return "ShotHit shorter than its fixed part";
    std::memcpy(&p, msg.payload, kHead);
    if (p.shotSeq == 0) return "ShotHit seq of 0";
    // A RETIRE names its shot and nothing else: no entries, and no other flag.
    if (p.flags == net::kShotHitRetire) {
        if (p.nHits != 0 || msg.payloadLen != kHead) return "ShotHit retire carries entries";
        return nullptr;
    }
    if (p.flags != 0) return "ShotHit reserved flags set";
    if (p.nHits == 0) return "ShotHit carries no entry";
    if (p.nHits > net::kShotHitMaxHits) return "ShotHit hit count over its cap";
    if (msg.payloadLen != kHead + sizeof(net::ShotHitEntry) * p.nHits)
        return "ShotHit length does not match its hit count";
    std::memcpy(p.hits, msg.payload + kHead, sizeof(net::ShotHitEntry) * p.nHits);
    return EntriesRefusal(p.hits, p.nHits, nullptr);
}

// Reads a ShotCue into `p`; the refusal, or null.
const char* ReadCue(const net::Session::ReliableMessage& msg, net::ShotCuePayload& p) {
    if (msg.payloadLen != sizeof(p)) return "ShotCue length is not its size";
    std::memcpy(&p, msg.payload, sizeof(p));
    if ((p.flags & ~(net::kShotCueSpent | net::kShotCueAlt | net::kShotCueRpgReplay)) != 0)
        return "ShotCue reserved flags set";
    if ((p.flags & net::kShotCueRpgReplay) && (p.row != shots::kRpgRow || p.flags != net::kShotCueRpgReplay))
        return "ShotCue invalid RPG replay";
    if (!(p.flags & net::kShotCueRpgReplay) && p.rpgSample != 0) return "ShotCue unexpected RPG sample";
    if (p.shotSeq == 0) return "ShotCue seq of 0";
    if (!shots::FindRow(p.row)) return "ShotCue row not in the table";
    if (p.slot >= net::kMaxPeers) return "ShotCue shooter slot out of range";
    const float originLimit = (p.flags & net::kShotCueRpgReplay) ? std::numeric_limits<float>::max() : net::kMaxCoord;
    if (!PointOk(p.origin, originLimit) || !PointOk(p.end)) return "ShotCue point out of range";
    if (p.row == shots::kRpgRow && !RotationOk(p.end)) return "ShotCue invalid RPG rotation";
    if (!DirOk(p.dir)) return "ShotCue direction is not a unit vector";
    return nullptr;
}

// Reads a ShotEffect into `p`; the refusal, or null. The row must be an effect row whose effect is an add with a look to show.
const char* ReadEffectLook(const net::Session::ReliableMessage& msg, net::ShotEffectPayload& p) {
    if (msg.payloadLen != sizeof(p)) return "ShotEffect length is not its size";
    std::memcpy(&p, msg.payload, sizeof(p));
    if (p.shotSeq == 0) return "ShotEffect seq of 0";
    const shots::Row* row = shots::FindRow(p.row);
    if (!row || row->hosted != shots::HostedMode::Effect || !row->effect) return "ShotEffect row is not an effect row";
    if (row->effect->kind != shots::EffectKind::AddComponent || !row->effect->lookEmitter) return "ShotEffect row has no look to show";
    if (p.shooterSlot >= net::kMaxPeers) return "ShotEffect shooter slot out of range";
    if (p.targetEid == coop::element::kInvalidId) return "ShotEffect names no target";
    return nullptr;
}

}  // namespace

bool HandleShotsEvent(net::Session& session,
                      const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::ShotReport: {
        // CLIENT->HOST: a shot a client's gun fired. Never relayed. coop::shots.
        if (session.role() != net::Role::Host) {
            shots::NoteRefused(SlotOf(msg), "ShotReport received on a client");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            shots::NoteRefused(SlotOf(msg), "ShotReport from a slot that is not a client's");
            break;
        }
        net::ShotReportPayload p{};
        if (const char* why = ReadReport(msg, p)) {
            shots::NoteRefused(SlotOf(msg), why);
            break;
        }
        shots::OnReport(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::ShotHit: {
        // CLIENT->HOST: more hits of a shot a client reported. Never relayed. coop::shots.
        if (session.role() != net::Role::Host) {
            shots::NoteRefused(SlotOf(msg), "ShotHit received on a client");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            shots::NoteRefused(SlotOf(msg), "ShotHit from a slot that is not a client's");
            break;
        }
        net::ShotHitPayload p{};
        if (const char* why = ReadHit(msg, p)) {
            shots::NoteRefused(SlotOf(msg), why);
            break;
        }
        shots::OnHit(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::ShotCue: {
        // HOST->CLIENTS: a shot the host judged. Never relayed. coop::shots.
        if (session.role() != net::Role::Client) {
            shots::NoteRefused(SlotOf(msg), "ShotCue received on the host");
            break;
        }
        if (msg.senderPeerSlot != 0) {
            shots::NoteRefused(SlotOf(msg), "ShotCue not from the host's connection");
            break;
        }
        net::ShotCuePayload p{};
        if (const char* why = ReadCue(msg, p)) {
            shots::NoteRefused(SlotOf(msg), why);
            break;
        }
        shots::OnCue(p);
        break;
    }
    case net::ReliableKind::ShotEffect: {
        // HOST->CLIENTS: the look of an effect the host made on a prop. Never relayed. coop::shots.
        if (session.role() != net::Role::Client) {
            shots::NoteRefused(SlotOf(msg), "ShotEffect received on the host");
            break;
        }
        if (msg.senderPeerSlot != 0) {
            shots::NoteRefused(SlotOf(msg), "ShotEffect not from the host's connection");
            break;
        }
        net::ShotEffectPayload p{};
        if (const char* why = ReadEffectLook(msg, p)) {
            shots::NoteRefused(SlotOf(msg), why);
            break;
        }
        shots::OnEffect(p);
        break;
    }
    case net::ReliableKind::GarbageShot: {
        // CLIENT->HOST: the garbage gun's camera place and forward. Never relayed. The judge is the lane's.
        const bool fromClient = msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers;
        net::GarbageShotPayload p{};
        if (session.role() != net::Role::Host || !fromClient || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: GarbageShot dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        const float len = std::sqrt(p.fx * p.fx + p.fy * p.fy + p.fz * p.fz);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || std::fabs(p.x) > net::kMaxCoord ||
            std::fabs(p.y) > net::kMaxCoord || std::fabs(p.z) > net::kMaxCoord || !(std::fabs(len - 1.f) < 0.01f)) {
            UE_LOGW("event_feed: GarbageShot from slot %d dropped (a place or a forward that is no unit vector)",
                    msg.senderPeerSlot);
            break;
        }
        coop::garbage_gun_sync::OnAsk(p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    default:
        return false;  // not a shots kind -> event_feed tries the next family
    }
    return true;  // a shots kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
