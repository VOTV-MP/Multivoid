// coop/interactables/grime_decal_host.cpp -- see coop/interactables/grime_decal_host.h.

#include "coop/interactables/grime_decal_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/element_deleter.h"
#include "coop/element/registry.h"
#include "coop/interactables/grime_census.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_decal_drain.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/interactables/grime_sync.h"
#include "coop/net/session.h"
#include "coop/world/spill_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>

namespace coop::grime_decal_host {
namespace {

namespace R  = ue_wrap::reflection;
namespace G  = ue_wrap::grime;
namespace E  = ue_wrap::engine;
namespace DS = coop::element::death_seam;
namespace N  = coop::net;
using coop::element::ElementType;
using coop::element::Registry;
using coop::element::kInvalidId;

// One element: the decal's actor, its class hash, its place as the location's float bits, its orientation quantized at the
// mint and the last value told to peers. `announced` is false from the spawn of a spill's decal until its word is sent.
class DecalElement : public coop::element::Element {
public:
    DecalElement() : Element(ElementType::Decal) {}
    ue_wrap::CachedObjRef ref;
    uint32_t cls = 0;
    uint32_t bits[3] = {};
    int16_t  q[4] = {};
    float    sent = 0.f;
    bool     announced = false;
};

// The decals at one class and place, counted per place: sent as `twins`, since a client may hold more decals there than the
// host has elements.
using Key = coop::grime_decal_wire::PlaceKey;
using KeyHash = coop::grime_decal_wire::PlaceKeyHash;

coop::net::Session* g_session = nullptr;
std::unordered_map<ElementId, std::unique_ptr<DecalElement>> g_elems;
std::unordered_map<Key, uint16_t, KeyHash> g_perKey;
// The generation of each host-range id: bumped at every mint of the id, cleared at the world change. The registry
// reissues a freed id last, after the unissued pool (about 29,000 ids) is spent, so a reissue is the rare case this guards.
// Divergence from MTA, whose pool reissues a freed id at once (CElementIDs.cpp:36 PushUniqueID, a stack) and leans on its ordered
// stream, the remove before the add (CElementIDs.cpp:23 PopUniqueID hands the id out): here a client's ask can cross a reissue,
// so an id carries a generation that the host checks against the ask's.
uint8_t  g_gen[coop::element::kHostRangeSize] = {};
size_t   g_unminted = 0;
bool     g_unmintedSaid = false;
bool     g_streamSaid = false;
bool     g_replayPeersSaid = false;   // the save replay found a peer in, said once per world
bool     g_endSubscribed = false;

bool EndOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_end_off);
    return off;
}

// The dev red arm of twin_layer: a spill birth's element is announced to no slot, so no client holds a bind of it.
bool BirthBindOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_birth_bind_off);
    return off;
}

// The dev red arm of client_refused: a refused ask is answered with nothing.
bool AnswerOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_answer_off);
    return off;
}

Key KeyOf(const DecalElement& e) { return Key{e.cls, e.bits[0], e.bits[1], e.bits[2]}; }

DecalElement* Find(ElementId eid) {
    const auto it = g_elems.find(eid);
    return it == g_elems.end() ? nullptr : it->second.get();
}

// Frees an element: its place's count, every slot's bit for its id, the id itself.
void Retire(ElementId eid) {
    const auto it = g_elems.find(eid);
    if (it == g_elems.end()) return;
    const auto k = g_perKey.find(KeyOf(*it->second));
    if (k != g_perKey.end() && --k->second == 0) g_perKey.erase(k);
    coop::grime_decal_drain::OnFreed(static_cast<uint16_t>(eid));
    g_elems.erase(it);
}

size_t RetireAll() {
    const size_t n = g_elems.size();
    for (auto& kv : g_elems) {
        coop::grime_decal_drain::OnFreed(static_cast<uint16_t>(kv.first));
        coop::element::ElementDeleter::Get().Enqueue(std::move(kv.second));   // a caller above may hold it
    }
    g_elems.clear();
    g_perKey.clear();
    return n;
}

// Another world's elements go at the change itself, on either role and with no session, and the drain's slots with
// them: a process that stops hosting keeps none of its ids from the session it joins or hosts next.
void OnWorldChange() noexcept {
    // [dev] element_world_end_off: the ask-stuck drill's red keeps the ended world's decal elements.
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::element_world_end_off);
    if (off) return;
    const size_t gone = RetireAll();
    std::memset(g_gen, 0, sizeof(g_gen));
    g_unminted = 0;
    g_unmintedSaid = false;
    g_streamSaid = false;
    g_replayPeersSaid = false;
    coop::grime_decal_drain::OnWorldChange();
    if (gone) UE_LOGI("grime: the world ended -- %zu decal element(s) retired", gone);
}

void NoteUnminted(size_t n) {
    g_unminted += n;
    if (n == 0 || g_unmintedSaid) return;
    g_unmintedSaid = true;
    UE_LOGW("grime: a decal could not be given an element (its place did not read, or the host range is full) -- %zu so far; "
            "a joiner's drain says how many it left", g_unminted);
}

// The element of a decal: its place and class named, its turn quantized, its id drawn. The place is the hub slice's (`found`)
// when it read it, else read now (a decal spawned between passes). Null when its location does not read or the host range is
// spent.
DecalElement* Mint(void* decal, const coop::grime_sync::FoundDecal* found = nullptr) {
    coop::grime_sync::FoundDecal here;
    if (!found || !found->named) {
        if (!coop::grime_sync::NamePlace(decal, here)) return nullptr;
        found = &here;
    }
    auto el = std::make_unique<DecalElement>();
    const ElementId eid = Registry::Get().AllocHostId(el.get());
    if (eid == kInvalidId) return nullptr;
    el->ref.Set(decal);
    el->SetActor(decal, R::SlotOf(decal));
    el->cls = found->key.cls;
    el->bits[0] = found->key.x;
    el->bits[1] = found->key.y;
    el->bits[2] = found->key.z;
    coop::grime_decal_wire::PackQuat(found->q, el->q);
    float process = 0.f;
    if (G::ReadProcess(decal, process)) el->sent = process;
    ++g_gen[eid];
    ++g_perKey[KeyOf(*el)];
    DecalElement* raw = el.get();
    g_elems.emplace(eid, std::move(el));
    return raw;
}

void Announce(DecalElement& el) {
    el.announced = true;
    coop::grime_decal_drain::OnMint(static_cast<uint16_t>(el.GetId()));
}

// The game's destroy of a decal, or a stream-out of its level: the element ends. kEnd goes to the slots that hold its bind
// (counted before any recipient filter), and the id is freed. A stream-out is counted apart and treated as an end: a decal that
// leaves with its level holds no place for peers to keep. gt4 measured no stream-out of a grime decal on the rig's save, on a
// 790 m walk, so this branch is not expected to run.
void OnDecalEnd(const DS::Death& d) {
    DecalElement* el = Find(d.eid);
    if (!el) return;
    coop::grime_sync::CountEnd(d.streamedOut);
    // The actor ended before this drain; it is read only while its slot still holds it under the serial it ended with.
    const bool held = R::IsSlotStill(d.actor, d.slot);
    if (d.streamedOut) {
        if (!g_streamSaid) {
            g_streamSaid = true;
            UE_LOGI("grime: a host decal's level streamed out -- its element ends (gt4 measured none on the rig save)");
        }
        coop::grime_census::MeasureStreamOut(held ? d.actor : nullptr, el->bits[0], el->bits[1], el->bits[2]);
    }
    if (el->announced && !EndOff()) {
        coop::grime_decal_drain::SendChange(N::GrimeChange{static_cast<uint16_t>(d.eid), N::grime_op::kEnd, g_gen[d.eid], 0.f});
        if (!d.streamedOut && coop::decal_end_tally::Armed())
            coop::decal_end_tally::Note(coop::decal_end_tally::Lane::GrimeSent, held ? R::ClassNameOf(d.actor) : std::wstring(),
                                        coop::decal_end_tally::AtBits(el->bits[0], el->bits[1], el->bits[2]));
    }
    Retire(d.eid);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    coop::grime_decal_drain::Install(session);
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void Tick() {
    if (!g_session || g_session->role() != N::Role::Host) return;
    if (!g_endSubscribed && DS::Install()) g_endSubscribed = DS::Subscribe(ElementType::Decal, &OnDecalEnd);
    coop::grime_decal_drain::Tick();
}

void OnPass(const std::vector<coop::grime_sync::FoundDecal>& found, bool isFull) {
    if (!g_session || g_session->role() != N::Role::Host) return;
    size_t failed = 0;
    std::vector<ElementId> fresh;   // ids: the world's change may free the elements between two decals of this loop
    for (const coop::grime_sync::FoundDecal& f : found) {
        void* const decal = f.ref.Get();
        if (!decal || EidOf(decal) != kInvalidId) continue;
        DecalElement* el = Mint(decal, &f);
        if (!el) ++failed;
        else if (!coop::spill_sync::HoldsForBroadcast(decal)) fresh.push_back(el->GetId());  // a spill waits its word
    }
    // Every twin of a pass is minted before any is announced, so each bind says how many of its place the host holds.
    for (const ElementId eid : fresh)
        if (DecalElement* el = Find(eid)) Announce(*el);
    if (isFull) g_unminted = 0;
    NoteUnminted(failed);
}

void MintQuiet(void* decal) {
    if (!g_session || g_session->role() != N::Role::Host || !decal || !G::IsGrime(decal)) return;
    if (EidOf(decal) != kInvalidId) return;
    if (!Mint(decal)) NoteUnminted(1);
}

void OnBirthWordSent(void* decal) {
    if (!g_session || g_session->role() != N::Role::Host || !decal || !G::IsGrime(decal)) return;
    const ElementId known = EidOf(decal);
    DecalElement* el = known != kInvalidId ? Find(known) : Mint(decal);
    if (!el) {
        NoteUnminted(1);
        return;
    }
    if (el->announced) return;
    if (BirthBindOff()) el->announced = true;
    else Announce(*el);
}

size_t Held() { return g_elems.size(); }

size_t OnReplayBegin() {
    if (!g_session || g_session->role() != N::Role::Host) return 0;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers) && !g_replayPeersSaid; ++slot)
        if (g_session->IsSlotWorldReady(slot)) {
            g_replayPeersSaid = true;
            UE_LOGW("grime: save replay with peers -- the session layer is what prevents it");
        }
    return RetireAll();
}

void OnFall(void* decal, float process) {
    const ElementId eid = EidOf(decal);
    DecalElement* el = eid == kInvalidId ? nullptr : Find(eid);
    if (!el || process >= el->sent - coop::grime_sync::kProcessEps) return;
    el->sent = process;
    if (el->announced)
        coop::grime_decal_drain::SendChange(N::GrimeChange{static_cast<uint16_t>(eid), N::grime_op::kFall, g_gen[eid], process});
}


ElementId EidOf(void* actor) {
    if (!actor) return kInvalidId;
    const ElementId eid = Registry::Get().EidForActor(actor);
    return (eid != kInvalidId && g_elems.count(eid)) ? eid : kInvalidId;
}

bool Has(ElementId eid) { return Find(eid) != nullptr; }

void* ActorOf(ElementId eid) {
    const DecalElement* el = Find(eid);
    return el ? el->ref.Get() : nullptr;
}

uint8_t GenOf(ElementId eid) { return eid < coop::element::kHostRangeSize ? g_gen[eid] : uint8_t{0}; }

bool ValueOf(ElementId eid, float& out) {
    void* const decal = ActorOf(eid);
    return decal && G::ReadProcess(decal, out);
}

void GrantFall(ElementId eid, float value) {
    DecalElement* el = Find(eid);
    void* const decal = el ? el->ref.Get() : nullptr;
    if (!decal) return;
    G::WriteProcessAndApply(decal, value);   // runs no lowering verb, so it is never heard back as a fall
    el->sent = value;
    coop::grime_decal_drain::SendChange(N::GrimeChange{static_cast<uint16_t>(eid), N::grime_op::kFall, g_gen[eid], value});
}

void GrantEnd(ElementId eid) {
    void* const decal = ActorOf(eid);
    if (decal) E::DestroyActor(decal);   // its end of play is the funnel's: kEnd tells every holder, the asker included
}

void AnswerAsker(int slot, ElementId eid, float hostValue) {
    if (AnswerOff()) return;
    coop::grime_decal_drain::SendTo(slot, N::GrimeChange{static_cast<uint16_t>(eid), N::grime_op::kAnswer, GenOf(eid), hostValue});
}

bool FillBind(ElementId eid, N::DecalBindPayload& out) {
    DecalElement* el = Find(eid);
    if (!el || !el->announced) return false;
    float value = el->sent;
    if (void* const decal = el->ref.Get()) {
        float process = 0.f;
        if (G::ReadProcess(decal, process)) value = process;
    }
    el->sent = value;
    const auto k = g_perKey.find(KeyOf(*el));
    const uint16_t twins = k == g_perKey.end() ? uint16_t{1} : k->second;
    out = N::DecalBindPayload{};
    out.eid = static_cast<uint16_t>(eid);
    out.gen = g_gen[eid];
    out.twins = static_cast<uint8_t>(std::max<uint16_t>(1, std::min<uint16_t>(twins, 255)));
    out.clsHash = el->cls;
    out.value = std::max(0.f, std::min(value, N::kGrimeDirtMax));
    std::memcpy(&out.loc[0], &el->bits[0], sizeof(float));
    std::memcpy(&out.loc[1], &el->bits[1], sizeof(float));
    std::memcpy(&out.loc[2], &el->bits[2], sizeof(float));
    std::memcpy(out.q, el->q, sizeof(out.q));
    return true;
}


void AnnouncedIds(std::vector<uint16_t>& out) {
    out.clear();
    for (const auto& kv : g_elems)
        if (kv.second->announced) out.push_back(static_cast<uint16_t>(kv.first));
    std::sort(out.begin(), out.end());
}

size_t Unminted() { return g_unminted; }

}  // namespace coop::grime_decal_host
