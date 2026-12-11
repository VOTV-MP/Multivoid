// coop/props/record_bulk_sink.cpp -- see coop/props/record_bulk_sink.h.

#include "coop/props/record_bulk_sink.h"

#include "coop/net/bulk/bulk_types.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/container_slice_wire.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_save_data_internal.h"
#include "coop/props/record_feeder.h"
#include "coop/props/remote_prop.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"

#include <memory>
#include <set>

namespace coop::props::record_bulk_sink {

namespace B  = coop::net::bulk;
namespace RF = coop::props::record_feeder;
namespace cw = coop::props::container_slice_wire;

namespace {

coop::net::Session* g_session = nullptr;

// Keys of props a peer's destroy took here and that no prop holds since; a stream for one is for a dead prop. Bounded: past the
// bound it turns over, which only lets one stale record park, as it would have before.
constexpr size_t kMaxDestroyed = 256;
std::set<std::wstring> g_destroyed;

bool LaneKnown(const uint8_t* meta) {
    if (meta[0] > static_cast<uint8_t>(RF::Lane::Contents)) return false;
    for (unsigned i = 1; i < B::kMetaBytes; ++i)
        if (meta[i] != 0) return false;   // the meta is its lane byte and nothing else
    return true;
}

class RecordSink final : public B::Sink {
public:
    // Net thread, under the receiver's table lock: the Begin's own announcement only. A client's stream to the host is held to
    // the smaller bound before any chunk; the host's to a client, and the inflate, to the type's.
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        if (!LaneKnown(ref.meta)) return B::Reason::SinkRefused;
        const uint32_t cap = ref.slot != 0 ? RF::kClientMaxRawBytes : RF::kMaxRawBytes;
        return ref.rawBytes > cap ? B::Reason::Bound : B::kAdmitted;
    }

    // Worker thread, no game state: the lane's head alone. Its body is parsed by the lane's own ingest at the apply.
    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        if (ref.meta[0] == static_cast<uint8_t>(RF::Lane::Record)) {
            if (coop::prop_save_data::internal::HeadKey(raw).empty()) return {};
        } else {
            size_t o = 0;
            uint16_t count = 0;
            uint8_t flags = 0;
            uint32_t eid = 0;
            if (!cw::ParseHeader(raw, o, eid, count, flags) || eid == 0) return {};
        }
        // The lane's apply is a dispatch into the game's own load of the record or the container's records: one a tick.
        return B::Result{true, std::make_shared<B::Bytes>(raw), true};
    }

    // Game thread. False is a failed step: the stream ends sink-refused and Aborted does not follow.
    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        const B::Bytes* const body = static_cast<const B::Bytes*>(result.data.get());
        if (!body || !g_session || ref.slot < 0) return false;
        const uint8_t slot = static_cast<uint8_t>(ref.slot);
        if (ref.meta[0] != static_cast<uint8_t>(RF::Lane::Record)) return coop::props::container_contents_sync::OnBulkBlob(*body, slot);
        const std::wstring key = coop::prop_save_data::internal::HeadKey(*body);
        if (key.empty()) return false;
        if (g_destroyed.count(key) != 0 && !coop::prop_key_index::Find(key)) {
            UE_LOGI("record_bulk_sink: the record for key '%ls' is for a prop destroyed here -- dropped, not parked", key.c_str());
            return true;
        }
        return coop::prop_save_data::OnBulkBody(*g_session, *body, slot);
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        UE_LOGI("record_bulk_sink: a stream from slot %d (lane %u) ended without its apply: %s", ref.slot,
                static_cast<unsigned>(ref.meta[0]), B::ReasonName(why));
    }
};
RecordSink g_sink;

// A peer's destroy of a prop, as this peer applies it: the key is recorded and a record parked for it goes.
void OnDestroyHeard(int, void* actor) {
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (key.empty()) return;
    if (g_destroyed.size() >= kMaxDestroyed) g_destroyed.clear();
    g_destroyed.insert(key);
    coop::prop_save_data::DropParkedFor(key);
}

}  // namespace

bool Install(coop::net::Session* session) {
    g_session = session;
    static bool s_listening = false;
    if (!s_listening) {
        s_listening = true;
        coop::remote_prop::AddDestroyListener(&OnDestroyHeard);
    }
    B::TypeSpec spec;
    spec.type = B::kTypeRecord;
    spec.maxBytes = RF::kMaxRawBytes;
    spec.maxRawBytes = RF::kMaxRawBytes;
    spec.allowDeflate = true;
    spec.directions = B::kHostToClient | B::kClientToHost;
    spec.emptyAllowed = false;
    spec.preWorld = false;
    spec.priority = 1;   // the Picture type's class: Save is 0, and there is no number between
    spec.sink = &g_sink;
    const bool ok = B::RegisterType(spec);
    if (!ok) UE_LOGE("record_bulk_sink: the record type did not register -- no record or contents past the blob ceiling can cross");
    return ok;
}

void NoteBorn(const std::wstring& key) { g_destroyed.erase(key); }

void OnDisconnect() { g_destroyed.clear(); }

}  // namespace coop::props::record_bulk_sink
