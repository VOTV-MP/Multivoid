// coop/props/photo_sync.cpp -- see coop/props/photo_sync.h.
//
// 0.9.0n. prop_digcam_C: playerHandUse_LMB (and actionOptionIndex action 4, its own arrow's view) calls the gamemode's
// `photo(location, rotation, flash)`, which calls makePhoto and two frames on appends the capture (a JPEG, quality 85)
// to saveSlot.photos (measured: the gallery's length at makePhoto's entry is the capture's index); makePhoto: with
// `canPrint`, a 0.2 s delay, checkPaper (a paper taken from the pocket, true)
// and then photos_phys[last] = photos[last], a prop_photo_C spawned at the player with index and originalIndex = last,
// its loadImage, and putObjectInventory2; without a paper the hint "No paper found!". prop_photo_C: loadImage reads
// photos_phys[index] into its material; loadData reads `index` from the record's ints and calls loadImage. The judge is
// the project's own (a per-sender IntentQueue), as coop/props/prop_switch_sync; the grant before the asker's paper is
// taken is the two-phase shape of a client's item that must survive a refusal.

#include "coop/props/photo_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's reds
#include "coop/net/blob_chunks.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/hand_verb_deny.h"
#include "ue_wrap/actors/photo_store.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace coop::photo_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace BC = coop::blob_chunks;
namespace CR = ue_wrap::class_resolve;
namespace PS = ue_wrap::photo_store;
namespace HI = coop::hand_item;

UE_FACT_FN(kRowMake, "photo_sync", L"prop_digcam_C", L"makePhoto", Declared);
UE_FACT_FN(kRowPaper, "photo_sync", L"prop_digcam_C", L"checkPaper", Declared);
UE_FACT_FN(kRowLoad, "photo_sync", L"prop_photo_C", L"loadImage", Declared);
constexpr int kTagMake = 0x50484F01, kTagPaper = 0x50484F02, kTagLoad = 0x50484F03;  // 'PHO'

constexpr const wchar_t* kCamClass = L"prop_digcam_C", *kPrintCamClass = L"prop_digcam_print_C";  // the store's two
constexpr const wchar_t* kPhotoClass = L"prop_photo_C";
constexpr uint8_t kOpPrint = 1, kOpImage = 2;
constexpr uint8_t kNoGrant = 0xFF;
constexpr size_t kHead = 16;                 // [op][grant][part][parts][u32 id][u32 camera][u32 total]
constexpr size_t kPart = 50000;              // a part's picture bytes: one blob, under the blob ceiling undeflated
constexpr size_t kMaxTotal = 32 * kPart;     // a picture past 1.6 MB is no camera's
constexpr int32_t kMaxIndex = 1 << 20;       // a picture index past this is no save's
constexpr uint64_t kQuietMs = 600;           // HOST: its own makePhoto's 0.2 s and its capture's frames, and margin
constexpr uint64_t kGrantMs = 30000;         // HOST: a granted capture not here by then is no longer filed
constexpr uint64_t kCaptureMs = 2000;        // CLIENT: a granted print's capture not in the gallery by then is lost
// A print is a click and a 0.2 s delay: one a second, two at once, from an honest sender; past it an ask waits.
constexpr N::IntentBudget kBudget{2.0f, 1.0f};
constexpr size_t kMaxPending = 4;
constexpr size_t kMaxAsked = 4;              // CLIENT: asks not yet answered
constexpr uint64_t kRefusalSayMs = 10000;
constexpr std::chrono::seconds kTtl{30};
constexpr int kCap = 256;
static_assert(kHead + kPart <= BC::MaxBlobBytes(), "a picture's part must fit one blob");

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;  // CLIENT: the camera whose makePhoto runs as the game's own
void* g_noPaper = nullptr;   // CLIENT: the camera whose next checkPaper answers no paper (the hint's run)
uint32_t g_blobSeq = 1;
uint32_t g_askSeq = 0;
BC::Assembler g_asm;
std::chrono::steady_clock::time_point g_nextSweep{};
void* g_found[kCap];
dev::Counts g_counts;

// The drill's reds (developer knobs, off): the client's makePhoto runs as the game's, unasked; the two-phase grant is off
// (the client takes its paper before it asks, and the host files a capture it never granted); the host sends a joiner no
// picture.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::photo_ask_off);
    return s;
}
bool GrantOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::photo_grant_off);
    return s;
}
bool JoinOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::photo_join_off);
    return s;
}

// CLIENT: an ask not answered yet: its camera, the capture it prints, and whether the red took the paper already.
struct Asked {
    ue_wrap::CachedObjRef cam;
    int32_t capture = -1;
    bool paperTaken = false;
};
std::map<uint32_t, Asked> g_asked;

// CLIENT: a granted print whose capture the gallery does not hold yet (the grant came back inside the capture's two
// frames). Its paper is taken only once the capture is there: a click inside the game's 0.5 s photo reload makes none.
struct Due {
    uint32_t seq = 0;
    Asked ask;
    uint64_t until = 0;
};
std::vector<Due> g_due;

// A picture's parts, keyed by sender, op and id.
struct Parts {
    uint8_t grant = kNoGrant, parts = 0, got = 0;
    uint32_t cam = 0, total = 0;
    std::vector<bool> have;
    std::vector<uint8_t> bytes;
    std::chrono::steady_clock::time_point started{};
};
std::map<std::tuple<uint8_t, uint8_t, uint32_t>, Parts> g_parts;

std::set<int32_t> g_published;  // HOST: the indices whose picture went to every client this session

// HOST: its own capture appends to the gallery at once and its makePhoto prints the gallery's last entry 0.2 s on, so a
// client's print filed between the two would be printed as the host's. A client's print waits out that span.
struct Held {
    int slot = 0;
    std::vector<uint8_t> pic;
};
std::vector<Held> g_held;
uint64_t g_quietUntil = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsA(void* obj, const wchar_t* cls) { return obj && R::IsLive(obj) && R::NameEquals(R::NameOf(R::ClassOf(obj)), cls); }
bool IsCam(void* obj) { return IsA(obj, kCamClass) || IsA(obj, kPrintCamClass); }

R::InstanceOffset s_index(L"index"), s_original(L"originalIndex");
int32_t* IntAt(void* obj, R::InstanceOffset& o) {
    const int32_t off = obj ? o.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(obj) + off) : nullptr;
}

bool CanPrint(void* cam) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!cam || !R::FindBoolProperty(R::ClassOf(cam), L"canPrint", off, mask) || off < 0) return false;
    return (*(static_cast<uint8_t*>(cam) + off) & mask) != 0;
}

bool CallNoArgs(void* obj, const wchar_t* fn) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    return f && R::CallFunction(obj, f, nullptr);
}

// The camera's own checkPaper: true takes a paper from the pocket.
bool TakePaper(void* cam) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(cam), L"checkPaper"));
    return f.valid() && ue_wrap::Call(cam, f) && f.Get<bool>(L"return");
}

// The game's own makePhoto run for its "No paper found!" hint: its checkPaper answers no paper (OnPaperPre).
void NoPaperHint(void* cam) {
    ++g_counts.noPaper;
    g_noPaper = cam;
    g_applying = cam;
    CallNoArgs(cam, L"makePhoto");
    g_applying = nullptr;
}

void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }
uint32_t Get32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

// A picture in parts: to every peer, or to one slot (`slot` >= 0).
bool SendPicture(uint8_t op, uint8_t grant, uint32_t id, const std::vector<uint8_t>& pic, int slot = -1) {
    if (!g_session || !g_session->connected() || pic.empty() || pic.size() > kMaxTotal) return false;
    const size_t parts = (pic.size() + kPart - 1) / kPart;
    bool ok = true;
    for (size_t i = 0; i < parts; ++i) {
        const size_t from = i * kPart, n = pic.size() - from < kPart ? pic.size() - from : kPart;
        std::vector<uint8_t> blob(kHead + n);
        blob[0] = op;
        blob[1] = grant;
        blob[2] = static_cast<uint8_t>(i);
        blob[3] = static_cast<uint8_t>(parts);
        Put32(blob, 4, id);
        Put32(blob, 8, 0);
        Put32(blob, 12, static_cast<uint32_t>(pic.size()));
        std::memcpy(blob.data() + kHead, pic.data() + from, n);
        ok = (slot >= 0 ? BC::SendBlobToSlot(g_session, slot, N::ReliableKind::PhotoImage, g_blobSeq++, blob)
                        : BC::SendBlob(g_session, N::ReliableKind::PhotoImage, g_blobSeq++, blob)) && ok;
    }
    return ok;
}

// Every photo copy here of `index` shows its picture again. The walk runs once per picture received, never on a timer.
int Reload(int32_t index) {
    const int n = ue_wrap::world_instances::Find(kPhotoClass, g_found, kCap);
    int reloaded = 0;
    for (int i = 0; i < n; ++i) {
        const int32_t* const idx = IntAt(g_found[i], s_index);
        if (IsA(g_found[i], kPhotoClass) && idx && *idx == index && CallNoArgs(g_found[i], L"loadImage")) ++reloaded;
    }
    return reloaded;
}

// HOST: the picture of `index` to every client, once a session.
void Publish(int32_t index, uint8_t grant) {
    std::vector<uint8_t> pic;
    if (!IsHost() || !g_session->connected() || index < 0 || !PS::Read(true, index, pic)) return;
    if (grant == kNoGrant && !g_published.insert(index).second) return;
    g_published.insert(index);
    const bool ok = SendPicture(kOpImage, grant, static_cast<uint32_t>(index), pic);
    if (ok) {
        ++g_counts.published;
        g_counts.lastPublished = index;
    }
    UE_LOGI("photo_sync: HOST photo %d's picture (%zu bytes) sent to every client%s (ok=%d)", index, pic.size(),
            grant == kNoGrant ? "" : ", a client's print", ok ? 1 : 0);
}

// ---- the gate ----------------------------------------------------------------------------------------------------------

// CLIENT: the print is the host's to grant. Its capture will be the gallery's next entry: `photo` appends it two frames on.
sg::Verdict OnMakePre(const sg::Call& c) {
    if (IsHost()) g_quietUntil = N::NowMs() + kQuietMs;  // its own print takes the gallery's last entry: hold a client's
    if (!IsClient() || !c.object || c.object == g_applying || !CanPrint(c.object)) return sg::Verdict::Run;
    if (AskOff()) {
        ++g_counts.ranLocal;
        UE_LOGI("photo_sync: CLIENT photo_ask_off -- the print runs on this machine alone");
        return sg::Verdict::Run;
    }
    Asked a;
    a.capture = PS::Count(false);
    if (GrantOff()) {  // the red: the paper is taken before the host has said anything
        if (!TakePaper(c.object)) {
            NoPaperHint(c.object);
            return sg::Verdict::Cancel;
        }
        a.paperTaken = true;
    }
    N::PhotoAskPayload p{};
    p.seq = ++g_askSeq;
    if (p.seq == 0) p.seq = g_askSeq = 1;
    const bool ok = g_session->SendReliable(N::ReliableKind::PhotoAsk, &p, sizeof(p));
    if (ok) {
        ++g_counts.asked;
        if (g_asked.size() >= kMaxAsked) g_asked.erase(g_asked.begin());  // the oldest is long past its answer
        a.cam.Set(c.object);
        g_asked[p.seq] = a;
    }
    UE_LOGI("photo_sync: CLIENT printed capture %d -- ask %u to the host (ok=%d)", a.capture, p.seq, ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// CLIENT: the game's makePhoto run for its hint finds no paper.
sg::Verdict OnPaperPre(const sg::Call& c) {
    if (!IsClient() || !c.object || c.object != g_noPaper || !c.function || !c.locals) return sg::Verdict::Run;
    g_noPaper = nullptr;
    static R::ParamOffset s_ret(L"return");
    const int32_t off = s_ret.Of(c.function);
    if (off >= 0) c.locals[off] = 0;
    return sg::Verdict::Cancel;
}

// HOST: every picture its copies show goes to the clients.
void OnLoadPost(const sg::Call& c) {
    if (!IsHost() || !c.object || !g_session->connected()) return;
    if (const int32_t* const idx = IntAt(c.object, s_index)) Publish(*idx, kNoGrant);
}

// ---- the client's picture ------------------------------------------------------------------------------------------

// CLIENT: the host's picture is this machine's for its index; the printer pockets its photo.
void TakeImage(uint8_t grant, int32_t index, const std::vector<uint8_t>& pic) {
    if (!PS::WritePhys(index, pic)) {
        UE_LOGW("photo_sync: CLIENT photo %d's picture (%zu bytes) was not written here", index, pic.size());
        return;
    }
    const int reloaded = Reload(index);
    UE_LOGI("photo_sync: CLIENT photo %d's picture (%zu bytes) is the host's here; %d copies show it", index, pic.size(),
            reloaded);
    if (grant != coop::players::Registry::Get().LocalPeerId()) return;
    void* const me = coop::players::Registry::Get().Local();
    const CR::Resolved rc = CR::ResolveClass(kPhotoClass, CR::AnyFamily(), CR::Load::Immediate);
    ue_wrap::FVector at{};
    if (!me || !rc.cls || !E::TryGetActorLocation(me, at)) return;
    void* const a = E::BeginDeferredSpawn(rc.cls, at, {});
    if (int32_t* const i = IntAt(a, s_index)) *i = index;
    if (int32_t* const o = IntAt(a, s_original)) *o = index;
    void* const photo = a && E::FinishDeferredSpawn(a, at, {}) ? a : nullptr;
    if (photo) CallNoArgs(photo, L"loadImage");
    void* const fn = photo ? R::FindDispatchFunctionCached(R::ClassOf(me), L"putObjectInventory2") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const bool stored = fn && f.valid() && f.Set<void*>(L"inputPin", photo) && f.Set<bool>(L"noNotify", false) &&
                        ue_wrap::Call(me, f);
    if (stored) {
        ++g_counts.pocketed;
        g_counts.lastPocketIndex = index;
    }
    UE_LOGI("photo_sync: CLIENT this player's print is photo %d, pocketed (spawned %d stored %d)", index, photo ? 1 : 0,
            stored ? 1 : 0);
}

// ---- the host's judge ---------------------------------------------------------------------------------------------

// The numbers are dev::Counts::lastWhy's.
enum class Why : uint8_t { Dead = 0, QueueFull = 1, NotHeld = 2 };

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:      return "the sender is dead";
    case Why::QueueFull: return "the sender's queue is full";
    case Why::NotHeld:   return "the sender's hand holds no printer camera";
    }
    return "?";
}

// One sender: its queued asks with their bucket, the filing it holds (one at a time) and its refusal latch.
struct Slot {
    N::IntentQueue<N::PhotoAskPayload> queue;
    uint32_t grantSeq = 0;      // the ask whose capture is to be filed; 0 for none
    uint64_t grantUntil = 0;
    uint64_t nextSayMs = 0, nextUnaskedSayMs = 0;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

void Answer(uint8_t slot, uint32_t seq, uint8_t result) {
    N::PhotoGrantPayload p{};
    p.seq = seq;
    p.result = result;
    g_session->SendReliableToSlot(slot, N::ReliableKind::PhotoGrant, &p, sizeof(p));
}

// A refusal: counted, said once per slot per kRefusalSayMs, answered, and the refusal cue for a hand the asker thought
// held a printer camera. The asker's copy changed nothing (its makePhoto was cancelled, its paper not taken).
void RefuseAsk(uint8_t slot, uint32_t seq, Why why) {
    ++g_counts.refused;
    g_counts.lastWhy = static_cast<uint8_t>(why);
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("photo_sync: HOST slot %u's print (ask %u) refused -- %s (#%u this session)", static_cast<unsigned>(slot),
                seq, WhyName(why), g_counts.refused);
    }
    Answer(slot, seq, N::kPhotoRefused);
    if (why == Why::NotHeld) coop::hand_verb_deny::Deny(*g_session, slot);
}

void Execute(uint8_t slot, const N::PhotoAskPayload& p) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) return RefuseAsk(slot, p.seq, Why::Dead);
    if (!HI::HeldClassIsA(slot, kPrintCamClass)) return RefuseAsk(slot, p.seq, Why::NotHeld);
    Slot& sl = g_slots[slot];
    sl.grantSeq = p.seq;
    sl.grantUntil = N::NowMs() + kGrantMs;
    ++g_counts.granted;
    Answer(slot, p.seq, N::kPhotoGranted);
    UE_LOGI("photo_sync: HOST slot %u's print (ask %u) granted -- its capture is to follow", static_cast<unsigned>(slot), p.seq);
}

// HOST: a granted print's capture, filed in the host's save and sent to every client.
void TakePrint(int slot, const std::vector<uint8_t>& pic) {
    if (N::NowMs() < g_quietUntil) {
        if (g_held.size() < 8) g_held.push_back(Held{slot, pic});
        UE_LOGI("photo_sync: HOST slot %d's print waits for the host's own print to take its picture", slot);
        return;
    }
    const int32_t index = PS::AppendGallery(pic);
    if (index < 0 || !PS::WritePhys(index, pic)) {
        UE_LOGW("photo_sync: HOST slot %d's print (%zu bytes) was not filed in the save", slot, pic.size());
        return;
    }
    ++g_counts.filed;
    g_counts.lastFiled = index;
    g_counts.lastFiledSlot = static_cast<uint8_t>(slot);
    UE_LOGI("photo_sync: HOST slot %d's print is photo %d (%zu bytes), filed in the save", slot, index, pic.size());
    Publish(index, static_cast<uint8_t>(slot));
}

// HOST: a whole capture from `slot`: filed when it answers the slot's grant, dropped otherwise.
void OnCapture(int slot, uint32_t seq, const std::vector<uint8_t>& pic) {
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    const bool granted = sl.grantSeq != 0 && sl.grantSeq == seq && now < sl.grantUntil;
    if (!granted && !GrantOff()) {
        ++g_counts.unasked;
        if (now >= sl.nextUnaskedSayMs) {
            sl.nextUnaskedSayMs = now + kRefusalSayMs;
            UE_LOGW("photo_sync: HOST slot %d sent a capture (id %u, %zu bytes) the host never granted -- dropped (#%u)", slot,
                    seq, pic.size(), g_counts.unasked);
        }
        return;
    }
    if (granted) sl.grantSeq = 0;
    TakePrint(slot, pic);
}

// CLIENT: a granted print whose capture is in the gallery: the paper taken (the camera's own checkPaper; none, the game's
// hint), then the capture to the host (op 1, the ask's number).
void SendCapture(uint32_t seq, const Asked& a) {
    void* const cam = a.cam.Get();
    if (!a.paperTaken && (!IsCam(cam) || !TakePaper(cam))) {
        if (IsCam(cam)) NoPaperHint(cam);
        else ++g_counts.noPaper;
        UE_LOGI("photo_sync: CLIENT ask %u granted, but no paper is in the pocket -- nothing printed", seq);
        return;
    }
    const int32_t capture = a.capture;
    std::vector<uint8_t> pic;
    if (!PS::Read(false, capture, pic)) {
        UE_LOGW("photo_sync: CLIENT ask %u granted, but the capture (%d) is unread -- nothing printed", seq, capture);
        return;
    }
    const bool ok = SendPicture(kOpPrint, kNoGrant, seq, pic);
    if (ok) {
        ++g_counts.sent;
        g_counts.lastSentIndex = capture;
    }
    UE_LOGI("photo_sync: CLIENT ask %u granted: the paper taken, capture %d (%zu bytes) sent (ok=%d)", seq, capture,
            pic.size(), ok ? 1 : 0);
}

// CLIENT: the captures due, sent once the gallery holds them. Nothing announces the gamemode's latent append, so this is
// read each tick only while a granted print waits for it, at most kCaptureMs.
void RunDue() {
    const uint64_t now = N::NowMs();
    for (size_t i = 0; i < g_due.size();) {
        const Due d = g_due[i];
        if (PS::Count(false) > d.ask.capture) SendCapture(d.seq, d.ask);
        else if (now < d.until) {
            ++i;
            continue;
        } else UE_LOGW("photo_sync: CLIENT ask %u's capture (%d) never reached the gallery (a click inside the game's photo "
                       "reload) -- nothing printed, the paper kept", d.seq, d.ask.capture);
        g_due.erase(g_due.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void SettleWatches() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    const struct { const ue_wrap::facts::Function* row; int tag; } rows[] = {
        {&kRowMake, kTagMake}, {&kRowPaper, kTagPaper}, {&kRowLoad, kTagLoad}};
    for (const auto& r : rows)
        if (!sg::NameWatchSettled(*r.row, r.tag)) return;
    g_settled = true;
    int live = 0;
    for (const auto& r : rows) live += sg::NameWatchLive(*r.row, r.tag) ? 1 : 0;
    if (live == 3) UE_LOGI("photo_sync: the watches on the camera and the photo are live");
    else UE_LOGE("photo_sync: %d of 3 watches on the camera and the photo are live -- a print is its machine's alone", live);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    const bool m = sg::WatchName(kRowMake, kTagMake, &OnMakePre, nullptr);
    const bool p = sg::WatchName(kRowPaper, kTagPaper, &OnPaperPre, nullptr);
    const bool l = sg::WatchName(kRowLoad, kTagLoad, nullptr, &OnLoadPost);
    if (!m || !p || !l) UE_LOGE("photo_sync: a watch was refused (makePhoto=%d checkPaper=%d loadImage=%d)", m, p, l);
}

void Tick() {
    SettleWatches();
    if (!g_due.empty()) RunDue();
    if (!IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::PhotoAskPayload& p) {
            Execute(slot, p);
            return N::Served::Done;
        });
    // A print held for the host's own: the host's makePhoto is latent (its 0.2 s Delay), and nothing announces the end of
    // its print, so the hold is a bound past it, read only while a print waits.
    if (!g_held.empty() && N::NowMs() >= g_quietUntil) {
        std::vector<Held> held;
        held.swap(g_held);
        for (const Held& h : held) TakePrint(h.slot, h.pic);
    }
}

void OnAsk(int senderSlot, const N::PhotoAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    N::PhotoAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending))
        RefuseAsk(static_cast<uint8_t>(senderSlot), p.seq, Why::QueueFull);
}

void OnGrant(const N::PhotoGrantPayload& p) {
    if (!IsClient()) return;
    ++g_counts.answered;
    const auto it = g_asked.find(p.seq);
    if (it == g_asked.end()) {
        UE_LOGW("photo_sync: CLIENT an answer to ask %u, which this machine holds no ask for -- ignored", p.seq);
        return;
    }
    const Asked a = it->second;
    g_asked.erase(it);
    if (p.result != N::kPhotoGranted) {
        ++g_counts.refusedHere;
        UE_LOGI("photo_sync: CLIENT ask %u refused by the host -- nothing printed%s", p.seq,
                a.paperTaken ? ", and the paper taken before the ask is gone (photo_grant_off)" : ", the paper kept");
        return;
    }
    if (PS::Count(false) > a.capture) {
        SendCapture(p.seq, a);
        return;
    }
    g_due.push_back(Due{p.seq, a, N::NowMs() + kCaptureMs});
}

void OnChunk(N::Session&, const N::BlobChunkPayload& chunk, int senderPeerSlot) {
    if (senderPeerSlot < 0 || senderPeerSlot >= static_cast<int>(N::kMaxPeers)) return;
    const auto now = std::chrono::steady_clock::now();
    if (now >= g_nextSweep) {  // the half-sent pictures past their time, swept as a part arrives
        g_nextSweep = now + std::chrono::seconds(1);
        if (!g_asm.Idle()) g_asm.Sweep(now, kTtl);
        for (auto it = g_parts.begin(); it != g_parts.end();)
            it = now - it->second.started > kTtl ? g_parts.erase(it) : std::next(it);
    }
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, static_cast<uint8_t>(senderPeerSlot), blob)) return;
    if (blob.size() <= kHead || blob.size() > kHead + kPart) {
        UE_LOGW("photo_sync: a picture's part of %zu bytes from slot %d -- dropping", blob.size(), senderPeerSlot);
        return;
    }
    const uint8_t op = blob[0], grant = blob[1], part = blob[2], parts = blob[3];
    const uint32_t id = Get32(blob, 4), cam = Get32(blob, 8), total = Get32(blob, 12);
    const bool right = (op == kOpPrint && IsHost() && senderPeerSlot > 0 && grant == kNoGrant && id != 0) ||
                       (op == kOpImage && IsClient() && senderPeerSlot == 0 && id < static_cast<uint32_t>(kMaxIndex) &&
                        (grant == kNoGrant || grant < N::kMaxPeers));
    if (!right || cam != 0 || parts == 0 || part >= parts || total == 0 || total > kMaxTotal ||
        parts != (total + kPart - 1) / kPart) {
        UE_LOGW("photo_sync: a picture's part (op %u, %u of %u, %u bytes) the wrong way or malformed from slot %d -- "
                "dropping", op, part, parts, total, senderPeerSlot);
        return;
    }
    const size_t from = static_cast<size_t>(part) * kPart;
    const size_t n = blob.size() - kHead;
    if (n != (total - from < kPart ? total - from : kPart)) return;
    Parts& p = g_parts[{static_cast<uint8_t>(senderPeerSlot), op, id}];
    if (p.parts == 0) {
        p.grant = grant;
        p.parts = parts;
        p.total = total;
        p.have.assign(parts, false);
        p.bytes.assign(total, 0);
        p.started = now;
    }
    if (p.parts != parts || p.total != total || p.have[part]) return;
    p.have[part] = true;
    std::memcpy(p.bytes.data() + from, blob.data() + kHead, n);
    if (++p.got < p.parts) return;
    const Parts whole = std::move(p);
    g_parts.erase({static_cast<uint8_t>(senderPeerSlot), op, id});
    if (op == kOpPrint) OnCapture(senderPeerSlot, id, whole.bytes);
    else TakeImage(whole.grant, static_cast<int32_t>(id), whole.bytes);
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    if (JoinOff()) {
        UE_LOGI("photo_sync: HOST photo_join_off -- no picture is sent to joining slot %d", slot);
        return;
    }
    const int32_t n = PS::Count(true);
    std::vector<uint8_t> pic;
    int sent = 0;
    size_t bytes = 0;
    for (int32_t i = 0; i < n; ++i)
        if (PS::Read(true, i, pic) && SendPicture(kOpImage, kNoGrant, static_cast<uint32_t>(i), pic, slot)) {
            ++sent;
            bytes += pic.size();
        }
    UE_LOGI("photo_sync: HOST sent %d printed pictures (%zu bytes) to joining slot %d", sent, bytes, slot);
}

void OnPeerGone(uint8_t slot) {
    g_asm.ClearSlot(slot);
    for (auto it = g_parts.begin(); it != g_parts.end();)
        it = std::get<0>(it->first) == slot ? g_parts.erase(it) : std::next(it);
    for (size_t i = 0; i < g_held.size();)
        if (g_held[i].slot == slot) g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
}

void OnDisconnect() {
    g_asm.Clear();
    g_parts.clear();
    g_asked.clear();
    g_due.clear();
    g_held.clear();
    g_quietUntil = 0;
    g_published.clear();
    g_applying = g_noPaper = nullptr;
    g_counts = dev::Counts{};
}

namespace dev {
Counts Read() { return g_counts; }
}  // namespace dev

}  // namespace coop::photo_sync
