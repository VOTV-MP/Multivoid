// coop/dev/bulk_drill_sink.cpp -- the bulk drill's two stream types and the sink that judges what lands on this peer.
// See coop/dev/bulk_drill.h.

#include "bulk_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/bulk/bulk_wire.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstring>
#include <memory>

namespace coop::dev::bulk_drill_detail {
namespace {

// The two Dev types' bounds, compile-time: no row raises them. A High stream is a picture's size, a Low one a world's.
constexpr uint32_t kHighMaxBytes = 4u << 20;
constexpr uint32_t kHighMaxRawBytes = 16u << 20;
constexpr uint32_t kLowMaxBytes = 32u << 20;
constexpr uint8_t  kBothWays = B::kHostToClient | B::kClientToHost;

// What Validate (the worker) made of the bytes, handed to Apply: the size and whether they are the leg's pattern.
struct DevResult {
    uint32_t size = 0;
    bool     matches = false;
};

std::atomic<uint32_t> g_applies[kLegCount];
std::atomic<uint32_t> g_admitted[kLegCount];

uint32_t LegOf(const B::StreamRef& ref) {
    uint32_t leg = 0;
    std::memcpy(&leg, ref.meta, sizeof(leg));
    return leg;
}

// Net thread (AdmitBegin), worker (Validate) and game thread (Apply, Aborted).
class DevSink final : public B::Sink {
public:
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        const uint32_t leg = LegOf(ref);
        if (leg < kLegCount) g_admitted[leg].store(ref.id, std::memory_order_release);
        return B::kAdmitted;
    }

    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        auto r = std::make_shared<DevResult>();
        r->size = static_cast<uint32_t>(raw.size());
        const uint32_t leg = LegOf(ref);
        if (leg < kLegCount && raw.size() == SpecOf(static_cast<int>(leg)).bytes) {
            // The same generator that filled the sender's buffer, compared a block at a time.
            Pattern gen(SpecOf(static_cast<int>(leg)).pattern, leg);
            uint8_t block[4096];
            r->matches = true;
            for (size_t off = 0; off < raw.size() && r->matches;) {
                const size_t n = raw.size() - off < sizeof(block) ? raw.size() - off : sizeof(block);
                gen.Fill(block, n);
                r->matches = std::memcmp(block, raw.data() + off, n) == 0;
                off += n;
            }
        }
        return B::Result{true, std::move(r)};
    }

    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        const DevResult* r = static_cast<const DevResult*>(result.data.get());
        const uint32_t leg = LegOf(ref);
        if (!r || leg >= kLegCount) {
            Fail("a stream (id %u, type %u) landed on this peer naming no leg of the drill", ref.id,
                 static_cast<unsigned>(ref.type));
            return true;
        }
        const LegSpec& sp = SpecOf(static_cast<int>(leg));
        g_applies[leg].fetch_add(1, std::memory_order_acq_rel);
        Note("applied leg %s: stream %u, %u B, bytes %s", sp.name, ref.id, r->size, r->matches ? "equal" : "DIFFER");
        if (!sp.lands)
            Fail("leg %s landed (stream %u, %u B) and must not have", sp.name, ref.id, r->size);
        else if (ref.type != sp.type || r->size != sp.bytes)
            Fail("leg %s landed as type %u with %u B; %u B of type %u were sent", sp.name, static_cast<unsigned>(ref.type),
                 r->size, sp.bytes, static_cast<unsigned>(sp.type));
        else if (!r->matches)
            Fail("leg %s landed with bytes that are not the sender's (stream %u, %u B)", sp.name, ref.id, r->size);
        return true;
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        const uint32_t leg = LegOf(ref);
        Note("stream %u (leg %s) ended without a landing: %s", ref.id,
             leg < kLegCount ? SpecOf(static_cast<int>(leg)).name : "?", B::ReasonName(why));
    }
};

DevSink g_sink;

}  // namespace

void RegisterTypes() {
    const B::TypeSpec high{.type = B::kTypeDevHigh, .maxBytes = kHighMaxBytes, .maxRawBytes = kHighMaxRawBytes,
                           .allowDeflate = true, .directions = kBothWays, .emptyAllowed = false, .preWorld = false,
                           .priority = 1, .sink = &g_sink};
    const B::TypeSpec low{.type = B::kTypeDevLow, .maxBytes = kLowMaxBytes, .maxRawBytes = kLowMaxBytes,
                          .allowDeflate = true, .directions = kBothWays, .emptyAllowed = false, .preWorld = false,
                          .priority = 2, .sink = &g_sink};
    if (!B::RegisterType(high) || !B::RegisterType(low)) UE_LOGE("[BULK-DRILL] the Dev types did not register");
}

uint32_t Applies(int leg) { return leg >= 0 && leg < kLegCount ? g_applies[leg].load(std::memory_order_acquire) : 0u; }

uint32_t AdmittedId(int leg) {
    return leg >= 0 && leg < kLegCount ? g_admitted[leg].load(std::memory_order_acquire) : 0u;
}

}  // namespace coop::dev::bulk_drill_detail
