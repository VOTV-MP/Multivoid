// coop/props/prop_save_data.cpp -- see coop/props/prop_save_data.h.

#include "coop/props/prop_save_data.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/food_clock_probe.h"   // [dev] the food catch-up's two clocks, read at these seams
#include "coop/interactables/atv_drill_events.h"   // NoteRecordLanded: the ATV drill's battery charge event
#include "coop/props/disc_record_ceiling.h"
#include "coop/props/prop_birth_ledger.h"          // the host birth path's traffic ledger
#include "coop/props/prop_record_awaits.h"          // the records the host owes a dropper
#include "coop/props/prop_save_data_internal.h"    // the send half and the codec give each other these
#include "coop/props/record_bulk_sink.h"           // a destroyed key's record is dropped, a born one's lands
#include "coop/props/prop_record_claims.h"         // the classes a lane owns of the record
#include "coop/props/prop_record_gates.h"          // a class's say over who writes its record and when it lands
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/remote_prop.h"       // IsOwnedHere: a held prop takes no record
#include "ue_wrap/actors/prop.h"          // GetInteractableKeyString (the host birth path)
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"    // ClassByName -- the host's O(1) class resolve for a client's record
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace coop::prop_save_data {
namespace {

namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;
namespace SW = coop::save_record_wire;
namespace PT = coop::prop_element_tracker;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The body grammar, version-tagged so a future field is a parse branch and not a guess.
constexpr uint8_t kBodyVersion = 1;

// A Key is an Aprop_C save key: ASCII, at most WireKey's 31 chars.
constexpr size_t kMaxKeyChars = 31;

// The record ceiling is disc_record::MaxBodyBytes(), the slot lane's too. A lower bound would be welcome (the codec
// allocates engine memory per declared group), but a disc of sv.request rows costs 1.5 KB a row (24 rows, 36.8 KB)
// and takes 32 writes, about 50 KB. A record over it crosses as a bulk stream, never truncated: half a record
// through loadData is worse than none.
constexpr size_t kMaxOversizeLogged = 256;
std::set<std::wstring> g_oversizeLogged;   // keys whose over-ceiling record was logged, one line each

// The park: records whose prop has not arrived, or whose apply has not had a budget slot yet.
// Keyed by Key and NEVER expired (the header says why). Sized for a legitimate join: one record
// per covered prop, measured at 766 in the test world.
//
// The cap is PER SENDER, for the reason blob_chunks states about its own table: a global one lets
// one flooding peer evict every other peer's rows. A sender's records are its own to lose. Both a
// count and a byte ceiling, since a record's size is the sender's to choose.
constexpr size_t kMaxParkedPerSender  = 2048;
constexpr size_t kMaxParkBytesPerSender = 4u * 1024u * 1024u;

// An apply is a ProcessEvent into the prop's own loadData, which on the Aprop_C lineage re-runs
// init(), physicsImpact->init() and setNametag() -- the same work a save load does. Measured at
// ~0.7 ms: applying a whole join's worth in the drain frame that closes the snapshot put 519 ms on
// a frame already 1.5 s long. So applies are BUDGETED per frame and the surplus waits in the park,
// which is the queue this lane already has. An apply costs TWO dispatches, the base capture and
// loadData itself, so 8 a frame is about the same ~11 ms and a 766-record join converges in a
// second or two with every prop already correct in everything but its save payload.
constexpr int    kAppliesPerFrame = 8;
// How far into the park one frame looks. The park is ordered by Key, so the cursor rotates through
// it and nothing starves; bounded so a large park is never a per-frame walk of thousands.
constexpr size_t kParkScanPerFrame = 64;

struct Parked {
    SR::SaveRecord rec;
    uint8_t        senderSlot = 0;
    bool           intent     = false;   // a client's claim the host took, so the class gates judge its sender
    uint64_t       seq        = 0;   // arrival order, for the oldest-first eviction
    size_t         bytes      = 0;   // the body this came from, for the per-sender byte ceiling
    int            failures   = 0;   // applies that reached a dispatch and did not take
};
// A row that will not apply is kept (the park has no expiry, by design) but stops costing a
// dispatch a frame. Not covered, not resolvable and not applicable all look the same from here.
constexpr int kMaxApplyFailures = 4;
std::map<std::wstring, Parked> g_parked;
uint64_t g_parkSeq = 1;
struct SenderUse { size_t count = 0; size_t bytes = 0; };
std::map<uint8_t, SenderUse> g_parkUse;   // per-sender occupancy, so one peer cannot evict another's

// Keys whose publish was refused by the transport. A refused record is a permanent divergence
// unless it is re-sent, and it can be: the record is derivable from the live actor at any time.
// Bounded, and retried a few per frame from Drive().
constexpr size_t kMaxRetry        = 512;
constexpr int    kRetriesPerFrame = 4;
constexpr int    kMaxRetryTries   = 8;
constexpr uint64_t kRetryBackoffMs = 250;   // doubled per attempt; the refusal is usually a full queue
struct Refused {
    int      tries    = 0;
    uint64_t nextTryMs = 0;
};
// Per (key, slot): -1 is a refused broadcast, a slot is a refused send to that one peer, so two refused slots of one publish keep two retries.
std::map<std::pair<std::wstring, int>, Refused> g_retry;
coop::net::Session* g_session = nullptr;          // for the retry, which has no caller of its own


std::wstring g_parkCursor;      // where the next frame's park scan resumes
int g_applyBudget = kAppliesPerFrame;
uint64_t g_nextSweepMs = 0;
// Applied since connect, both paths. Per-record lines are not logged -- a join lands hundreds --
// so this is the number a run is read for, printed when the park empties.
uint64_t g_appliedTotal = 0;
void (*g_landObserver)(void* actor, const std::wstring& key) = nullptr;   // [dev] a drill's read at a record's land
const SR::SaveRecord* g_landRecord = nullptr;                              // [dev] the record the observer is called for, during that call only
uint32_t g_republishedOwn = 0;                                             // [dev] owned-class re-publishes, for a drill's read

coop::blob_chunks::Assembler g_asmCanonical;
coop::blob_chunks::Assembler g_asmIntent;
uint32_t g_blobSeq = 1;

std::vector<uint8_t> BuildBody(const std::wstring& key, const SR::SaveRecord& rec) {
    std::vector<uint8_t> body;
    body.push_back(kBodyVersion);
    body.push_back(static_cast<uint8_t>(key.size()));
    for (wchar_t c : key) body.push_back(static_cast<uint8_t>(c & 0x7F));
    SW::SerSave(body, rec);
    return body;
}

// Strict on format: an ill-formed body is refused whole (the receive-boundary rule -- strict on
// format, permissive on state).
bool ParseBody(const std::vector<uint8_t>& body, std::wstring& key, SR::SaveRecord& rec) {
    size_t o = 0;
    uint8_t ver = 0, keyLen = 0;
    if (!SW::RdU8(body, o, ver) || ver != kBodyVersion) return false;
    if (!SW::RdU8(body, o, keyLen) || keyLen == 0 || keyLen > kMaxKeyChars) return false;
    if (o + keyLen > body.size()) return false;
    key.assign(body.begin() + static_cast<long>(o), body.begin() + static_cast<long>(o + keyLen));
    o += keyLen;
    if (!SW::DeSave(body, o, rec)) return false;
    // A prop's own record never carries container contents (only a container slice's do,
    // container_inventory::AttachNested): carried ones would give the prop's container items of the sender's choosing.
    rec.nested.clear();
    rec.nestedCarried = false;
    // The container gaps drill's photo red: the record is applied with its signals' photos left out.
    static const bool s_photoOff = coop::config::ResolveFlag(coop::config_registry::rows::photo_record_off);
    if (s_photoOff)
        for (auto& s : rec.signals) s.image.clear();
    // The body ADDRESSES a prop by the head key and CARRIES a record whose own key field the
    // game's loadData would write onto that prop. If the two disagree the message is asking to
    // rename one prop to another's identity, so it is refused whole rather than reconciled.
    return rec.key.empty() || rec.key == key;
}

// Drop one parked row and give its sender the room back.
void Unpark(std::map<std::wstring, Parked>::iterator it) {
    SenderUse& u = g_parkUse[it->second.senderSlot];
    if (u.count) --u.count;
    u.bytes = (u.bytes > it->second.bytes) ? (u.bytes - it->second.bytes) : 0;
    g_parked.erase(it);
}

// A newer record for a Key supersedes whatever waits under it, whether the newer one is applied at
// once or parked: a predecessor left behind would be landed later by Drive or a birth, on top of it.
void DropParked(const std::wstring& key) {
    auto it = g_parked.find(key);
    if (it != g_parked.end()) Unpark(it);
}

// After an apply of a parked record: drop its row only if the row is still that record. A parked
// apply runs on a COPY of the record, since the node can be replaced or erased while loadData runs,
// and a newer record that replaced it there must survive the older one's completion.
void UnparkIfSame(const std::wstring& key, uint64_t seq) {
    auto it = g_parked.find(key);
    if (it != g_parked.end() && it->second.seq == seq) Unpark(it);
}

// A parked row meets its class's gates when it would land, since its prop may not have existed when it
// arrived: a client's claim is judged by sender, any record by whether its class lets it apply. The row
// goes (not waits) when a gate refuses it. True when it went.
bool DropRowForGates(const std::wstring& key, void* actor) {
    const auto it = g_parked.find(key);
    if (it == g_parked.end()) return false;
    if (it->second.intent && !coop::prop_record_gates::IntentAllows(actor, it->second.senderSlot)) {
        Unpark(it);
        return true;
    }
    if (it->second.intent &&
        !coop::prop_record_gates::IntentRecordAllows(actor, it->second.senderSlot, it->second.rec)) {
        Unpark(it);
        return true;
    }
    if (!coop::prop_record_gates::ApplyAllows(actor)) {
        UE_LOGI("prop_save_data: parked record for key '%ls' is dropped -- a gate on its class refuses it here",
                key.c_str());
        Unpark(it);
        return true;
    }
    return false;
}

void Park(const std::wstring& key, SR::SaveRecord&& rec, uint8_t senderSlot, size_t bytes, bool intent) {
    DropParked(key);
    SenderUse& use = g_parkUse[senderSlot];
    while (use.count >= kMaxParkedPerSender || use.bytes + bytes > kMaxParkBytesPerSender) {
        // This sender's own oldest row goes, never another sender's.
        auto oldest = g_parked.end();
        for (auto it = g_parked.begin(); it != g_parked.end(); ++it) {
            if (it->second.senderSlot != senderSlot) continue;
            if (oldest == g_parked.end() || it->second.seq < oldest->second.seq) oldest = it;
        }
        if (oldest == g_parked.end()) break;   // nothing of this sender's left to give back
        UE_LOGW("prop_save_data: slot %u is at its park ceiling (%zu rows, %zu B) -- evicting its "
                "oldest record (key '%ls'); that prop's save state is now whatever its peer holds",
                static_cast<unsigned>(senderSlot), use.count, use.bytes, oldest->first.c_str());
        Unpark(oldest);
    }
    Parked p;
    p.rec = std::move(rec);
    p.senderSlot = senderSlot;
    p.intent = intent;
    p.seq = g_parkSeq++;
    p.bytes = bytes;
    use.count += 1;
    use.bytes += bytes;
    g_parked[key] = std::move(p);
}

// A client's intent is a write into the host's world, so its RATE is bounded per sender the way
// its size is. The ceiling is generous against real play -- an eject, a drop, a hand switch are
// human-rate -- and refuses a stream. A refusal is loud once per window, not per message, because
// a flood must not become a log flood.
constexpr int      kIntentsPerWindow = 60;
constexpr uint64_t kIntentWindowMs   = 10000;
struct IntentRate { uint64_t windowStartMs = 0; int count = 0; bool warned = false; };
std::map<uint8_t, IntentRate> g_intentRate;

bool AllowIntent(uint8_t senderSlot, bool* firstRefusal = nullptr) {
    IntentRate& r = g_intentRate[senderSlot];
    const uint64_t now = NowMs();
    if (now - r.windowStartMs >= kIntentWindowMs) {
        r.windowStartMs = now;
        r.count = 0;
        r.warned = false;
    }
    if (++r.count <= kIntentsPerWindow) return true;
    if (!r.warned) {
        r.warned = true;
        if (firstRefusal) *firstRefusal = true;
        UE_LOGW("prop_save_data: slot %u is past %d save-record intents in %llu ms -- refusing the "
                "rest of this window", static_cast<unsigned>(senderSlot), kIntentsPerWindow,
                static_cast<unsigned long long>(kIntentWindowMs));
    }
    return false;
}

// THE ONE APPLY. Every path that writes a record onto an actor goes through here, because the
// class gate belongs with the write and not with the send: `Covers` answers both "does this class
// carry save state of its own" and "has another lane claimed it", and a record that reaches a
// claimed class would write the field that lane arbitrates with a compare-and-swap.
// `intentSlot` is the client slot whose record intent this is, -1 for the host's own record. On the HOST a client's
// intent keeps the host's own values at the fields a lane owns of the class (prop_record_claims). The record the host
// awaits from that very slot (ExpectRecordFor) is exempt unless the class's claim judges it and refuses: it births a NEW
// prop from what the dropper held. MTA drops a client's change to a protected key whole and sends nothing back
// (CGame.cpp:2745-2752); this splices the owned fields out of a record that also carries fields the client may set. The
// re-publish puts the author's copy right at a HostOnly field only: an EveryPeer field is the author's own to keep, and its
// lane's state kind puts it right. A CLIENT's apply of the host's record keeps the client copy's own value at the fields a
// lane owns on every peer (KeepScope::EveryPeer): the lane's state kind is their one writer there.
// `refused` is set when the keep could not be made: the record was not applied and is not to wait.
bool TryApply(void* actor, const std::wstring& key, const SR::SaveRecord& rec, int intentSlot = -1,
              bool* refused = nullptr) {
    if (!actor) return false;
    if (!Covers(actor)) { coop::dev::food_clock_probe::NoteRefused(actor); return false; }
    // The HOST applies only a CLIENT's record here (its receive edge refuses a canonical from a
    // client): it resolves the record's class names from the classes it holds, so a client's name
    // never makes it load (LookupOnly). A CLIENT applies only the host's own record, and loads a class
    // it has not loaded. Immediate there: the record applies in place to a live actor and answers true or false at
    // once, so the apply cannot wait for a load (a food or a disc names few classes).
    const bool host = PT::SessionIsHost();
    const SR::ClassLoad load = host ? SR::ClassLoad::LookupOnly : SR::ClassLoad::Immediate;
    SR::RecordKeep keep;
    static const bool s_keepOff = coop::config::ResolveFlag(coop::config_registry::rows::fieldmask_off);   // [dev] the red
    static const bool s_maskDrop = coop::config::ResolveFlag(coop::config_registry::rows::fieldmask_mask_drop);   // [dev] the drop red
    static const bool s_clientKeepOff = coop::config::ResolveFlag(coop::config_registry::rows::fieldmask_client_keep_off);   // [dev] the client red
    if (host && !s_keepOff && intentSlot >= 0) {
        keep.fields = coop::prop_record_claims::OwnedFieldsFor(actor);   // empty for almost every class: asked first
        if (!keep.fields.empty() && !s_maskDrop && coop::prop_record_awaits::AwaitsRecordFrom(key, static_cast<uint8_t>(intentSlot))) {
            // The awaited record births a new prop from what the dropper held, so it is exempt from the keep, unless the class's
            // lane judges the record (prop_record_claims AcceptFn) and refuses it: then its fields stay in the keep.
            const coop::prop_record_claims::AcceptFn accept = coop::prop_record_claims::ClientRecordAcceptFor(actor);
            if (!accept || accept(actor, static_cast<uint8_t>(intentSlot), rec)) keep.fields.clear();
            else coop::prop_record_claims::NoteClientRecordRefused(actor, static_cast<uint8_t>(intentSlot));
        }
    } else if (!host && !s_clientKeepOff) {
        // MTA's client applies the server's element data unconditionally (CElementRPCs.cpp:84-100) and never sends a key it does not
        // sync (CGame.cpp:2745-2780); here the record is the game's opaque getData blob, which carries fields another lane owns, so
        // the receiver splices its own value in.
        keep.fields = coop::prop_record_claims::EveryPeerFieldsFor(actor);   // empty for almost every class: asked first
    }
    const bool masked = !keep.fields.empty();
    const uint8_t fromSlot = host ? static_cast<uint8_t>(intentSlot) : 0;   // a client's record is from the host, slot 0
    if (!SR::ApplyRecord(actor, rec, load, masked ? &keep : nullptr)) {
        if (keep.refused) {
            if (coop::prop_record_claims::NoteCaptureFailed(actor, fromSlot))
                UE_LOGW("prop_save_data: slot %u's record for key '%ls' is refused -- this peer's own value of a field a lane owns "
                        "could not be read, and a record is never applied unkept (said once per slot and class)",
                        static_cast<unsigned>(fromSlot), key.c_str());
            if (refused) *refused = true;
        }
        return false;
    }
    if (masked) coop::prop_record_claims::NoteKept(actor, fromSlot, keep.replaced);
    ++g_appliedTotal;
    coop::dev::food_clock_probe::NoteApply(actor, key, rec);
    coop::atv_drill_events::NoteRecordLanded(actor);   // [dev] the ATV drill's charge of a battery mirror; one compare with the row off
    if (g_landObserver) {                              // [dev] the bucket drill's read of the host's copy at the land
        g_landRecord = &rec;
        g_landObserver(actor, key);
        g_landRecord = nullptr;
    }
    // The author's record has LANDED, so the host may publish this key again, and does so here, from
    // what it now holds: a peer that became ready while the key was awaited was declined by its join
    // seed then. Not at its arrival: a record that arrives before the host's actor is indexed is
    // parked, and the spawn drain runs in that gap and would publish the class default it spawned.
    // A kept record is not the awaited author's unless it comes from the awaited slot: another sender's land
    // leaves the wait to the one it names.
    if (coop::prop_record_awaits::EndLanded(key, masked ? intentSlot : -1) && g_session) Publish(g_session, actor, key);
    return true;
}

// Apply to the live actor if there is one, park by Key if there is not. Both arrival paths land
// here, so the predecessor rule is kept in one place. True when the record was applied.
// `budgeted` spends the per-frame apply budget; the host's take of a client intent does not, its
// rate being bounded per sender at the door. `keepRefused` is set when the keep could not be made (either side): the record
// was dropped.
bool LandRecord(const std::wstring& key, SR::SaveRecord&& rec, uint8_t senderSlot, size_t bytes,
                bool budgeted, bool intent, bool* keepRefused = nullptr) {
    // The predecessor goes BEFORE the apply, so a record parked under this Key while loadData runs
    // can only be a newer one, and nothing below removes it.
    DropParked(key);
    // A join hands this lane hundreds of arrivals at once: a prop the index does not know yet is
    // parked and retried at O(1) on the next frame, never searched for.
    void* actor = (!budgeted || g_applyBudget > 0) ? coop::prop_key_index::Find(key) : nullptr;
    // A prop in this player's hands (or under a drive) takes no record: loadData restores a wall
    // attachable's stuck state, and a held camera re-stuck ~0.45 s after the grab that way (measured,
    // join tail). The holder is the authority while it holds, so the record waits in the park and
    // the drain applies it once the prop is let go.
    if (actor && coop::remote_prop::IsOwnedHere(actor)) {
        UE_LOGI("prop_save_data: record for key '%ls' waits -- the prop is held here", key.c_str());
        actor = nullptr;
    }
    // A class with a gate on the apply (an editor open on the prop here: its edit is the newer state and
    // its own close publishes it) drops the record. Dropped, not parked: a parked row would land on top
    // of the close once the class lets go.
    if (actor && !coop::prop_record_gates::ApplyAllows(actor)) {
        UE_LOGI("prop_save_data: record for key '%ls' is not applied -- a gate on its class refuses it here",
                key.c_str());
        return false;
    }
    bool refused = false;
    if (actor && TryApply(actor, key, rec, intent ? static_cast<int>(senderSlot) : -1, &refused)) {
        if (budgeted) --g_applyBudget;
        return true;
    }
    if (refused) {   // the keep could not be made: the record is dropped, not parked
        if (keepRefused) *keepRefused = true;
        return false;
    }
    if (g_parked.count(key)) return false;   // a newer record arrived during the apply; it stays
    Park(key, std::move(rec), senderSlot, bytes, intent);
    return false;
}

// The host's re-publish of a client's record intent that landed: its OWN copy for a class whose fields a lane owns (the
// client's bytes there carry values the keep did not take), the client's bytes for every other class.
void RepublishLanded(coop::net::Session* s, void* actor, const std::wstring& key, const SR::SaveRecord& rec) {
    static const bool s_raw = coop::config::ResolveFlag(coop::config_registry::rows::fieldmask_republish_raw);   // [dev] red
    if (actor && !coop::prop_record_claims::OwnedFieldsFor(actor).empty()) {
        ++g_republishedOwn;
        if (!s_raw) { Publish(s, actor, key); return; }
    }
    // The one publish that is not rebuilt from live state: the client's bytes, relayed. A peer whose feeder takes the key is sent
    // these bytes at its turn, the newest relayed for the key; a later publish rebuilt from the prop supersedes them.
    const auto body = std::make_shared<const std::vector<uint8_t>>(BuildBody(key, rec));
    coop::props::record_feeder::Kept kept;
    kept.body = body;
    kept.head.kind = coop::net::ReliableKind::PropSaveData;
    internal::SendBody(s, -1, key, *body, &kept);
}

}  // namespace

namespace internal {
// The record lane's capture, split from its send: the actor's own getData, the body of it. False when the capture fails.
bool CaptureBody(void* actor, const std::wstring& key, std::vector<uint8_t>& body) {
    SR::SaveRecord rec;
    if (!SR::CaptureRecord(actor, rec)) return false;
    coop::dev::food_clock_probe::NotePublish(actor, key, rec);
    body = BuildBody(key, rec);
    return true;
}

uint32_t NextBlobSeq() { return g_blobSeq++; }

// The key a body names, read off its head without parsing the record; empty when the head is ill-formed.
std::wstring HeadKey(const std::vector<uint8_t>& b) {
    const bool ok = b.size() >= 2 && b[0] == kBodyVersion && b[1] != 0 && b[1] <= kMaxKeyChars && 2u + b[1] <= b.size();
    return ok ? std::wstring(b.begin() + 2, b.begin() + 2 + b[1]) : std::wstring();
}

// blob_chunks' own contract: a refused blob is retried whole under a fresh seq. Doing that is what makes the header's "a
// dropped record is a permanent divergence" false, so the key goes on the retry register rather than into a warning nobody
// can act on.
void NoteRefused(const std::wstring& key, int peerSlot) {
    if (g_retry.count({key, peerSlot})) return;   // the same key refused again: keeps its attempt count
    if (g_retry.size() < kMaxRetry) {
        g_retry[{key, peerSlot}] = Refused{};
    } else {
        UE_LOGW("prop_save_data: the retry register is full (%zu) -- the record for key "
                "'%ls' is dropped and that peer's copy of this prop stays divergent",
                kMaxRetry, key.c_str());
    }
}
}  // namespace internal

bool Covers(void* actor) {
    if (!actor) return false;
    void* cls = R::ClassOf(actor);
    if (!SR::OverridesGetData(cls)) return false;
    return !coop::prop_record_claims::ClassOwned(cls);
}

bool Publish(coop::net::Session* s, void* actor, const std::wstring& key, size_t* bytesOut) {
    if (!s || !actor || key.empty() || key.size() > kMaxKeyChars) return false;
    // Nobody to publish to: return before the capture, not at the send. A host loading its own
    // world births every keyed prop it owns, and paying getData plus a serialize per prop for a
    // send that cannot land is the whole cost of the lane spent on nothing.
    if (!s->connected() || !s->AnyWorldReadyPeer()) return false;
    if (coop::prop_record_awaits::StillAwaited(key)) return false;       // the author's own record is still in flight
    g_session = s;
    if (!Covers(actor)) { coop::dev::food_clock_probe::NoteRefused(actor); return false; }
    if (internal::AllHeld(s, -1, key)) return true;   // every peer's feeder holds it: marked again, captured at its turn
    std::vector<uint8_t> body;
    if (!internal::CaptureBody(actor, key, body)) {
        UE_LOGW("prop_save_data: getData failed on the prop keyed '%ls' -- no record published",
                key.c_str());
        return false;
    }
    if (bytesOut) *bytesOut = body.size();
    return internal::SendBody(s, -1, key, body);
}

bool PublishHostBirth(coop::net::Session* s, void* actor) {
    if (!s || !actor || !PT::SessionIsHost()) return false;
    if (!Covers(actor)) {
        coop::prop_birth_ledger::NoteUncovered();
        return false;
    }
    size_t bytes = 0;
    if (!Publish(s, actor, ue_wrap::prop::GetInteractableKeyString(actor), &bytes)) {
        // Declined, not lost: the author's own record is still owed (a birth from a client's
        // intent), no peer is in the world yet, or the transport refused and the retry holds it.
        coop::prop_birth_ledger::NoteDeclined();
        return false;
    }
    coop::prop_birth_ledger::NoteSent(R::ClassNameOf(actor), bytes);
    return true;
}

bool PublishToSlot(coop::net::Session* s, int peerSlot, void* actor, const std::wstring& key) {
    if (!s || !actor || peerSlot < 0 || key.empty() || key.size() > kMaxKeyChars) return false;
    if (!s->IsSlotWorldReady(peerSlot)) return false;
    if (coop::prop_record_awaits::StillAwaited(key)) return false;       // the author's own record is still in flight
    g_session = s;
    if (!Covers(actor)) { coop::dev::food_clock_probe::NoteRefused(actor); return false; }
    if (internal::AllHeld(s, peerSlot, key)) return true;   // this slot's feeder holds it: marked again, captured at its turn
    std::vector<uint8_t> body;
    if (!internal::CaptureBody(actor, key, body)) return false;
    return internal::SendBody(s, peerSlot, key, body);
}

bool PublishWithSpawn(coop::net::Session* s, void* actor, const coop::net::WireKey& key,
                      int peerSlot) {
    if (key.len == 0 || key.len > kMaxKeyChars) return false;   // a keyless prop has no identity to address
    std::wstring w;
    w.reserve(key.len);
    for (uint8_t i = 0; i < key.len; ++i) w.push_back(static_cast<wchar_t>(key.data[i]));
    return peerSlot < 0 ? Publish(s, actor, w) : PublishToSlot(s, peerSlot, actor, w);
}

// A client's intent the host will not take is answered with the host's own record of that prop, to the sender alone, so a
// copy the client already changed here un-diverges (MTA answers every refused request to its asker, CGame.cpp:3041-3043 and
// 3347-3363). Nothing is sent for a key the host does not hold or a class this lane does not carry.
void AnswerRefused(coop::net::Session& s, uint8_t senderSlot, const std::wstring& key) {
    if (key.empty()) return;
    void* const actor = coop::prop_key_index::Find(key);
    if (!actor || !Covers(actor)) return;
    PublishToSlot(&s, senderSlot, actor, key);
}

namespace {

// What a record body does here, from either arrival: the chunks of a blob assembled (OnChunk) or the raw bytes of a bulk stream
// (OnBulkBody). `bulk`: the body crossed on a stream, so the blob ceiling does not bind it (the stream's own bound did, at its
// Begin) and its apply is not budgeted (the stream's heavy apply paces it, one a tick). False when the body is refused; a record
// that lands or parks is true.
bool IngestBody(coop::net::Session& s, const std::vector<uint8_t>& body, uint8_t senderSlot, bool intent, bool bulk) {
    // The sender's own ceiling, applied on receive: a body above it would be applied here and then REFUSED on
    // the re-publish, leaving this peer holding state no other peer can be given. One line per key.
    if ((!bulk || coop::disc_record::CeilingRed()) && body.size() > coop::disc_record::MaxBodyBytes()) {
        if (g_oversizeLogged.size() >= kMaxOversizeLogged) g_oversizeLogged.clear();   // turns over, never quiet
        const std::wstring named = internal::HeadKey(body);
        if (g_oversizeLogged.insert(named).second) {
            UE_LOGW("prop_save_data: %s body for key '%ls' from slot %u is %zu B, over the %zu ceiling -- "
                    "refused (said once per key)", intent ? "intent" : "record", named.c_str(),
                    static_cast<unsigned>(senderSlot), body.size(), coop::disc_record::MaxBodyBytes());
            if (intent) AnswerRefused(s, senderSlot, named);
        }
        return false;
    }
    bool firstRefusal = false;
    if (intent && !AllowIntent(senderSlot, &firstRefusal)) {
        if (firstRefusal) AnswerRefused(s, senderSlot, internal::HeadKey(body));   // once a window: the answer is bounded by the bucket
        return false;
    }

    std::wstring key;
    SR::SaveRecord rec;
    if (!ParseBody(body, key, rec)) {
        UE_LOGW("prop_save_data: ill-formed %s body from slot %u (%zu B) -- dropped whole",
                intent ? "intent" : "record", static_cast<unsigned>(senderSlot), body.size());
        if (intent) AnswerRefused(s, senderSlot, internal::HeadKey(body));
        return false;
    }
    if (!intent) {
        LandRecord(key, std::move(rec), senderSlot, body.size(), /*budgeted=*/!bulk, /*intent=*/false);
        return true;
    }
    // The host takes a client's claim: apply or park it locally, then re-publish it as the canonical so every peer --
    // the author included, as the acknowledgement -- takes the same bytes from the same authority. A birth's record (a
    // prop the host spawned from this author's intent) is published by its land instead (TryApply).
    g_session = &s;
    void* actor = coop::prop_key_index::Find(key);
    if (actor && !Covers(actor)) {
        // The claim names a class another lane owns, or one that carries no save state of its own.
        // Neither applying nor re-publishing it is this lane's business, and re-publishing would
        // put the field that lane arbitrates on the wire from a second address space.
        UE_LOGW("prop_save_data: client record for key '%ls' (slot %u) names a class this lane does "
                "not carry -- dropped, not republished",
                key.c_str(), static_cast<unsigned>(senderSlot));
        return false;
    }
    const bool birth = coop::prop_record_awaits::Awaited(key);
    // A class that has a rule about who writes its record judges the sender here (the gate logs its
    // refusals). A record for a prop this host does not index yet is judged where it lands, from the park.
    if (actor && !coop::prop_record_gates::IntentAllows(actor, senderSlot)) {
        AnswerRefused(s, senderSlot, key);
        return false;
    }
    if (actor && !coop::prop_record_gates::IntentRecordAllows(actor, senderSlot, rec)) return false;
    // A claim is published to every peer only once it has landed here and passed its class's gates; one
    // that parked is published by its land (Drive, ApplyParked), never at arrival unjudged.
    bool keepRefused = false;
    const bool landed = LandRecord(key, SR::SaveRecord(rec), senderSlot, body.size(), /*budgeted=*/false,
                                   /*intent=*/true, &keepRefused);
    if (keepRefused) {   // dropped: the author's copy still holds what it sent, so it is answered with the host's own
        AnswerRefused(s, senderSlot, key);
        return false;
    }
    if (landed) {
        UE_LOGI("prop_save_data: HOST took a client record (key '%ls', slot %u) -- %s",
                key.c_str(), static_cast<unsigned>(senderSlot),
                birth ? "published from its land" : "republishing");
    } else {
        UE_LOGI("prop_save_data: HOST did not land a client record yet (key '%ls', slot %u) -- %s",
                key.c_str(), static_cast<unsigned>(senderSlot),
                birth ? "published when it lands" : "published if it lands");
    }
    if (landed && !birth) RepublishLanded(&s, actor, key, rec);
    return true;
}

}  // namespace

void OnChunk(coop::net::Session& s, const coop::net::BlobChunkPayload& p, uint8_t senderSlot,
             bool intent) {
    // An intent is a claim addressed to the authority; a client receiving one has nothing to do
    // with it, and honouring it would make every peer an author. A canonical is the other half of
    // the same rule: only the host writes one, and the host's receive edge refuses a client's
    // (client_authorship.h). A refusal of a message sent by the wrong role, not a gate on state --
    // a record is never refused for what it says, though the host keeps its own owned fields out of it (TryApply).
    if (intent && !PT::SessionIsHost()) return;
    std::vector<uint8_t> body;
    if (!(intent ? g_asmIntent : g_asmCanonical).OnChunk(p, senderSlot, body)) return;
    IngestBody(s, body, senderSlot, intent, /*bulk=*/false);
}

bool OnBulkBody(coop::net::Session& s, const std::vector<uint8_t>& body, uint8_t senderSlot) {
    // The stream's direction is the sender's role: the host takes a client's claim, a client the host's canonical.
    return IngestBody(s, body, senderSlot, /*intent=*/PT::SessionIsHost(), /*bulk=*/true);
}

void DropParkedFor(const std::wstring& key) { DropParked(key); }

bool ApplyParked(void* actor, const std::wstring& key) {
    if (!actor || key.empty()) return false;
    coop::props::record_bulk_sink::NoteBorn(key);   // a prop of this key is here: a stream for it is for a live prop
    auto it = g_parked.find(key);
    if (it == g_parked.end()) return false;
    // ApplyRecord's bool is the DISPATCH's, not the Blueprint's: Aprop_C::loadData never assigns
    // its `return` out-param at all, so there is no refusal to read. A failure here is a codec or
    // reflection failure, and the record stays parked for the next frame to retry.
    if (DropRowForGates(key, actor)) return false;
    const uint64_t seq = it->second.seq;
    const SR::SaveRecord rec(it->second.rec);
    const bool republish = it->second.intent && !coop::prop_record_awaits::Awaited(key);
    const int intentSlot = it->second.intent ? static_cast<int>(it->second.senderSlot) : -1;
    bool refused = false;
    if (!TryApply(actor, key, rec, intentSlot, &refused)) {
        if (refused) UnparkIfSame(key, seq);   // the keep could not be made: the record is dropped, not retried
        return false;
    }
    UE_LOGI("prop_save_data: parked record applied at birth (key '%ls')", key.c_str());
    UnparkIfSame(key, seq);
    if (republish && g_session) RepublishLanded(g_session, actor, key, rec);
    return true;
}

// Re-send a few refused records per frame, re-captured from the live actor so what goes out is
// current rather than a stale copy of what was refused.
void DriveRetries() {
    if (g_retry.empty() || !g_session) return;
    const uint64_t now = NowMs();
    int sent = 0;
    for (auto it = g_retry.begin(); it != g_retry.end() && sent < kRetriesPerFrame;) {
        if (now < it->second.nextTryMs) { ++it; continue; }
        void* actor = nullptr;
        const auto read = coop::prop_key_index::Resolve(it->first.first, &actor);
        if (read == coop::prop_key_index::Read::Pending) {  // cannot tell yet: ask again after the base wait
            it->second.nextTryMs = now + kRetryBackoffMs;
            ++it;
            continue;
        }
        if (read == coop::prop_key_index::Read::Miss) { it = g_retry.erase(it); continue; }  // gone: nothing to re-send
        if (it->second.tries >= kMaxRetryTries) {
            UE_LOGW("prop_save_data: gave up re-sending the record for key '%ls' after %d "
                    "attempts -- that peer's copy of this prop stays divergent",
                    it->first.first.c_str(), kMaxRetryTries);
            it = g_retry.erase(it);
            continue;
        }
        // Charge the attempt and back off BEFORE publishing. A refusal re-enters this row through
        // SendBody and keeps the count, so a full queue -- which is what refuses in the first
        // place -- is retried on a widening interval instead of four times a frame forever. The
        // row is left in place when Publish declines for a transient reason (no world-ready peer
        // during a joiner's load window, the author's own record still owed), which is exactly the
        // state that produced the refusal.
        ++it->second.tries;
        it->second.nextTryMs = now + (kRetryBackoffMs << (it->second.tries - 1));
        const int slot = it->first.second;
        const std::wstring key = it->first.first;
        ++sent;
        const bool ok = (slot < 0) ? Publish(g_session, actor, key)
                                   : PublishToSlot(g_session, slot, actor, key);
        if (ok) it = g_retry.erase(it);
        else    ++it;
    }
}

void Drive() {
    DriveRetries();
    // A fresh apply budget per frame, then spend what is left of it on the park. The scan resumes
    // at the cursor and wraps, so a record whose prop appears late is reached in bounded time
    // however large the park is.
    g_applyBudget = kAppliesPerFrame;
    size_t looked = 0;
    int    applied = 0;
    auto it = g_parked.lower_bound(g_parkCursor);
    while (looked < kParkScanPerFrame && g_applyBudget > 0 && !g_parked.empty()) {
        if (it == g_parked.end()) { it = g_parked.begin(); g_parkCursor.clear(); }
        ++looked;
        // The Key by VALUE, and the walk resumes by it rather than by `it`: loadData re-runs the
        // prop's init(), from which a re-entrant apply or land for this same Key can erase or
        // replace the node this iterator names.
        const std::wstring key = it->first;
        void* actor = (it->second.failures < kMaxApplyFailures)
                          ? coop::prop_key_index::Find(key) : nullptr;
        // A held prop's record waits for its release (LandRecord's reason). It is skipped before the
        // budget is spent and is no failure: the row stays, and a later frame's scan applies it.
        if (actor && coop::remote_prop::IsOwnedHere(actor)) actor = nullptr;
        if (actor && DropRowForGates(key, actor)) actor = nullptr;
        if (actor) {
            // The budget buys a DISPATCH, not a success: a row whose apply fails past the base
            // capture has already paid for one, and counting only successes let a handful of
            // failing rows pay a dispatch each, every frame, forever.
            --g_applyBudget;
            const uint64_t seq = it->second.seq;
            const SR::SaveRecord rec(it->second.rec);
            const bool republish = it->second.intent && !coop::prop_record_awaits::Awaited(key);
            const int intentSlot = it->second.intent ? static_cast<int>(it->second.senderSlot) : -1;
            bool refused = false;
            if (TryApply(actor, key, rec, intentSlot, &refused)) {
                ++applied;
                UnparkIfSame(key, seq);
                // A client's claim that waited in the park is published as the canonical now that it landed.
                if (republish && g_session) RepublishLanded(g_session, actor, key, rec);
            } else if (refused) {
                UnparkIfSame(key, seq);   // the keep could not be made: the record is dropped, not retried
            } else {
                auto row = g_parked.find(key);
                if (row != g_parked.end() && row->second.seq == seq &&
                    ++row->second.failures == kMaxApplyFailures) {
                    UE_LOGW("prop_save_data: the record for key '%ls' failed to apply %d times -- "
                            "it stays parked but is no longer retried; that prop keeps its own "
                            "state", key.c_str(), kMaxApplyFailures);
                }
            }
        }
        g_parkCursor = key;
        it = g_parked.upper_bound(key);
    }
    if (applied && !g_parked.empty()) {
        UE_LOGI("prop_save_data: applied %d parked record(s) this frame (%zu still parked)",
                applied, g_parked.size());
    } else if (applied) {
        UE_LOGI("prop_save_data: park drained -- %llu record(s) applied since connect",
                static_cast<unsigned long long>(g_appliedTotal));
    }

    // The assembler TTL sweep is 1 Hz, not per frame: a half-assembly is minutes old before it is
    // stale, and this runs from the gameplay tick.
    const uint64_t nowMs = NowMs();
    if (nowMs < g_nextSweepMs) return;
    g_nextSweepMs = nowMs + 1000;
    const auto now = std::chrono::steady_clock::now();
    g_asmCanonical.Sweep(now, std::chrono::seconds(30));
    g_asmIntent.Sweep(now, std::chrono::seconds(30));
    coop::prop_birth_ledger::Tick(nowMs);
}

void OnDisconnect() {
    coop::prop_birth_ledger::OnDisconnect(NowMs());
    g_parkCursor.clear();
    g_applyBudget = kAppliesPerFrame;
    g_nextSweepMs = 0;
    g_appliedTotal = 0;
    g_retry.clear();
    g_oversizeLogged.clear();
    internal::ResetSaid();
    g_intentRate.clear();
    g_parkUse.clear();
    g_session = nullptr;
    coop::prop_record_awaits::OnDisconnect();
    // The codec's per-class override answers are world-scoped: a Blueprint class can be unloaded and
    // reloaded across a level change, and a stale UClass pointer would answer for a class that no
    // longer exists. prop_C itself is class_ready's: set when it loads, and again when it loads again.
    SR::ResetCodecCache();
    coop::prop_record_claims::OnDisconnect();
    g_parked.clear();
    g_parkSeq = 1;
    g_asmCanonical.Clear();
    g_asmIntent.Clear();
    g_blobSeq = 1;
}

void OnPeerGone(uint8_t senderSlot) {
    g_asmCanonical.ClearSlot(senderSlot);
    g_asmIntent.ClearSlot(senderSlot);
    for (auto it = g_parked.begin(); it != g_parked.end();) {
        if (it->second.senderSlot == senderSlot) { const auto dead = it++; Unpark(dead); }
        else ++it;
    }
    // The occupancy goes with the rows: left behind, a recycled slot's next occupant is wedged to one parked record.
    g_parkUse.erase(senderSlot);
    g_intentRate.erase(senderSlot);   // and a fresh occupant starts with a fresh rate window
    coop::prop_record_awaits::OnPeerGone(senderSlot);
}

namespace dev {
bool Unsettled(const std::wstring& key) {
    const auto it = g_retry.lower_bound({key, -2});   // every slot of the key, a refused broadcast (-1) first
    return g_parked.count(key) != 0 || (it != g_retry.end() && it->first.first == key);
}
void SetLandObserver(LandObserver fn) { g_landObserver = fn; }
const SR::SaveRecord* LandedRecord() { return g_landRecord; }

uint32_t RepublishedOwn() { return g_republishedOwn; }
}  // namespace dev
}  // namespace coop::prop_save_data
