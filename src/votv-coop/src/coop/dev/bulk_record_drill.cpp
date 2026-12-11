// coop/dev/bulk_record_drill.cpp -- see coop/dev/bulk_record_drill.h.

#include "coop/dev/bulk_record_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_poke.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/disc_record_ceiling.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/record_bulk_sink.h"
#include "coop/props/record_feeder.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::bulk_record_drill {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace DC  = ue_wrap::drive_chain;
namespace SD  = ue_wrap::signal_dynamic;
namespace ci  = ue_wrap::container_inventory;
namespace EL  = coop::element;
namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace DPR = coop::dev::drill_props;
namespace RF  = coop::props::record_feeder;
namespace CC  = coop::props::container_contents_sync;
namespace BS  = coop::props::record_bulk_sink;

constexpr int kStepSec = 120;                        // a bound on the other peer's step: INVALID only
constexpr int kDrives = 3;                           // photo drives a basket is filled with: about 90 KB, past the ceiling
constexpr size_t kPhotoBytes = 30000;                // a photo's size: two of them are the measured 60,766 B drive box
constexpr const wchar_t* kBasketPath = L"/Game/objects/prop_container_pbasket.prop_container_pbasket_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";

enum class Arm { Off, BigRecord, BigOrder, BigJoin, BigDrop };
Arm g_arm = Arm::Off;
std::string g_tag;
std::atomic<bool> g_said{false};         // this process said its verdict
std::atomic<uint32_t> g_eid{0};          // the container the arm is about
std::atomic<int> g_filled{0};            // the photo drives the host put into it
std::atomic<bool> g_reduced{false};      // bigorder: the host took the items out as the stream began
std::atomic<bool> g_bulkSeen{false};     // bigorder: the stream landed on this client
ue_wrap::CachedObjRef g_actor;           // the host's basket or box
std::wstring g_boxKey;                   // bigdrop: the box's key
std::atomic<bool> g_boxKeySet{false};
std::atomic<bool> g_streamOk{false};     // bigrecord: this client took the host's stream with its hash
std::atomic<size_t> g_streamBytes{0};

Arm ArmOf(const std::string& s) {
    if (s == "bigrecord") return Arm::BigRecord;
    if (s == "bigorder") return Arm::BigOrder;
    if (s == "bigjoin") return Arm::BigJoin;
    if (s == "bigdrop") return Arm::BigDrop;
    return Arm::Off;
}

// The first verdict wins: a later one (a second stream of the same key, an INVALID after a PASS) is never said.
template <class... A>
void Say(RV::Outcome o, const char* fmt, A... a) {
    if (g_said.exchange(true)) return;
    RV::Say(g_tag.c_str(), o, fmt, a...);
}

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("bulk-record: a game-thread task faulted -- what it was to read stays unread");
}

template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

std::string Hex(uint64_t h) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
}

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }

bool Live(void* a) { return a && R::IsLive(a); }

// HOST: its player stands and its world has settled, so what the drill spawns is not taken back.
bool HostWorldUp() {
    return WaitGT("the host's world settled and the object index caught up", 360, [] {
        return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
               ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
    });
}

// CLIENT: its join is over and the host's puppet stands here.
bool ClientJoined() {
    return WaitGT("this client's join complete", 480, [] {
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
               coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
    });
}

// ---- the photo-bearing drive: what makes a record or a slice heavy through the game's own item ----

std::vector<uint8_t> PhotoBytes(size_t n, uint8_t seed) {
    std::vector<uint8_t> b(n);
    static const uint8_t kHead[24] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                      0, 0, 1, 0, 0, 0, 1, 0};
    for (size_t i = 0; i < n; ++i) b[i] = i < 24 ? kHead[i] : static_cast<uint8_t>((i * 131u + seed * 17u) & 0xFF);
    return b;
}

uint64_t Fnv(const std::vector<uint8_t>& b) { return coop::blob_chunks::Fnv64(b); }

// The photo on a drive's own signal, written raw into its `image` array (engine memory).
bool SetDrivePhoto(void* drive, const std::vector<uint8_t>& png) {
    void* cls = DC::DriveClass();
    const int32_t off = cls ? R::FindPropertyOffset(cls, L"data_0") : -1;
    void* buf = R::EngineAlloc(png.size());
    if (off < 0 || !buf) return false;
    std::memcpy(buf, png.data(), png.size());
    uint8_t* arr = static_cast<uint8_t*>(drive) + off + SD::kOff_image;
    const int32_t n = static_cast<int32_t>(png.size());
    std::memcpy(arr, &buf, sizeof(buf));
    std::memcpy(arr + 8, &n, 4);
    std::memcpy(arr + 12, &n, 4);
    return true;
}

// A drive carrying `png`, spawned at `at` and named `name`; null when it could not be made.
void* MakePhotoDrive(const ue_wrap::FVector& at, const std::wstring& name, const std::vector<uint8_t>& png) {
    if (!DC::EnsureResolved()) return nullptr;
    void* drive = E::SpawnActor(DC::DriveClass(), {at.X, at.Y, at.Z + 60.f});
    SD::Row row;
    if (!drive || !DC::ReadDriveRow(drive, row)) return nullptr;
    std::wstring signal;
    ue_wrap::saved_signals::FirstOrdinarySignalName(signal);
    row.name = name;
    row.id = name;
    if (!signal.empty()) row.signal = signal;
    row.level = 2;
    row.size = 10.f;
    row.decoded = 10.f;
    row.hasData = true;
    return DC::WriteDriveRow(drive, row) && SetDrivePhoto(drive, png) && DC::CallDriveUpd(drive) ? drive : nullptr;
}

// The inventory's own addObject, once the container's inventory has run its init.
bool PutIn(void* container, void* item) {
    if (!ci::InventoryInitialized(container)) return false;
    void* inv = ci::InventoryOf(container);
    void* fn = inv ? R::FindDispatchFunctionCached(R::ClassOf(inv), L"addObject") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"actor", item) || !f.Set<int32_t>(L"insertIndex1", -1) || !ue_wrap::Call(inv, f))
        return false;
    return f.Get<bool>(L"return");
}

// ---- the container the host fills ----

// HOST: a prop of `path` on the floor ahead of the host. False, said INVALID, when it could not be made.
bool DropProp(const wchar_t* path, void** out) {
    bool ok = false;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
        ue_wrap::FVector at{};
        if (!me || !cls || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        ok = DPR::DropOnFloor(me, cls, nullptr, at.X + fwd.X * 250.f, at.Y + fwd.Y * 250.f, at.Z, 400.f, 50.f, 60.f, out) ==
                 DPR::Drop::Spawned && *out;
    });
    if (!ok) Say(RV::Outcome::Invalid, "the host could not drop the prop it fills");
    return ok;
}

// HOST: the basket, enrolled with an element id and its inventory run; its eid is told to the clients.
bool PlaceBasket() {
    void* basket = nullptr;
    if (!DropProp(kBasketPath, &basket)) return false;
    g_actor.Set(basket);
    uint32_t eid = 0;
    if (!WaitGT("the basket enrolled and its inventory ready", 60, [&] {
            const EL::ElementId e = EL::Registry::Get().EidForActor(g_actor.Get());
            eid = e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
            return eid != 0 && ci::IsContainer(g_actor.Get()) && ci::InventoryInitialized(g_actor.Get());
        }))
        return false;
    OnGT([&] {
        void* inv = ci::InventoryOf(g_actor.Get());
        if (inv) ci::SetMaxVolume(inv, 1.0e6f);   // the basket's own volume is not what the drill measures
    });
    g_eid.store(eid);
    PS::Mark("container", std::to_string(eid));
    return true;
}

// HOST: the photo drives put into the basket by its own addObject, on one game-thread task so no sweep runs between them. The
// record count and the slice's size are said; the host's content hash is the clients' final when `markFinal`.
bool FillBasket(bool markFinal) {
    bool ok = true;
    OnGT([&] {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(g_actor.Get(), at)) { ok = false; return; }
        for (int i = 0; i < kDrives && ok; ++i) {
            void* drive = MakePhotoDrive(at, L"bigphoto" + std::to_wstring(i), PhotoBytes(kPhotoBytes, static_cast<uint8_t>(i + 1)));
            ok = drive && PutIn(g_actor.Get(), drive);
            if (ok) g_filled.fetch_add(1);
        }
        int32_t count = -1;
        float vol = 0.f;
        CC::ContentsDigest(g_eid.load(), count, vol);
        UE_LOGI("bulk-record: HOST filled the basket eid %u with %d photo drive(s) of %zu B, it reads %d record(s)", g_eid.load(),
                g_filled.load(), kPhotoBytes, count);
        uint64_t h = 0;
        uint32_t n = 0;
        if (ok && markFinal && CC::ContentHashOf(g_eid.load(), h, n)) PS::Mark("final", Hex(h) + " " + std::to_string(n));
    });
    if (!ok) Say(RV::Outcome::Invalid, "the host could not put %d photo drives into the basket (%d went in)", kDrives, g_filled.load());
    return ok;
}

// bigorder, at the event: the host's stream of the basket has begun. The host takes all but one drive out with the game's own
// extract, says the contents it now holds, and publishes them at once. With the feeder the publish waits behind the stream; with
// record_feeder_off it goes at once on the Default lane and the older stream lands after it.
void Reduce(int slot) {
    void* const actor = g_actor.Get();
    int32_t before = 0, after = 0;
    for (int i = 0; i + 1 < g_filled.load(); ++i) coop::dev::container_poke::Extract(actor, before, after, g_eid.load());
    uint64_t h = 0;
    uint32_t n = 0;
    if (!CC::ContentHashOf(g_eid.load(), h, n)) { Say(RV::Outcome::Invalid, "the basket's contents do not read after the extract"); return; }
    PS::Mark("final", Hex(h) + " " + std::to_string(n));
    UE_LOGI("bulk-record: HOST took the basket eid %u down to %u record(s), hash %s, and publishes them to slot %d", g_eid.load(), n,
            Hex(h).c_str(), slot);
    CC::SendTruthToSlot(g_eid.load(), slot);
    g_reduced.store(true);
}

// "<hash> <count>" of the host's final contents, once it has said them.
bool Final(uint64_t& hash, uint32_t& count) {
    std::string t;
    unsigned long long h = 0;
    unsigned c = 0;
    if (!PS::Peek("final", t) || sscanf_s(t.c_str(), "%llx %u", &h, &c) != 2) return false;
    hash = h;
    count = c;
    return true;
}

// ---- the observers ----

// The feeder's events, on the process that sends.
void OnFeeder(RF::dev::Event ev, const RF::FeedKey& key, int slot, size_t bytes, uint64_t hash) {
    const bool record = key.lane == static_cast<uint8_t>(RF::Lane::Record);
    if (ev == RF::dev::Event::Refused) {
        PS::Mark("refused");
        Say(RV::Outcome::Fail, "the %s for key '%ls' (%zu B) was refused at the blob ceiling: it never began a stream",
            record ? "record" : "contents", key.key.c_str(), bytes);
        return;
    }
    if (ev != RF::dev::Event::Streamed) return;
    if (g_arm == Arm::BigRecord && record) {
        if (!g_boxKeySet.exchange(true)) {   // the first record past the ceiling is the one the clients compare
            g_boxKey = key.key;
            PS::Mark("hash", Narrow(key.key) + " " + Hex(hash));
            UE_LOGI("bulk-record: HOST streams the record for key '%ls' to slot %d: %zu B, hash %s", key.key.c_str(), slot, bytes, Hex(hash).c_str());
        }
        return;
    }
    uint32_t eid = 0;
    if (record || !RF::ContentsEid(key, eid) || eid != g_eid.load()) return;
    UE_LOGI("bulk-record: HOST streams the basket eid %u to slot %d: %zu B, hash %s", eid, slot, bytes, Hex(hash).c_str());
    if (g_arm == Arm::BigOrder && !g_reduced.load()) Reduce(slot);
    if (g_arm == Arm::BigJoin) PS::Mark("streamed");
}

// This peer's reading of a box's photo rows, as hashes: -1 when the box does not read, else the photos present (rows `photo0` and
// `photo1`, a 0 for a row with none).
bool PhotoHashes(void* box, uint64_t (&out)[2]) {
    out[0] = out[1] = 0;
    const int32_t off = Live(box) ? R::FindPropertyOffset(R::ClassOf(box), L"drives") : -1;
    if (off < 0) return false;
    const uint8_t* base = static_cast<const uint8_t*>(box) + off;
    const uint8_t* data = *reinterpret_cast<uint8_t* const*>(base);
    const int32_t n = *reinterpret_cast<const int32_t*>(base + 8);
    for (int32_t i = 0; data && i < n && i < 16; ++i) {
        SD::Row row;
        if (!SD::ReadStruct(data + static_cast<size_t>(i) * SD::kStride, row, /*withImage=*/true) || row.image.empty()) continue;
        if (row.name == L"photo0") out[0] = Fnv(row.image);
        else if (row.name == L"photo1") out[1] = Fnv(row.image);
    }
    return true;
}

void* BoxByKey(const std::wstring& key) {
    for (void* o : R::FindObjectsByClass(L"prop_box_C"))
        if (Live(o) && ue_wrap::prop::GetInteractableKeyString(o) == key) return o;
    return nullptr;
}

// The bulk sink's events, on the process that receives.
// CLIENT, bigrecord: the box of `key` holds the two photos the host marked, read after the host's stream landed.
void JudgeBoxPhotos(void* box, const std::wstring& key) {
    std::string t;
    unsigned long long want0 = 0, want1 = 0;
    uint64_t got[2] = {0, 0};
    if (!PS::Peek("photos", t) || sscanf_s(t.c_str(), "%llx %llx", &want0, &want1) != 2) return;
    if (!PhotoHashes(box, got)) { Say(RV::Outcome::Fail, "this client's box of key '%ls' does not read after the host's stream", key.c_str()); return; }
    if (got[0] != want0 || got[1] != want1) {
        Say(RV::Outcome::Fail, "this client's box holds photo hashes %s and %s after the host's %zu B record, the host wrote %s and %s",
            Hex(got[0]).c_str(), Hex(got[1]).c_str(), g_streamBytes.load(), Hex(want0).c_str(), Hex(want1).c_str());
        return;
    }
    Say(RV::Outcome::Pass, "the %zu B record for key '%ls' crossed as a stream, landed with the host's hash and the box holds both photos",
        g_streamBytes.load(), key.c_str());
}

// CLIENT, bigrecord: a parked record's land. Only after the stream was taken: an earlier small record of the box is not it.
void OnRecordLand(void* actor, const std::wstring& key) {
    if (g_arm != Arm::BigRecord || !g_streamOk.load()) return;
    std::string t;
    if (!PS::Peek("hash", t) || t.substr(0, t.find(' ')) != Narrow(key)) return;
    JudgeBoxPhotos(actor, key);
}

void OnSink(BS::dev::Stage stage, uint8_t lane, const std::wstring& key, uint32_t eid, size_t bytes, uint64_t hash, int slot, bool ok) {
    const bool record = lane == static_cast<uint8_t>(RF::Lane::Record);
    if (g_arm == Arm::BigRecord && record && stage == BS::dev::Stage::After) {
        std::string t;
        if (!PS::Peek("hash", t)) return;   // a stream the host did not name: not the one compared
        const size_t sp = t.find(' ');
        if (sp == std::string::npos || t.substr(0, sp) != Narrow(key)) return;
        if (!ok) {
            Say(RV::Outcome::Fail, "the record for key '%ls' (%zu B) reached this client's ingest and was refused", key.c_str(), bytes);
            return;
        }
        if (t.substr(sp + 1) != Hex(hash)) {
            Say(RV::Outcome::Fail, "the record for key '%ls' landed on this client with hash %s, the host streamed %s", key.c_str(), Hex(hash).c_str(), t.c_str() + sp + 1);
            return;
        }
        // The effect: the box on this client holds the two photos the host put in it. A joining client may still be
        // parking records for props not yet here: then the record is judged at its land, not now.
        g_streamBytes.store(bytes);
        g_streamOk.store(true);
        if (coop::prop_save_data::dev::Unsettled(key)) {
            UE_LOGI("bulk-record: CLIENT took the stream for key '%ls'; its record is parked, judged at its land", key.c_str());
            return;
        }
        JudgeBoxPhotos(BoxByKey(key), key);
        return;
    }
    if (g_arm == Arm::BigDrop && record && stage == BS::dev::Stage::After && g_boxKeySet.load() && key == g_boxKey) {
        std::string t;
        unsigned long long want0 = 0, want1 = 0;
        uint64_t got[2] = {0, 0};
        if (!PS::Peek("photos", t) || sscanf_s(t.c_str(), "%llx %llx", &want0, &want1) != 2) return;
        if (!PhotoHashes(BoxByKey(key), got)) { Say(RV::Outcome::Fail, "the host's box of key '%ls' does not read after the client's stream", key.c_str()); return; }
        PS::Mark("judged");
        if (got[0] != want0 || got[1] != want1) {
            Say(RV::Outcome::Fail, "the host's box holds photo hashes %s and %s after the client's %zu B record, the client wrote %s and %s",
                Hex(got[0]).c_str(), Hex(got[1]).c_str(), bytes, Hex(want0).c_str(), Hex(want1).c_str());
            return;
        }
        Say(RV::Outcome::Pass, "a client's %zu B record of a box with two photos crossed to the host as a stream and the host's box holds both", bytes);
        return;
    }
    if (record || eid == 0) return;
    if (g_eid.load() == 0) {   // a stream that lands during this client's join, before its thread has read the host's mark
        std::string t;
        if (PS::Peek("container", t)) g_eid.store(static_cast<uint32_t>(std::strtoul(t.c_str(), nullptr, 10)));
    }
    if (eid != g_eid.load()) return;
    uint64_t cur = 0, fin = 0;
    uint32_t n = 0, finN = 0;
    const bool read = CC::ContentHashOf(eid, cur, n);
    const bool haveFinal = Final(fin, finN);
    if (g_arm == Arm::BigOrder && stage == BS::dev::Stage::Before) {
        // The stream is about to land. If this copy already holds the host's final contents, an older state is about to overwrite a newer one.
        if (read && haveFinal && cur == fin) {
            Say(RV::Outcome::Fail, "the older stream of %zu B landed after the newer small publish: this copy held the host's final %u record(s) (hash %s) and now takes the stale %s",
                bytes, finN, Hex(fin).c_str(), Hex(hash).c_str());
            return;
        }
        g_bulkSeen.store(true);
    }
    if (g_arm == Arm::BigJoin && stage == BS::dev::Stage::After && haveFinal) {
        if (!read || cur != fin) {
            Say(RV::Outcome::Fail, "the basket's stream of %zu B (slot %d) landed and this copy holds hash %s, the host's is %s", bytes, slot, Hex(cur).c_str(), Hex(fin).c_str());
            return;
        }
        Say(RV::Outcome::Pass, "the basket's stream of %zu B landed on this client mid-join with the host's contents (%u record(s), hash %s)", bytes, n, Hex(cur).c_str());
    }
}

// ---- the arms ----

// Waits for this process's own verdict: the event said it, or a bound passes (INVALID, said by the wait).
// A refusal at the ceiling (the red) is said once, by the sender, and the other peer ends on its mark.
bool WaitVerdict(const char* what, int seconds) {
    return PS::WaitFor(what, seconds, [] {
        std::string t;
        return g_said.load() || PS::Peek("refused", t);
    });
}

uint64_t FillPhotoSlot(void* box, int slot, uint8_t seed, bool publish);

// HOST: a fresh game holds no record past the ceiling, so the arm makes one: a box with two 30 KB photos, published once the
// client is in. Its record crosses as a stream; the client says the verdict at its apply. A record that stayed under the ceiling
// is said INVALID at the publish, not after a bound.
void RunRecordHost() {
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    void* box = nullptr;
    if (!DropProp(kBoxPath, &box)) return;
    g_actor.Set(box);
    std::wstring key;
    if (!WaitGT("the box enrolled with a key", 60, [&] {
            key = ue_wrap::prop::GetInteractableKeyString(g_actor.Get());
            return !key.empty() && key != L"None" && EL::Registry::Get().EidForActor(g_actor.Get()) != EL::kInvalidId;
        }))
        return;
    const uint64_t h0 = FillPhotoSlot(box, 0, 1, /*publish=*/false);
    const uint64_t h1 = h0 ? FillPhotoSlot(box, 1, 2, /*publish=*/false) : 0;
    if (!h0 || !h1) {
        Say(RV::Outcome::Invalid, "the host could not put two photo drives into the box");
        return;
    }
    PS::Mark("photos", Hex(h0) + " " + Hex(h1));   // before the publish: the client compares its box's photos with these
    size_t bytes = 0;
    bool sent = false;
    OnGT([&] { sent = coop::prop_save_data::Publish(&harness::session_runtime::Session(), box, key, &bytes); });
    UE_LOGI("bulk-record: HOST publishes the box of key '%ls' with two photos: %zu B, %s", key.c_str(), bytes, sent ? "taken" : "refused");
    if (g_said.load()) return;   // the red's refusal already said FAIL
    if (bytes <= coop::disc_record::MaxBodyBytes()) {
        Say(RV::Outcome::Invalid, "the box's record is %zu B, not past the %zu B ceiling: no stream to judge", bytes, coop::disc_record::MaxBodyBytes());
        return;
    }
    WaitVerdict("the client's verdict on the record", 300);
}
void RunRecordClient() {
    OnGT([] { coop::prop_save_data::dev::SetLandObserver(&OnRecordLand); });
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    WaitVerdict("a record past the blob ceiling landing on this client", 480 + 2 * kStepSec);
    OnGT([] { coop::prop_save_data::dev::SetLandObserver(nullptr); });
}

void RunOrderHost() {
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!PlaceBasket()) return;
    if (!PS::Await("client_has", kStepSec)) return;
    if (!FillBasket(/*markFinal=*/false)) return;
    // The fill's own publish passes the ceiling: its stream begins, and Reduce runs at that event. A slice that stayed under the
    // ceiling begins none, and the bound says so.
    if (!PS::WaitFor("the basket's stream to begin", 60, [] { return g_reduced.load() || g_said.load(); }, /*abortOnTimeout=*/false))
        Say(RV::Outcome::Invalid, "the basket's slice never passed the blob ceiling with %d photo drives (%zu B each): no stream began", g_filled.load(), kPhotoBytes);
    WaitVerdict("the client's verdict on the basket", 120);
}

void RunOrderClient() {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("container", text, kStepSec)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    g_eid.store(eid);
    if (!WaitGT("this client's copy of the host's basket", kStepSec, [&] {
            void* const copy = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
            return Live(copy) && ci::IsContainer(copy);
        }))
        return;
    PS::Mark("client_has");
    // PASS only when the stream landed first and the host's final small contents are here after it.
    if (!PS::WaitFor("the stream and then the small contents on this client", 180, [&] {
            if (g_said.load()) return true;
            if (!g_bulkSeen.load()) return false;
            uint64_t fin = 0, cur = 0;
            uint32_t finN = 0, n = 0;
            bool match = false;
            OnGT([&] { match = Final(fin, finN) && CC::ContentHashOf(eid, cur, n) && cur == fin; });
            return match;
        }))
        return;
    if (!g_said.load()) {
        uint64_t fin = 0;
        uint32_t finN = 0;
        Final(fin, finN);
        Say(RV::Outcome::Pass, "the stream landed first and the host's small publish after it: this copy holds the host's %u record(s), hash %s", finN, Hex(fin).c_str());
    }
}

void RunJoinHost() {
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the first client's slot world-ready", kStepSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    // The second client's join is the event: connected and not yet world-ready when the basket is filled.
    if (!WaitGT("a second client connected and not world-ready", 600, [] {
            auto& s = harness::session_runtime::Session();
            return s.IsSlotConnected(2) && !s.IsSlotWorldReady(2);
        }))
        return;
    if (!PlaceBasket()) return;
    if (!PS::Await("client_has", kStepSec)) return;
    if (!FillBasket(/*markFinal=*/true)) return;
    WaitVerdict("the clients' verdicts on the basket", 300);
}

void RunJoinClient() {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("container", text, 900)) return;   // the host fills while the second client is still joining
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    g_eid.store(eid);
    if (!WaitGT("this client's copy of the host's basket", kStepSec, [&] {
            void* const copy = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
            return Live(copy) && ci::IsContainer(copy);
        }))
        return;
    PS::Mark("client_has");
    WaitVerdict("the basket's stream landing on this client", 300);
}

void RunDropHost() {
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    void* box = nullptr;
    if (!DropProp(kBoxPath, &box)) return;
    g_actor.Set(box);
    if (!WaitGT("the box enrolled with a key", 60, [&] {
            const std::wstring k = ue_wrap::prop::GetInteractableKeyString(g_actor.Get());
            if (k.empty() || k == L"None" || EL::Registry::Get().EidForActor(g_actor.Get()) == EL::kInvalidId) return false;
            g_boxKey = k;
            return true;
        }))
        return;
    g_boxKeySet.store(true);
    PS::Mark("box", Narrow(g_boxKey));
    WaitVerdict("the host's verdict on the box a client filled", 300);
}

// CLIENT: a photo drive into slot `slot` of the box by the box's own putDriveIn; the photo's hash, 0 when it did not take.
uint64_t FillPhotoSlot(void* box, int slot, uint8_t seed, bool publish) {
    uint64_t hash = 0;
    OnGT([&] {
        void* put = Live(box) ? R::FindFunction(R::ClassOf(box), L"putDriveIn") : nullptr;
        ue_wrap::FVector at{};
        const int32_t off = Live(box) ? R::FindPropertyOffset(R::ClassOf(box), L"boxesTr") : -1;
        void* comp = nullptr;
        if (off >= 0) {
            const uint8_t* base = static_cast<const uint8_t*>(box) + off;
            void* const* data = *reinterpret_cast<void* const* const*>(base);
            const int32_t n = *reinterpret_cast<const int32_t*>(base + 8);
            comp = data && slot < n && Live(data[slot]) ? data[slot] : nullptr;
        }
        if (!put || !comp || !E::TryGetActorLocation(box, at)) return;
        const std::vector<uint8_t> png = PhotoBytes(kPhotoBytes, seed);
        void* drive = MakePhotoDrive(at, L"photo" + std::to_wstring(slot), png);
        ue_wrap::ParamFrame f(put);
        if (!drive || !f.valid() || !f.Set<void*>(L"Object", drive) || !f.Set<void*>(L"lookAt", comp) ||
            !f.Set<bool>(L"ignoreNotif", true) || !ue_wrap::Call(box, f))
            return;
        hash = Fnv(png);
        if (publish) {
            size_t bytes = 0;
            const bool sent = coop::prop_save_data::Publish(&harness::session_runtime::Session(), box, ue_wrap::prop::GetInteractableKeyString(box), &bytes);
            UE_LOGI("bulk-record: CLIENT filled photo slot %d, the box's record is %zu B, publish %s", slot, bytes, sent ? "taken" : "refused");
        }
    });
    return hash;
}

void RunDropClient() {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("box", text, kStepSec)) return;
    const std::wstring key(text.begin(), text.end());
    g_boxKey = key;
    g_boxKeySet.store(true);
    void* box = nullptr;
    if (!WaitGT("this client's copy of the host's box", kStepSec, [&] { box = BoxByKey(key); return box != nullptr; })) return;
    // The first photo is a small publish; the second takes the record past the ceiling, so it is a stream from this client.
    const uint64_t h0 = FillPhotoSlot(box, 0, 1, /*publish=*/true);
    const uint64_t h1 = h0 ? FillPhotoSlot(box, 1, 2, /*publish=*/false) : 0;
    if (!h0 || !h1) { Say(RV::Outcome::Invalid, "this client could not put two photo drives into the box"); return; }
    PS::Mark("photos", Hex(h0) + " " + Hex(h1));
    OnGT([&] {
        size_t bytes = 0;
        const bool sent = coop::prop_save_data::Publish(&harness::session_runtime::Session(), box, key, &bytes);
        UE_LOGI("bulk-record: CLIENT publishes the box of key '%ls' with two photos: %zu B, %s", key.c_str(), bytes, sent ? "taken" : "refused");
    });
    std::string judged;
    PS::WaitFor("the host's verdict on the box", 300, [&] { return g_said.load() || PS::Peek("judged", judged) || PS::Peek("refused", judged); });
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::bulk_record_drill);
    g_arm = ArmOf(arm);
    if (g_arm == Arm::Off) return 0;
    g_tag = "bulkrecord-" + arm;
    if (!PS::Begin(g_tag.c_str())) return 0;
    RF::dev::SetObserver(&OnFeeder);
    BS::dev::SetObserver(&OnSink);
    const bool client = harness::autotest::IsClientRole();
    switch (g_arm) {
    case Arm::BigRecord: client ? RunRecordClient() : RunRecordHost(); break;
    case Arm::BigOrder:  client ? RunOrderClient() : RunOrderHost(); break;
    case Arm::BigJoin:   client ? RunJoinClient() : RunJoinHost(); break;
    case Arm::BigDrop:   client ? RunDropClient() : RunDropHost(); break;
    case Arm::Off: break;
    }
    return 0;
}

}  // namespace coop::dev::bulk_record_drill
