// coop/props/bucket_pin.cpp -- a bucket copy that is a peer's runs its own tick on the host's numbers. See
// coop/props/bucket_sync.h.
//
// A water bucket's tick eases `height_interp` toward `height`, redraws the water and pours when tipped, so a client's copy runs it
// (a refused tick froze the water mesh). The tick also writes the water (a tipped pour, a fill from a volume), the brewing climb
// and `empty`, and the splash handler rolls a random loss of its own, so at the tick's entry the host's last row is written into the
// copy: whatever the copy's own code changed since lasts at most one tick, and the water drawn is the host's. A concrete bucket's tick
// flips `dry` and calls updDry, spawns and replaces props, so a client's copy never runs it. `deleteAlc` destroys the bread and
// sugar inside a brewing bucket: a peer's copy never calls it (the host's own brew destroys them and the destroy lane relays it).
// A copy is a peer's by coop/props/mirror_gate: on a client every world copy, on the host the copy shown in a client's hand.
// MTA eases a vehicle to the server's state (CClientVehicle.cpp:3716); a client's own write here is overwritten whole at the next
// tick, because the water is a number and the game's own `interpFlow` already draws the easing.

#include "bucket_internal.h"

#include "coop/dev/perf_probe.h"
#include "coop/props/bucket_fill.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/mirror_gate.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <iterator>

namespace coop::bucket_sync::detail {
namespace {

namespace N  = coop::net;
namespace B  = ue_wrap::bucket;
namespace sg = ue_wrap::script_gate;
namespace M  = coop::mirror_gate;

UE_FACT_FN(kRowPlainTick,    "bucket_pin", L"prop_bucket_C",         L"ReceiveTick", Declared);
UE_FACT_FN(kRowConcreteTick, "bucket_pin", L"prop_concreteBucket_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDeleteAlc,    "bucket_pin", L"prop_bucket_C",         L"deleteAlc",   Declared);
constexpr int kTagPlain = 0x424B5031, kTagConcrete = 0x424B5032, kTagAlc = 0x424B5033;   // 'BKP1'..'BKP3'

// The host's last row written into the copy.
void PinWrite(void* copy) {
    const N::BucketRow* const row = HostRow(EidOf(copy));
    if (!row || row->type != N::kBucketPlain) return;   // before the first row the copy runs on its own record
    if (B::WritePlain(copy, row->level, row->count, row->progress, (row->flags & N::kBucketAlcohol) != 0,
                      (row->flags & N::kBucketAlcReady) != 0))
        Note(Count::PinWrites);
}

// A water bucket's tick on a peer's copy: the host's last row written into it, the tick then running. The red `tick` refuses
// the tick (the copy's water mesh freezes), the red `pin` writes nothing.
sg::Verdict OnPlainTickPre(const sg::Call& c) {
    if (!c.object || !M::IsPeerCopy(c.object)) return sg::Verdict::Run;
    const dev::Red red = dev::RedOf();
    if (red == dev::Red::Tick) {
        Note(Count::PlainTicksRefused);
        return sg::Verdict::Cancel;
    }
    if (red == dev::Red::Pin || !IsClient()) return sg::Verdict::Run;
    const bool timed = coop::dev::perf_probe::Armed();   // the pin body's cost, counted only under the perf probe
    const unsigned long long t0 = timed ? coop::dev::perf_probe::NowTicks() : 0;
    // A copy that took water on its own -- the game's fill while its player carries the bucket -- is asked of the host, and
    // its water is kept until the host's answer: the pin's write would put the host's older level back before the ask could
    // land. The answer is the host's row, which puts the copy back when the host refuses.
    if (!coop::bucket_fill::NoteLocalFill(c.object)) PinWrite(c.object);
    if (timed) NotePinCost(coop::dev::perf_probe::NowTicks() - t0);
    return sg::Verdict::Run;
}

// The host's own copy ran its tick: its water is told when it moved.
void OnPlainTickPost(const sg::Call& c) {
    if (c.object && IsHost()) NoteHostTick(c.object);
}

sg::Verdict OnConcreteTickPre(const sg::Call& c) {
    if (!c.object || !M::IsPeerCopy(c.object) || dev::RedOf() == dev::Red::Ctick) return sg::Verdict::Run;
    Note(Count::ConcreteTicksRefused);
    return sg::Verdict::Cancel;
}

// The gate skips the post of a cancelled body, so a peer's copy that gets here ran its tick against the rule.
void OnConcreteTickPost(const sg::Call& c) {
    if (!c.object) return;
    if (M::IsPeerCopy(c.object)) Note(Count::ConcreteTicksRan);
    else if (IsHost()) NoteHostTick(c.object);
}

sg::Verdict OnDeleteAlcPre(const sg::Call& c) {
    if (!c.object || !M::IsPeerCopy(c.object) || dev::RedOf() == dev::Red::Alc) return sg::Verdict::Run;
    Note(Count::DeleteAlcRefused);
    return sg::Verdict::Cancel;
}

struct WatchRow {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
    sg::PostFn post;
    const char* dead;   // what a dead watch costs
};
const WatchRow kWatches[] = {
    {&kRowPlainTick, kTagPlain, &OnPlainTickPre, &OnPlainTickPost, "a client's bucket copies keep their own numbers"},
    {&kRowConcreteTick, kTagConcrete, &OnConcreteTickPre, &OnConcreteTickPost, "a client's concrete bucket copies run their own tick"},
    {&kRowDeleteAlc, kTagAlc, &OnDeleteAlcPre, nullptr, "a client's bucket copy can destroy what the host's brew destroys"},
};
constexpr size_t kWatchCount = std::size(kWatches);

bool g_watchTried = false;

}  // namespace

void RegisterPinWatches() {
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt per watch, the outcome said once.
    int refused = 0;
    for (const WatchRow& w : kWatches) {
        if (sg::WatchName(*w.row, w.tag, w.pre, w.post)) continue;
        ++refused;
        UE_LOGE("bucket_pin: the gate took no watch on %ls::%ls -- %s", w.row->Class(), w.row->Name(), w.dead);
    }
    if (!refused) UE_LOGI("bucket_pin: %zu watches registered (the plain tick, the concrete tick, deleteAlc)", kWatchCount);
}

// The host's last row of a dipped copy, and whether the copy stands off it.
void PinDipped(void* copy) {
    if (!copy || !IsClient()) return;
    if (dev::RedOf() != dev::Red::Dip) PinWrite(copy);
    const N::BucketRow* const row = HostRow(EidOf(copy));
    B::Plain now;
    if (row && row->type == N::kBucketPlain && B::ReadPlain(copy, now) &&
        (std::fabs(now.height - row->level) > 0.5f || now.soap != row->count))
        Note(Count::DipOffRow);
}

}  // namespace coop::bucket_sync::detail

namespace coop::bucket_sync {

void PinToHostRow(void* copy) { detail::PinDipped(copy); }

}  // namespace coop::bucket_sync
