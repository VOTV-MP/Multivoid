// coop/props/prop_save_data_lane.cpp -- the record lane's send half: one body to every ready peer or to one slot, and the lane's
// operations for the per-peer feeder (coop/props/record_feeder). The codec, the park and the apply are prop_save_data.cpp's.

#include "coop/props/prop_save_data.h"
#include "coop/props/prop_save_data_internal.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/disc_record_ceiling.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_record_awaits.h"
#include "ue_wrap/core/log.h"

namespace coop::prop_save_data {
namespace {

namespace PT = coop::prop_element_tracker;
namespace RF = coop::props::record_feeder;

coop::net::Session* g_session = nullptr;

coop::net::ReliableKind KindNow() {
    return PT::SessionIsHost() ? coop::net::ReliableKind::PropSaveData : coop::net::ReliableKind::PropSaveDataIntent;
}

// The feeder's capture: the key's record from the live prop, no sending. False while the prop cannot be read now or its author's
// own record is still owed.
bool LaneCapture(const RF::FeedKey& k, std::vector<uint8_t>& body, RF::SendHead& head) {
    void* actor = nullptr;
    if (coop::prop_key_index::Resolve(k.key, &actor) != coop::prop_key_index::Read::Hit) return false;
    if (coop::prop_record_awaits::StillAwaited(k.key) || !Covers(actor)) return false;
    head.kind = KindNow();
    return internal::CaptureBody(actor, k.key, body);
}

bool LaneSendSmall(int slot, const RF::FeedKey&, const std::vector<uint8_t>& body, const RF::SendHead& head) {
    return g_session && coop::blob_chunks::SendBlobToSlot(g_session, slot, head.kind, internal::NextBlobSeq(), body);
}

// A prop that is gone leaves the feeder; one the index cannot answer for yet stays.
bool LaneAlive(const RF::FeedKey& k) {
    void* actor = nullptr;
    return coop::prop_key_index::Resolve(k.key, &actor) != coop::prop_key_index::Read::Miss;
}

size_t LaneCeiling() { return coop::disc_record::MaxBodyBytes(); }

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    RF::LaneOps ops;
    ops.capture = &LaneCapture;
    ops.sendSmall = &LaneSendSmall;
    ops.alive = &LaneAlive;
    ops.smallCeiling = &LaneCeiling;
    RF::RegisterLane(RF::Lane::Record, ops);
}

namespace internal {

bool SendBody(coop::net::Session* s, int peerSlot, const std::wstring& key, const std::vector<uint8_t>& body) {
    if (body.size() > coop::disc_record::MaxBodyBytes()) {
        UE_LOGW("prop_save_data: record for key '%ls' is %zu B, over the %zu cap -- REFUSED, not "
                "truncated; that prop's state stays where it is. If this fires on a legitimate "
                "prop the cap is wrong, not the prop.",
                key.c_str(), body.size(), coop::disc_record::MaxBodyBytes());
        return false;
    }
    const coop::net::ReliableKind kind = KindNow();
    const bool ok = (peerSlot < 0)
        ? coop::blob_chunks::SendBlob(s, kind, NextBlobSeq(), body)
        : coop::blob_chunks::SendBlobToSlot(s, peerSlot, kind, NextBlobSeq(), body);
    if (!ok) NoteRefused(key, peerSlot);
    return ok;
}

}  // namespace internal
}  // namespace coop::prop_save_data
