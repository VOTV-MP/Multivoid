// coop/world/ground_hose_sync.cpp -- see coop/world/ground_hose_sync.h.

#include "coop/world/ground_hose_sync.h"

#include "coop/config/config.h"   // the garden hose drill's red arms
#include "coop/config/config_registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/net_pump.h"
#include "coop/session/poll_timer.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/actor_end_play.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::ground_hose_sync {
namespace {

namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace R = ue_wrap::reflection;
namespace W = coop::save_record_wire;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;
using SaveRecord = ue_wrap::save_record::SaveRecord;

// What changes a hose a player can reach is announced by the game, so the lane watches and polls nothing. Watched:
// finish (the route is final; prop_sprinkler's connectHose writes the sprinkler AFTER its finish, so the record is read at
// the next drain, and processKeys, the load's tie of a saved hose to its faucet, also finishes it and is no player's),
// detachSprinkler (the sprinkler cut) and gen from another actor's script (the faucet's pickup, which drops the first
// point and clears `faucet`). Not watched: resume (the tick on; its finish comes, and IsLaying reads the tick where a
// decision needs it), addPoint and ReceiveTick (the laying, point by point: not final). A hose's end is the engine's end of
// play, the moment of the destroy, where the object index's delete list reports at the purge, tens of seconds later.
UE_FACT_FN(kRowFinish, "ground_hose_sync", L"groundHose_C", L"finish", Declared);
UE_FACT_FN(kRowDetach, "ground_hose_sync", L"groundHose_C", L"detachSprinkler", Declared);
UE_FACT_FN(kRowGen, "ground_hose_sync", L"groundHose_C", L"gen", Declared);
constexpr int kTagFinish = 0x47485346;   // 'GHSF'
constexpr int kTagDetach = 0x47485344;   // 'GHSD'
constexpr int kTagGen = 0x47485347;      // 'GHSG'

constexpr uint8_t kOpState = 1;   // GroundHoseState: the record. GroundHoseIntent: a route, the client's record
constexpr uint8_t kOpGone = 2;    // the hose went (state) or was taken up (intent)

// A record's points leave the blob bound (blob_chunks::MaxBlobBytes) less this headroom, at three floats each: the
// record's own header, the two keys and the empty groups around them.
constexpr size_t kBlobHeadroomBytes = 2048;
constexpr size_t kMaxPoints = (coop::blob_chunks::MaxBlobBytes() - kBlobHeadroomBytes) / (3 * sizeof(float));
constexpr float kRouteReachCm = 1000.f;   // a route's sender from its last point: the coil finishes where it stands
constexpr float kTakeReachCm = 800.f;     // a removal's sender from the nearest point
constexpr size_t kMaxClientHoses = 64;    // hoses the host lays for clients, all told
constexpr auto kStateLife = std::chrono::seconds(10);   // a state whose faucet is not here yet waits this long
constexpr auto kEchoLife = std::chrono::seconds(5);     // a client's route the host has not answered by then was refused
constexpr auto kRetryEvery = std::chrono::seconds(1);   // a send the lane refused is tried again this often
constexpr auto kSweepEvery = std::chrono::seconds(1);
constexpr auto kAssemblyTtl = std::chrono::seconds(20);

std::atomic<coop::net::Session*> g_session{nullptr};
coop::session::PollTimer g_poll{std::chrono::milliseconds(250)};   // the waiting states only: nothing announces an end's birth
coop::blob_chunks::Assembler g_asmState, g_asmIntent;
Clock::time_point g_lastSweep{};
uint32_t g_blobSeq = 0;
int g_applying = 0;   // the lane's own apply is running: its finish and detach are not a player's
bool g_installed = false;
bool g_watchTaken = false, g_watchSettled = false;

// A hose the lane's own apply is writing: the game's finish and detachSprinkler run inside it.
struct Applying {
    Applying() { ++g_applying; }
    ~Applying() { --g_applying; }
};

// The hoses an event named, read at the next drain and not inside the call that named them, so a function that writes
// more after its finish (connectHose's sprinkler) has written it. `force` sends although the print is the one told.
struct Dirty {
    ue_wrap::CachedObjRef ref;
    bool force = false;
    Clock::time_point due{};
};
std::vector<Dirty> g_dirty;
// A hose's end of play, from the sink, which reads nothing of the actor.
struct Death {
    void* hose = nullptr;
    std::wstring key;
    Clock::time_point due{};
};
std::vector<Death> g_deaths;
std::unordered_map<void*, std::wstring> g_tracked;   // the hoses a peer has told, by pointer, for the sink: key

// A record the wire could not carry, by key: its print, so the same record is refused once.
std::unordered_map<std::wstring, uint64_t> g_unsendable;

// HOST: what each hose last told the clients.
struct Row {
    ue_wrap::CachedObjRef ref;
    uint64_t print = 0;
};
std::unordered_map<std::wstring, Row> g_rows;
struct Intent {
    int slot = 0;
    uint8_t op = 0;
    std::wstring key;
    SaveRecord rec;
};
std::vector<Intent> g_intents;
size_t g_clientLaid = 0;

// CLIENT: the host's hoses as last laid here, the states waiting to be laid and the hoses this player laid.
struct Known {
    ue_wrap::CachedObjRef ref;
    uint64_t print = 0;
    uint64_t awaiting = 0;   // the print of this player's last route, until the host's state answers it
    Clock::time_point sentAt{};
};
std::unordered_map<std::wstring, Known> g_known;
struct Pending {
    uint8_t op = 0;
    SaveRecord rec;
    Clock::time_point at{};
};
std::unordered_map<std::wstring, Pending> g_inbox;
bool g_inboxFresh = false;   // a state arrived since the inbox was last tried

uint32_t g_sent = 0, g_applied = 0, g_routes = 0, g_refused = 0;

coop::net::Session* Live() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() ? s : nullptr;
}

bool ValidKey(const std::wstring& k) {
    if (k.empty() || k == L"None" || k.size() > 128) return false;
    for (wchar_t c : k)
        if (c < 32 || c > 126) return false;
    return true;
}

bool InWorld(float v) { return std::isfinite(v) && std::fabs(v) <= coop::net::kMaxCoord; }

// A hose's record as the wire may carry it: the class is the hose's, the two keys are there, every point is in the
// world and there are not too many.
bool RecordSane(const SaveRecord& r) {
    if (r.className != L"groundHose_C" || r.vectors.empty() || r.vectors[0].size() < 2 || r.vectors[0].size() > kMaxPoints)
        return false;
    std::wstring f, s;
    if (!H::RecordKeys(r, f, s)) return false;
    for (size_t i = 0; i < r.xform.size(); ++i)
        if (!std::isfinite(r.xform[i]) || (i >= 4 && i <= 6 && !InWorld(r.xform[i]))) return false;
    for (const auto& grp : r.vectors)
        for (const auto& v : grp)
            if (!InWorld(v[0]) || !InWorld(v[1]) || !InWorld(v[2])) return false;
    return true;
}

// What a hose is, for "has it changed" and "is this the host's answer to my route": its key, its points and its two
// keys. Not its transform, which a load and a read round by a bit, nor the base record, which each peer fills its own.
uint64_t Print(const SaveRecord& r) {
    std::vector<uint8_t> b;
    W::AppWStr(b, r.key);
    if (!r.vectors.empty())
        for (const auto& p : r.vectors[0])
            for (float v : p) W::AppF32(b, v);
    if (!r.names.empty())
        for (const auto& n : r.names[0]) W::AppWStr(b, n);
    return coop::blob_chunks::Fnv64(b);
}

std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key, const SaveRecord* rec) {
    std::vector<uint8_t> b;
    W::AppU8(b, op);
    W::AppWStr(b, key);
    if (rec) W::SerSave(b, *rec);
    return b;
}

bool Parse(const std::vector<uint8_t>& b, uint8_t& op, std::wstring& key, SaveRecord& rec) {
    size_t o = 0;
    if (!W::RdU8(b, o, op) || !W::RdWStr(b, o, key) || !ValidKey(key)) return false;
    if (op == kOpGone) return o == b.size();
    return op == kOpState && W::DeSave(b, o, rec) && o == b.size() && rec.key == key && RecordSane(rec);
}

// A record this peer read from a hose and the wire can carry: sane, and its blob under the transport's bound. One that is
// not is said once, with its key and size, and remembered by its print, so the next event on the same record is silent.
bool Sendable(const SaveRecord& rec, const std::vector<uint8_t>& blob, const std::wstring& key, uint64_t print) {
    if (RecordSane(rec) && blob.size() <= coop::blob_chunks::MaxBlobBytes()) return true;
    auto it = g_unsendable.find(key);
    if (it == g_unsendable.end() || it->second != print) {
        g_unsendable[key] = print;
        UE_LOGW("ground_hose: '%ls' cannot cross (%zu points, %zu bytes; at most %zu points and %zu bytes) -- not sent",
                key.c_str(), rec.vectors.empty() ? size_t{0} : rec.vectors[0].size(), blob.size(), kMaxPoints,
                coop::blob_chunks::MaxBlobBytes());
    }
    return false;
}

void* HoseByKey(const std::wstring& key) {
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses)
        if (H::KeyOf(h) == key) return h;
    return nullptr;
}

void* Body(int slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

float DistSq(const ue_wrap::FVector& a, const std::array<float, 3>& b) {
    const float dx = a.X - b[0], dy = a.Y - b[1], dz = a.Z - b[2];
    return dx * dx + dy * dy + dz * dz;
}

// The faucet and the sprinkler a record names, in this world.
void Ends(const SaveRecord& r, void*& faucet, void*& sprinkler) {
    std::wstring f, s;
    H::RecordKeys(r, f, s);
    faucet = ValidKey(f) ? H::FindFaucet(f) : nullptr;
    sprinkler = ValidKey(s) ? coop::prop_key_index::Find(s) : nullptr;
}

// ---- the game's announcements --------------------------------------------------------------------------------------

bool Active() {
    coop::net::Session* s = Live();
    return s && (s->role() == coop::net::Role::Host || s->role() == coop::net::Role::Client);
}

// A hose a player changed, to be read at the next drain.
void Note(void* hose, bool force) {
    if (!hose || !Active()) return;
    for (Dirty& d : g_dirty) {
        if (d.ref.Raw() == hose) {
            d.force = d.force || force;
            return;
        }
    }
    Dirty d;
    d.ref.Set(hose);
    d.force = force;
    g_dirty.push_back(std::move(d));
}

// processKeys is the load's tie of a saved hose to its faucet, and it finishes the hose: no player did that.
bool IsLoad(const sg::Call& c) {
    return c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"processKeys");
}

void OnFinishPost(const sg::Call& c) {
    if (g_applying > 0 || IsLoad(c)) return;
    Note(c.object, false);
}

void OnDetachPost(const sg::Call& c) {
    if (g_applying > 0) return;
    Note(c.object, false);
}

// gen from the hose's own finish and its construction is covered; from another actor's script it is the faucet's pickup.
void OnGenPost(const sg::Call& c) {
    if (g_applying > 0 || !c.callerObject || c.callerObject == c.object) return;
    Note(c.object, false);
}

// The engine's end of play of any actor. A destroy is a hose taken up or cut away; a level's end is not.
void OnEndPlay(void* actor, ue_wrap::actor_end_play::Reason reason) {
    if (reason != ue_wrap::actor_end_play::Reason::Destroyed || g_tracked.empty()) return;
    auto it = g_tracked.find(actor);
    if (it == g_tracked.end()) return;
    Death d;
    d.hose = actor;
    d.key = std::move(it->second);
    g_deaths.push_back(std::move(d));
    g_tracked.erase(it);
}

void Track(void* hose, const std::wstring& key) { g_tracked[hose] = key; }

void SettleWatch() {
    if (!g_installed || g_watchSettled) return;
    sg::ResolvePendingNames();
    const bool taken = g_watchTaken;
    if (taken && !(sg::NameWatchSettled(kRowFinish, kTagFinish) && sg::NameWatchSettled(kRowDetach, kTagDetach) &&
                   sg::NameWatchSettled(kRowGen, kTagGen)))
        return;
    g_watchSettled = true;
    if (taken && sg::NameWatchLive(kRowFinish, kTagFinish) && sg::NameWatchLive(kRowDetach, kTagDetach) &&
        sg::NameWatchLive(kRowGen, kTagGen))
        UE_LOGI("ground_hose: the watches on the hose's finish, detachSprinkler and gen are live");
    else
        UE_LOGE("ground_hose: a watch on the hose is dead or refused -- a hose a player lays or cuts reaches no one");
}

// ---- HOST ----------------------------------------------------------------------------------------------------------

enum class Sent : uint8_t { Ok, Failed, Withheld };

// The one site of the host's state send. The garden hose drill's red arm no_state (never set) sends none, so a client
// never lays the host's hose.
Sent SendState(coop::net::Session& s, const std::vector<uint8_t>& blob) {
    static const bool redNoState = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_state";
    if (redNoState) return Sent::Withheld;
    return coop::blob_chunks::SendBlob(&s, coop::net::ReliableKind::GroundHoseState, ++g_blobSeq, blob) ? Sent::Ok
                                                                                                         : Sent::Failed;
}

void HostRoute(coop::net::Session& s, const Intent& in) {
    void* body = Body(in.slot);
    ue_wrap::FVector by{};
    if (!s.IsSlotWorldReady(in.slot) || !body || !E::TryGetActorLocation(body, by)) return;
    const auto& pts = in.rec.vectors[0];
    if (DistSq(by, pts.back()) > kRouteReachCm * kRouteReachCm) {
        ++g_refused;
        UE_LOGW("ground_hose: slot %d's hose '%ls' ends out of its reach -- refused", in.slot, in.key.c_str());
        return;
    }
    void* faucet = nullptr;
    void* sprinkler = nullptr;
    Ends(in.rec, faucet, sprinkler);
    if (!faucet) {
        ++g_refused;
        UE_LOGW("ground_hose: slot %d's hose '%ls' names no faucet of this world -- refused", in.slot, in.key.c_str());
        return;
    }
    if (H::FindFaucet(in.key)) return;   // a key that is a faucet's is no hose's
    void* hose = HoseByKey(in.key);
    if (hose && H::IsLaying(hose)) return;   // the host's own player is laying it again: that edit stands
    const bool made = !hose;
    if (made) {
        if (g_clientLaid >= kMaxClientHoses) {
            ++g_refused;
            UE_LOGW("ground_hose: %zu hoses laid for clients -- slot %d's refused", g_clientLaid, in.slot);
            return;
        }
        if (!H::LoadHoseClass()) return;
        hose = H::Spawn({pts.front()[0], pts.front()[1], pts.front()[2]});
        if (!hose) return;
    }
    {
        // A client's record loads no class here; the host's record on a client cannot wait for one.
        Applying applying;
        if (!H::Apply(hose, in.rec, faucet, sprinkler, ue_wrap::save_record::ClassLoad::LookupOnly)) {
            if (made) E::DestroyActor(hose);
            UE_LOGW("ground_hose: slot %d's hose '%ls' would not load", in.slot, in.key.c_str());
            return;
        }
    }
    if (made) ++g_clientLaid;
    ++g_routes;
    Track(hose, in.key);
    Note(hose, true);   // the client waits for the host's state of its route
    UE_LOGI("ground_hose: slot %d %s '%ls' (%zu points, sprinkler %s) on the host", in.slot, made ? "laid" : "re-laid",
            in.key.c_str(), pts.size(), sprinkler ? "tied" : "none");
}

void HostTake(coop::net::Session& s, const Intent& in) {
    void* body = Body(in.slot);
    void* hose = HoseByKey(in.key);
    ue_wrap::FVector by{};
    SaveRecord rec;
    if (!s.IsSlotWorldReady(in.slot) || !body || !hose || H::IsLaying(hose) || !E::TryGetActorLocation(body, by) ||
        !H::Capture(hose, rec) || rec.vectors.empty())
        return;
    float best = -1.f;
    for (const auto& p : rec.vectors[0]) {
        const float d = DistSq(by, p);
        if (best < 0.f || d < best) best = d;
    }
    if (best < 0.f || best > kTakeReachCm * kTakeReachCm) {
        ++g_refused;
        UE_LOGW("ground_hose: slot %d took up '%ls' out of reach -- refused", in.slot, in.key.c_str());
        return;
    }
    E::DestroyActor(hose);
    UE_LOGI("ground_hose: slot %d took up '%ls'", in.slot, in.key.c_str());
}

// One hose to the clients. Retry: the lane refused the send, try again at its due time.
enum class Verdict : uint8_t { Done, Retry };

Verdict HostSend(coop::net::Session& s, void* hose, bool force) {
    if (H::IsLaying(hose)) return Verdict::Done;   // the finish will name it
    SaveRecord rec;
    if (!H::Capture(hose, rec)) return Verdict::Done;   // getData keys a hose that had no key yet
    const std::wstring key = H::KeyOf(hose);
    if (!ValidKey(key) || rec.key != key) return Verdict::Done;
    const std::vector<uint8_t> blob = Blob(kOpState, key, &rec);
    const uint64_t print = Print(rec);
    if (!Sendable(rec, blob, key, print)) return Verdict::Done;
    auto row = g_rows.find(key);
    if (!force && row != g_rows.end() && row->second.print == print && row->second.ref.Is(hose)) return Verdict::Done;
    switch (SendState(s, blob)) {
        case Sent::Failed: return Verdict::Retry;
        case Sent::Withheld: return Verdict::Done;
        case Sent::Ok: break;
    }
    if (row == g_rows.end()) {
        UE_LOGI("ground_hose: '%ls' laid (%zu points)", key.c_str(), rec.vectors[0].size());
        row = g_rows.emplace(key, Row{}).first;
    }
    row->second.ref.Set(hose);
    row->second.print = print;
    Track(hose, key);
    ++g_sent;
    return Verdict::Done;
}

void HostTick(coop::net::Session& s, Clock::time_point now) {
    if (!g_intents.empty()) {
        std::vector<Intent> intents;
        intents.swap(g_intents);
        for (const Intent& in : intents) {
            if (in.op == kOpState) HostRoute(s, in);
            else HostTake(s, in);
        }
    }
    // The ends before the records: a key that went and came again is told gone, then laid.
    if (!g_deaths.empty()) {
        std::vector<Death> deaths;
        deaths.swap(g_deaths);
        for (Death& d : deaths) {
            if (now < d.due) {
                g_deaths.push_back(std::move(d));
                continue;
            }
            auto row = g_rows.find(d.key);
            if (row == g_rows.end() || row->second.ref.Raw() != d.hose) continue;   // never told, or another hose has the key now
            switch (SendState(s, Blob(kOpGone, d.key, nullptr))) {
                case Sent::Failed:
                    d.due = now + kRetryEvery;
                    g_deaths.push_back(std::move(d));
                    continue;
                case Sent::Withheld:
                case Sent::Ok: break;
            }
            UE_LOGI("ground_hose: '%ls' went", d.key.c_str());
            g_rows.erase(row);
        }
    }
    if (!g_dirty.empty()) {
        std::vector<Dirty> dirty;
        dirty.swap(g_dirty);
        for (Dirty& d : dirty) {
            void* hose = d.ref.Get();
            if (!hose) continue;
            if (now < d.due || HostSend(s, hose, d.force) == Verdict::Retry) {
                if (now >= d.due) d.due = now + kRetryEvery;
                g_dirty.push_back(std::move(d));
            }
        }
    }
}

// ---- CLIENT --------------------------------------------------------------------------------------------------------

// The one site of a client's intent send. The red arm no_intent (never set) sends none, so the host never lays or takes
// up what this player did.
Sent SendIntent(coop::net::Session& s, const std::vector<uint8_t>& blob) {
    static const bool redNoIntent = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_intent";
    if (redNoIntent) return Sent::Withheld;
    return coop::blob_chunks::SendBlob(&s, coop::net::ReliableKind::GroundHoseIntent, ++g_blobSeq, blob) ? Sent::Ok
                                                                                                          : Sent::Failed;
}

// The host's hose on this copy. False to try again on a later poll.
bool Lay(const std::wstring& key, const SaveRecord& rec, bool lastTry, Clock::time_point now) {
    void* hose = HoseByKey(key);
    if (hose && H::IsLaying(hose)) return true;   // this player is laying it: its route answers
    auto known = g_known.find(key);
    if (known != g_known.end() && known->second.awaiting) {
        // A state sent before the host had this player's last route would undo it here: the answer is still to come.
        if (Print(rec) != known->second.awaiting && now - known->second.sentAt < kEchoLife) return true;
        known->second.awaiting = 0;
    }
    void* faucet = nullptr;
    void* sprinkler = nullptr;
    Ends(rec, faucet, sprinkler);
    std::wstring f, sp;
    H::RecordKeys(rec, f, sp);
    if (!lastTry && ((ValidKey(f) && !faucet) || (ValidKey(sp) && !sprinkler))) return false;
    const bool made = !hose;
    if (made) {
        const auto& p = rec.vectors[0].front();
        hose = H::Spawn({p[0], p[1], p[2]});
        if (!hose) return false;
    }
    {
        Applying applying;
        if (!H::Apply(hose, rec, faucet, sprinkler, ue_wrap::save_record::ClassLoad::Immediate)) {
            if (made) E::DestroyActor(hose);
            return false;
        }
    }
    SaveRecord here;
    Known& k = g_known[key];
    k.ref.Set(hose);
    k.print = H::Capture(hose, here) ? Print(here) : Print(rec);
    Track(hose, key);
    ++g_applied;
    UE_LOGI("ground_hose: the host's '%ls' laid here (%zu points, faucet %s, sprinkler %s)", key.c_str(),
            rec.vectors[0].size(), faucet ? "tied" : "none", sprinkler ? "tied" : "none");
    return true;
}

// This player's hose to the host: its route, when it differs from what the host last said of it.
Verdict ClientSend(coop::net::Session& s, void* hose, Clock::time_point now) {
    if (H::IsLaying(hose)) return Verdict::Done;
    SaveRecord rec;
    if (!H::Capture(hose, rec)) return Verdict::Done;
    const std::wstring key = H::KeyOf(hose);
    if (!ValidKey(key) || rec.key != key) return Verdict::Done;
    const std::vector<uint8_t> blob = Blob(kOpState, key, &rec);
    const uint64_t print = Print(rec);
    if (!Sendable(rec, blob, key, print)) return Verdict::Done;
    auto known = g_known.find(key);
    if (known != g_known.end() && known->second.print == print && known->second.ref.Is(hose)) return Verdict::Done;
    switch (SendIntent(s, blob)) {
        case Sent::Failed: return Verdict::Retry;
        case Sent::Withheld: return Verdict::Done;
        case Sent::Ok: break;
    }
    // Known only now that the host has been told: a send that failed leaves nothing a take-up would answer.
    Known& k = g_known[key];
    k.ref.Set(hose);
    k.print = print;
    k.awaiting = print;
    k.sentAt = now;
    Track(hose, key);
    UE_LOGI("ground_hose: this player laid or changed '%ls' (%zu points) -- the host lays it", key.c_str(),
            rec.vectors[0].size());
    return Verdict::Done;
}

void ClientTick(coop::net::Session& s, Clock::time_point now) {
    // Before this world is announced a hose's events are the load's: nothing of this player's yet.
    if (!coop::net_pump::HasAnnouncedWorldReady()) {
        g_dirty.clear();
        g_deaths.clear();
        return;
    }
    // A hose this player took up: told the host, unless the death is the lane's own apply of the host's Gone (which forgets
    // the hose first, so the sink never names it).
    if (!g_deaths.empty()) {
        std::vector<Death> deaths;
        deaths.swap(g_deaths);
        for (Death& d : deaths) {
            if (now < d.due) {
                g_deaths.push_back(std::move(d));
                continue;
            }
            auto known = g_known.find(d.key);
            if (known == g_known.end() || known->second.ref.Raw() != d.hose) continue;   // not told, or another hose has the key
            if (SendIntent(s, Blob(kOpGone, d.key, nullptr)) == Sent::Failed) {
                d.due = now + kRetryEvery;
                g_deaths.push_back(std::move(d));
                continue;
            }
            UE_LOGI("ground_hose: this player took up '%ls' -- the host takes it up", d.key.c_str());
            g_known.erase(known);
        }
    }
    if (!g_dirty.empty()) {
        std::vector<Dirty> dirty;
        dirty.swap(g_dirty);
        for (Dirty& d : dirty) {
            void* hose = d.ref.Get();
            if (!hose) continue;
            if (now < d.due || ClientSend(s, hose, now) == Verdict::Retry) {
                if (now >= d.due) d.due = now + kRetryEvery;
                g_dirty.push_back(std::move(d));
            }
        }
    }
    // The host's states last: a local edit since is sent first, so an older state cannot undo it. A state is tried when it
    // arrives, and, while its ends are not here, on the poll: nothing announces the birth of an end.
    if (g_inbox.empty()) return;
    if (!g_inboxFresh && !g_poll.Due(now)) return;
    g_inboxFresh = false;
    for (auto it = g_inbox.begin(); it != g_inbox.end();) {
        if (it->second.op == kOpGone) {
            if (void* hose = HoseByKey(it->first)) {
                if (!H::IsLaying(hose)) {
                    g_tracked.erase(hose);   // its end of play is the host's word, not this player's take-up
                    E::DestroyActor(hose);
                }
            }
            g_known.erase(it->first);
            UE_LOGI("ground_hose: the host's '%ls' went here", it->first.c_str());
            it = g_inbox.erase(it);
            continue;
        }
        // The class loads here when a state needs it: no coil of this player's has to have loaded it.
        if (!H::LoadHoseClass()) {
            ++it;
            continue;
        }
        const bool last = now - it->second.at > kStateLife;
        it = Lay(it->first, it->second.rec, last, now) || last ? g_inbox.erase(it) : std::next(it);
    }
}

void Reset() {
    g_rows.clear();
    g_intents.clear();
    g_known.clear();
    g_inbox.clear();
    g_dirty.clear();
    g_deaths.clear();
    g_tracked.clear();
    g_unsendable.clear();
    g_inboxFresh = false;
    g_clientLaid = 0;
}

void OnWorldChange() noexcept { Reset(); }

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;
    g_installed = true;
    g_watchTaken = sg::WatchName(kRowFinish, kTagFinish, nullptr, &OnFinishPost);
    g_watchTaken = sg::WatchName(kRowDetach, kTagDetach, nullptr, &OnDetachPost) && g_watchTaken;
    g_watchTaken = sg::WatchName(kRowGen, kTagGen, nullptr, &OnGenPost) && g_watchTaken;
    if (!g_watchTaken) UE_LOGE("ground_hose: the script gate refused a watch on the hose -- a hose a player lays reaches no one");
    if (!ue_wrap::actor_end_play::AddSink(&OnEndPlay))
        UE_LOGE("ground_hose: the end-of-play sink table is full -- a hose taken up reaches no one");
    if (!ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange, "ground_hose_sync"))
        UE_LOGE("ground_hose: the world-change list is full -- a hose of the last world is held in the next");
}

// The drill waits on it before it finishes a hose it laid by hand; a hose's finish is an event now, and what is read is
// the hose's own tick.
bool WatchesLaying(void* hose) { return hose && H::IsLaying(hose); }

void Tick() {
    SettleWatch();
    coop::net::Session* s = Live();
    if (!s) return;
    const Clock::time_point now = Clock::now();
    if (now - g_lastSweep >= kSweepEvery) {
        g_lastSweep = now;
        if (!g_asmState.Idle()) g_asmState.Sweep(now, kAssemblyTtl);
        if (!g_asmIntent.Idle()) g_asmIntent.Sweep(now, kAssemblyTtl);
    }
    if (s->role() == coop::net::Role::Host) HostTick(*s, now);
    else if (s->role() == coop::net::Role::Client) ClientTick(*s, now);
}

void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    coop::net::Session* s = Live();
    if (!s || s->role() != coop::net::Role::Client || senderSlot != 0) return;
    std::vector<uint8_t> blob;
    if (!g_asmState.OnChunk(p, 0, blob)) return;
    uint8_t op = 0;
    std::wstring key;
    SaveRecord rec;
    if (!Parse(blob, op, key, rec)) {
        UE_LOGW("ground_hose: a malformed hose state from the host -- dropped");
        return;
    }
    Pending& pd = g_inbox[key];
    pd.op = op;
    pd.rec = std::move(rec);
    pd.at = Clock::now();
    g_inboxFresh = true;
}

void OnIntentChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    coop::net::Session* s = Live();
    if (!s || s->role() != coop::net::Role::Host || senderSlot <= 0 || senderSlot >= static_cast<int>(coop::net::kMaxPeers))
        return;
    std::vector<uint8_t> blob;
    if (!g_asmIntent.OnChunk(p, static_cast<uint8_t>(senderSlot), blob)) return;
    Intent in;
    if (!Parse(blob, in.op, in.key, in.rec)) {
        UE_LOGW("ground_hose: a malformed hose from slot %d -- dropped", senderSlot);
        return;
    }
    if (g_intents.size() >= 32) return;
    in.slot = senderSlot;
    g_intents.push_back(std::move(in));
}

void QueueConnectBroadcastForSlot(int /*slot*/) {
    coop::net::Session* s = Live();
    if (!s || s->role() != coop::net::Role::Host) return;
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses) Note(h, true);
}

void OnPeerLeftSlot(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    g_asmIntent.ClearSlot(static_cast<uint8_t>(slot));
}

void OnDisconnect() {
    if (g_sent || g_applied || g_routes || g_refused)
        UE_LOGI("ground_hose: session end -- states sent=%u laid here=%u client hoses=%u refused=%u", g_sent, g_applied,
                g_routes, g_refused);
    g_sent = g_applied = g_routes = g_refused = 0;
    Reset();
    g_asmState.Clear();
    g_asmIntent.Clear();
    g_session.store(nullptr);
}

}  // namespace coop::ground_hose_sync
