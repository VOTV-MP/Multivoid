// coop/props/prop_save_data_lane.cpp -- the record lane's send half: one body to every ready peer or to one slot, and the lane's
// operations for the per-peer feeder (coop/props/record_feeder). The codec, the park and the apply are prop_save_data.cpp's.

#include "coop/props/prop_save_data.h"
#include "coop/props/prop_save_data_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/disc_record_ceiling.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_record_awaits.h"
#include "coop/props/prop_stick_sync.h"  // StickPause
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"

#include <set>

namespace coop::prop_save_data {
namespace {

namespace PT = coop::prop_element_tracker;
namespace RF = coop::props::record_feeder;

coop::net::Session* g_session = nullptr;

// The keys whose over-bound record was said, one line each.
constexpr size_t kMaxOverBoundSaid = 256;
std::set<std::wstring> g_overBoundSaid;

RF::FeedKey RecordKey(const std::wstring& key) {
    RF::FeedKey k;
    k.lane = static_cast<uint8_t>(RF::Lane::Record);
    k.key = key;
    return k;
}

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

// The session ended: the keys said once start again.
void ResetSaid() { g_overBoundSaid.clear(); }

bool SendBody(coop::net::Session* s, int peerSlot, const std::wstring& key, const std::vector<uint8_t>& body,
              const RF::Kept* kept) {
    // The lane's bound is the stream's, by direction (a client's to the host is the smaller): a body over it is not sent, and
    // not cut either, since half a record through loadData is worse than none. One line per key. The drill's 32 KB red keeps the
    // ceiling the lane had before the stream: a body over it is refused as it was.
    const size_t cap = coop::disc_record::CeilingRed() ? coop::disc_record::MaxBodyBytes()
                                                       : (PT::SessionIsHost() ? RF::kMaxRawBytes : RF::kClientMaxRawBytes);
    if (body.size() > cap) {
        if (g_overBoundSaid.size() >= kMaxOverBoundSaid) g_overBoundSaid.clear();   // turns over, never quiet
        if (g_overBoundSaid.insert(key).second)
            UE_LOGW("prop_save_data: record for key '%ls' is %zu B, over the %zu B a stream may carry -- not sent (said once per "
                    "key); that prop's state stays where it is", key.c_str(), body.size(), cap);
        return false;
    }
    const RF::SendResult r = RF::Send(s, peerSlot, RecordKey(key), body, KindNow(), &NextBlobSeq, peerSlot < 0, kept);
    for (int i = 0; i < r.refusedCount; ++i) NoteRefused(key, r.refused[i]);
    return r.ok;
}

bool AllHeld(coop::net::Session* s, int peerSlot, const std::wstring& key) {
    return RF::AllHeld(s, peerSlot, RecordKey(key), peerSlot < 0);
}

}  // namespace internal
bool ApplyParkedBeforeTake(void* actor) {
    static const bool sOff = coop::config::ResolveFlag(coop::config_registry::rows::disc_take_red);   // [dev] the red
    if (sOff || !actor || !Covers(actor)) return false;
    // The take can still be refused (a full pocket), and a wall prop's loadData sticks a gripped one to the wall beside it,
    // which refuses the take by itself. The data lands and the prop stays in the grip.
    const coop::prop_stick_sync::StickPause unstuck(actor);
    return ApplyParked(actor, ue_wrap::prop::GetKeyString(actor));
}

}  // namespace coop::prop_save_data
