// coop/object_content/kinds/custom_picture_host.cpp -- the host's side of its custom pictures (see
// coop/object_content/kinds/custom_picture.h): which pictures its pieces show, their normalised bytes and ids, the rows that
// announce them, and the cache a client's Want is answered from.
//
// Which: every (list, name) a custom piece names (the session-start sweep, the POST of each piece's paint function, a picker's
// pick at the queue's front), queued once; the host's own importAssets queues every announced one in use again. How: one readback
// a frame and one encode in flight: the game thread draws the list's texture over a render target of at most 1024 px (never up)
// and reads it; the bulk worker steps the size down, encodes the PNG and hashes it (coop/net/bulk/picture_encode.h). A finished
// picture is announced to every client as a PictureId row, and to a joiner at its world-ready (MTA: CResource.cpp:3354,
// CResourceStartPacket.cpp:81-114).
//
// A key is IN USE while a live piece names it; at none it RETIRES lazily: its row and bytes go COLD but stay, so a Want is
// answered and a re-paint announces the same id with no read (MTA keeps a file's checksum for the resource's life,
// CResourceStartPacket.cpp:106). Cold entries are dropped first, never bytes a slot's Want names. A key the cap refuses waits for
// room. A host-side "do not share my pictures" switch is F2's and is not built.

#include "custom_picture_detail.h"

#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/session.h"
#include "coop/object_content/content_detail.h"   // Sess, IsHost
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/script_gate.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::object_content::custom_picture::host {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace MGP = ue_wrap::main_gamemode_pictures;
namespace PP = ue_wrap::picture_pieces;
namespace SG = ue_wrap::script_gate;
namespace OI = ue_wrap::object_index;
namespace R = ue_wrap::reflection;
namespace D = coop::object_content::detail;
namespace B = coop::net::bulk;

constexpr int kTagBase = 0x43504800;     // 'CPH' and the piece's number
constexpr int kTagImport = 0x43504849;   // 'CPHI'
constexpr int32_t kMaxSide = B::kEncodeSides[0];
constexpr int kDrainPerTick = 4;
constexpr int kDropSaid = 8;             // a dropped picture is said this many times, then counted
constexpr size_t kBarredMax = 256;       // the keys remembered as unreadable

std::vector<std::pair<Id, BytesPtr>> g_cache;   // oldest first

// One picture to read: where the host's list holds it.
struct Job {
    names::List list = names::List::Posters;
    std::wstring name;
    R::FName fname{};
};
struct Announced {
    names::Row row;
    R::FName   fname{};
    bool       cold = false;   // no piece names it: kept for a Want and a re-paint, not sent to a joiner
};

std::deque<Job>               g_queue;   // waiting for the next readback
std::vector<std::wstring>     g_known;   // the keys queued, in flight or announced warm: a paint of one is not queued again
std::vector<Announced>        g_rows;    // the picture table, as announced, oldest first
std::vector<Job>              g_waiting; // keys the cap refused, oldest first: asked again as room comes
std::vector<std::wstring>     g_barred;  // keys dropped for a reason that cannot change: not read again until importAssets
struct Flight {
    bool     on = false;
    uint64_t tag = 0;
    Job      job;
} g_flight;
uint64_t g_nextTag = 1;
bool     g_swept = false;
bool     g_installed = false;
bool     g_settled = false;
int      g_dropped = 0;

wchar_t Lower(wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c; }

// A (list, name) as one string: the list's digit, then the name without regard to case (the game compares FNames so).
std::wstring KeyOf(names::List list, const std::wstring& name) {
    std::wstring key(1, static_cast<wchar_t>(L'0' + static_cast<int>(list)));
    for (const wchar_t c : name) key.push_back(Lower(c));
    return key;
}

bool ActiveHost() {
    coop::net::Session* const s = D::Sess();
    return s && s->running() && D::IsHost();
}

bool IsKnown(const std::wstring& key) { return std::find(g_known.begin(), g_known.end(), key) != g_known.end(); }

void Unlearn(const std::wstring& key) {
    const auto it = std::find(g_known.begin(), g_known.end(), key);
    if (it != g_known.end()) g_known.erase(it);
}

void DrainWaiting();
void SendRow(const names::Row& row, int slot);

bool IsBarred(const std::wstring& key) { return std::find(g_barred.begin(), g_barred.end(), key) != g_barred.end(); }

// A picture that could not be made: forgotten, so a later paint of it tries again. A reason that cannot change (`final`: the name
// rules refuse the name, no encode fits) is said once and remembered, so no paint reads it again until the next importAssets.
void Drop(const Job& job, const char* why, bool final = false) {
    const std::wstring key = KeyOf(job.list, job.name);
    Unlearn(key);
    if (final && g_barred.size() < kBarredMax) {
        g_barred.push_back(key);
        UE_LOGW("custom_picture: the host's picture '%ls' (list %u) is not announced and is not read again until its next importAssets -- %s",
                job.name.c_str(), static_cast<unsigned>(job.list), why);
    } else if (++g_dropped <= kDropSaid) {
        UE_LOGW("custom_picture: the host's picture '%ls' (list %u) was not announced -- %s", job.name.c_str(),
                static_cast<unsigned>(job.list), why);
    }
    DrainWaiting();
}

bool Queued(const std::wstring& key) {
    for (const Job& j : g_queue)
        if (KeyOf(j.list, j.name) == key) return true;
    return false;
}

// ---- which pictures are in use ----
// A key is IN USE while at least one of the host's live pieces names it: the count is the pieces, not the paints (a piece
// repainted from X to Y moves one count). At zero the key retires, so a host that shows more than kCacheMax pictures one after
// another over a session keeps announcing them. The map is keyed by the piece's pointer and emptied by the object index's
// delete event, never by a walk.

// What a piece names, and the internal index it was entered under (a delete event for another index is a successor's).
struct PieceUse {
    std::wstring key;
    int32_t      index = -1;
};
std::unordered_map<void*, PieceUse>     g_pieceKey;
std::unordered_map<std::wstring, int>   g_uses;

// `piece` (at internal index `index`) now names `key` (empty: no picture). True, and the key in `retired`, when that was the last
// piece of another key.
bool Move(void* piece, const std::wstring& key, std::wstring& retired, int32_t index = -1) {
    const auto it = g_pieceKey.find(piece);
    if (it != g_pieceKey.end() && it->second.key == key) {
        if (index >= 0) it->second.index = index;   // a successor at the same address: its own index
        return false;
    }
    bool gone = false;
    if (it != g_pieceKey.end()) {
        const std::wstring old = it->second.key;
        if (--g_uses[old] <= 0) {
            g_uses.erase(old);
            retired = old;
            gone = true;
        }
        if (key.empty()) {
            g_pieceKey.erase(it);
        } else {
            it->second.key = key;
            if (index >= 0) it->second.index = index;
        }
    } else if (!key.empty()) {
        g_pieceKey[piece] = PieceUse{key, index};
    }
    if (!key.empty()) ++g_uses[key];
    return gone;
}

void EraseCache(const Id& id) {
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);
        return;
    }
}

Announced* RowOf(const std::wstring& key) {
    for (Announced& a : g_rows)
        if (KeyOf(a.row.list, a.row.name) == key) return &a;
    return nullptr;
}

// Whether a row of any warmth names the id, and whether a warm one does: a cached entry no warm row names is cold.
bool IdNamed(const Id& id) {
    return std::any_of(g_rows.begin(), g_rows.end(), [&id](const Announced& a) { return a.row.id == id; });
}
bool IdWarm(const Id& id) {
    return std::any_of(g_rows.begin(), g_rows.end(), [&id](const Announced& a) { return !a.cold && a.row.id == id; });
}

// The row of `key` goes, and its bytes unless another row has the same id.
void EraseRow(const std::wstring& key) {
    for (auto it = g_rows.begin(); it != g_rows.end(); ++it) {
        if (KeyOf(it->row.list, it->row.name) != key) continue;
        const Id id = it->row.id;
        g_rows.erase(it);
        if (!IdNamed(id)) EraseCache(id);
        return;
    }
}

// The oldest cold row goes to make room for a new one, and its bytes with it unless another row names them or a slot's Want waits
// for them. False when no cold row can go.
bool EvictColdRow() {
    for (const Announced& a : g_rows) {
        if (!a.cold) continue;
        const Id id = a.row.id;
        const auto named = std::count_if(g_rows.begin(), g_rows.end(), [&id](const Announced& o) { return o.row.id == id; });
        if (named == 1 && want::IsServing(id)) continue;
        EraseRow(KeyOf(a.row.list, a.row.name));
        DrainWaiting();
        return true;
    }
    return false;
}

bool QueuedOrFlying(const std::wstring& key) {
    return Queued(key) || (g_flight.on && KeyOf(g_flight.job.list, g_flight.job.name) == key);
}

// A key no piece names: out of the known and waiting keys and the encode queue; its row and bytes go COLD and stay, so a Want is
// still answered and a re-paint finds them. A row with a read pending (a refresh re-reads it) is dropped: its bytes may be stale.
void RetireKey(const std::wstring& key) {
    Unlearn(key);
    for (auto it = g_waiting.begin(); it != g_waiting.end();) it = KeyOf(it->list, it->name) == key ? g_waiting.erase(it) : std::next(it);
    const bool pending = QueuedOrFlying(key);
    for (auto it = g_queue.begin(); it != g_queue.end();) it = KeyOf(it->list, it->name) == key ? g_queue.erase(it) : std::next(it);
    if (Announced* const row = RowOf(key)) {
        if (pending) EraseRow(key);
        else row->cold = true;
    }
    DrainWaiting();
}

void Release(void* piece) {
    std::wstring retired;
    if (Move(piece, std::wstring(), retired)) RetireKey(retired);
}

// A piece died: the drain lags, so the event acts only for the index the piece was entered under and only when that slot no
// longer holds the piece's own class live (a successor at the address that paints is its own entry).
void OnDeleted(void*, void* obj, void* cls, int32_t index) {
    if (g_pieceKey.empty()) return;
    const auto it = g_pieceKey.find(obj);
    if (it == g_pieceKey.end() || it->second.index != index || !OI::IsDeadTenant(obj, index, cls)) return;
    Release(obj);
}

void PutFront(const std::wstring& key) {
    for (auto it = g_queue.begin(); it != g_queue.end(); ++it) {
        if (KeyOf(it->list, it->name) != key) continue;
        Job job = std::move(*it);
        g_queue.erase(it);
        g_queue.push_front(std::move(job));
        return;
    }
}

// Whether the host's own folders hold the file: a name that is not one has nothing to read.
using FileFn = bool (*)(names::List, R::FName);
bool IsHostFile(names::List list, R::FName fname) { return MGP::FindName(list, fname) >= 0; }

// A key the cap refused waits, once, for room: asked again when a piece lets one go.
void Wait(names::List list, const std::wstring& name, R::FName fname) {
    const std::wstring key = KeyOf(list, name);
    const auto waits = std::find_if(g_waiting.begin(), g_waiting.end(), [&key](const Job& j) { return KeyOf(j.list, j.name) == key; });
    if (waits == g_waiting.end() && g_waiting.size() < kCacheMax) {
        Job job;
        job.list = list;
        job.name = name;
        job.fname = fname;
        g_waiting.push_back(std::move(job));
    }
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("custom_picture: the host shows more than %u pictures at once -- the rest wait until a piece lets one go",
                static_cast<unsigned>(kCacheMax));
    }
}

// A piece names this picture: queued once (a pick, `front`, at the head), or its cold row warmed with no read. A key the cap
// refuses waits, and is asked again when a piece lets one go.
void Request(names::List list, const std::wstring& name, R::FName fname, bool front, FileFn isFile = &IsHostFile) {
    if (name.empty()) return;
    const std::wstring key = KeyOf(list, name);
    if (IsKnown(key)) {
        if (front) PutFront(key);
        return;
    }
    if (IsBarred(key)) return;
    Announced* cold = RowOf(key);
    if (cold && !cold->cold) cold = nullptr;   // a warm row whose key was dropped (a refresh could not read it): read it afresh
    if (!cold && !isFile(list, fname)) return;   // not a file of the host's own folders: nothing to read
    if (g_known.size() >= kCacheMax) {
        Wait(list, name, fname);
        return;
    }
    g_known.push_back(key);
    if (cold) {   // announced before and still kept: the same id, with no read and no encode
        cold->cold = false;
        SendRow(cold->row, -1);
        return;
    }
    Job job;
    job.list = list;
    job.name = name;
    job.fname = fname;
    if (front) g_queue.push_front(std::move(job));
    else g_queue.push_back(std::move(job));
}

// A waiting key was checked to be a file of the host's when it began to wait.
bool CheckedFile(names::List, R::FName) { return true; }

// The oldest waiting keys are asked again while there is room.
void DrainWaiting() {
    while (!g_waiting.empty() && g_known.size() < kCacheMax) {
        Job job = std::move(g_waiting.front());
        g_waiting.erase(g_waiting.begin());
        Request(job.list, job.name, job.fname, false, &CheckedFile);
    }
}

// A piece names (list, name): its count moves, the key it left retires when it was the last piece, and the key it names is asked
// for. The old key is let go before the new one is asked for, so the cap counts the pictures in use at once.
void Observe(void* piece, int32_t index, names::List list, const std::wstring& name, R::FName fname, bool front,
             FileFn isFile = &IsHostFile) {
    std::wstring retired;
    if (Move(piece, KeyOf(list, name), retired, index)) RetireKey(retired);
    Request(list, name, fname, front, isFile);
}

// The (list, name) a custom piece names, queued.
void OnPaint(void* piece, bool front) {
    PP::Piece kind = PP::Piece::Poster;
    names::List list = names::List::Posters;
    R::FName fname{};
    if (!PP::PieceOf(piece, kind) || !PP::TakesCustom(piece, kind) || !PP::ListOf(piece, kind, list) || !PP::ReadFilename(piece, fname)) {
        Release(piece);   // it shows no custom picture now
        return;
    }
    const std::wstring name = R::ToString(fname);
    if (name == L"None") {
        Release(piece);
        return;
    }
    Observe(piece, R::InternalIndexOf(piece), list, name, fname, front);
}

void OnPaintPost(const SG::Call& c) {
    if (ActiveHost()) OnPaint(c.object, false);
}

// POST of the host's own importAssets: the lists were refilled from its folders, so every announced picture in use is read again,
// the cold ones (their files may have changed) go, and what could not be read for a reason that cannot change is tried afresh.
void OnImportPost(const SG::Call&) {
    if (!ActiveHost()) return;
    g_barred.clear();
    for (size_t i = 0; i < g_rows.size();) {
        if (!g_rows[i].cold) {
            ++i;
            continue;
        }
        EraseRow(KeyOf(g_rows[i].row.list, g_rows[i].row.name));
    }
    for (const Announced& a : g_rows) {
        const std::wstring key = KeyOf(a.row.list, a.row.name);
        if (Queued(key) || (g_flight.on && KeyOf(g_flight.job.list, g_flight.job.name) == key)) continue;
        Job job;
        job.list = a.row.list;
        job.name = a.row.name;
        job.fname = a.fname;
        g_queue.push_back(std::move(job));
    }
}

struct Classes {
    std::vector<void*> list;
};
void OnClass(void* ctx, void* cls, void*) {
    PP::Piece kind = PP::Piece::Poster;
    if (PP::PieceOfClass(cls, kind)) static_cast<Classes*>(ctx)->list.push_back(cls);
}
void OnInstance(void*, void* obj, int32_t) { OnPaint(obj, false); }

// The pieces already in the world, once per world, when the host's world has settled (nothing announces that but the latch).
void Sweep() {
    Classes classes;
    OI::ForEachClass(&OnClass, &classes);
    for (void* const cls : classes.list) OI::ForEachInstance(cls, &OnInstance, nullptr);
    g_swept = true;
}

void EnsureInstalled() {
    if (g_installed) return;
    g_installed = true;
    OI::AddListener(OI::Listener{nullptr, nullptr, &OnDeleted});   // a piece's end lets its picture go
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::WatchName(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i), nullptr, &OnPaintPost))
            UE_LOGE("custom_picture: the host's watch on piece %zu's paint was refused -- a picture it names later is not announced", i);
    if (!SG::WatchName(MGP::ImportAssetsRow(), kTagImport, nullptr, &OnImportPost))
        UE_LOGE("custom_picture: the host's watch on importAssets was refused -- a refresh of its pictures is not announced");
}

void SettleWatches() {
    if (g_settled) return;
    SG::ResolvePendingNames();
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::NameWatchSettled(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i))) return;
    if (!SG::NameWatchSettled(MGP::ImportAssetsRow(), kTagImport)) return;
    g_settled = true;
}

// The render target's size for a source of `w` x `h`: its own size, the long side at most kMaxSide, never up.
void TargetSize(int32_t w, int32_t h, int32_t& tw, int32_t& th) {
    tw = w;
    th = h;
    const int32_t longSide = std::max(w, h);
    if (longSide <= kMaxSide) return;
    const double scale = static_cast<double>(kMaxSide) / longSide;
    tw = std::max<int32_t>(1, static_cast<int32_t>(std::lround(w * scale)));
    th = std::max<int32_t>(1, static_cast<int32_t>(std::lround(h * scale)));
}

// The next queued picture: its list texture drawn over a render target and read back, in this frame, and handed to the worker.
void StartNext() {
    if (g_flight.on || g_queue.empty()) return;
    void* const world = coop::players::Registry::Get().Local();
    if (!world) return;   // no body of the host's to name the world by yet: the queue waits
    Job job = std::move(g_queue.front());
    g_queue.pop_front();
    void* const texture = MGP::TextureOf(job.list, job.fname);
    int32_t sw = 0, sh = 0, w = 0, h = 0;
    if (!texture || !WB::TextureSize(texture, sw, sh)) return Drop(job, "the list holds no texture of it, or its size did not read");
    TargetSize(sw, sh, w, h);
    void* const rt = WB::CreateTarget(world, w, h);
    if (!rt) return Drop(job, "its render target was not made");
    if (WB::DrawTexture(world, rt, texture, w, h) != WB::DrawResult::Drawn) return Drop(job, "the texture did not draw");
    WB::FlushRenderThread();
    B::EncodeJob encode;
    int32_t rw = 0, rh = 0;
    const char* why = nullptr;
    if (!WB::ReadTargetPixels(rt, encode.pixels, rw, rh, &why)) return Drop(job, "the render target did not read back");
    encode.width = rw > 0 ? rw : w;
    encode.height = rh > 0 ? rh : h;
    encode.tag = g_nextTag++;
    const uint64_t tag = encode.tag;
    if (!B::SubmitEncode(std::move(encode))) return Drop(job, "the worker is not running");
    g_flight.on = true;
    g_flight.tag = tag;
    g_flight.job = std::move(job);
}

// A row as the wire carries it. False for a name that cannot cross (longer than 60 units).
bool ToPayload(const names::Row& row, coop::net::PictureIdPayload& p) {
    p = coop::net::PictureIdPayload{};
    if (row.name.size() > coop::net::kPictureNameMax) return false;
    p.list = static_cast<uint8_t>(row.list);
    for (size_t i = 0; i < row.name.size(); ++i) p.name[i] = static_cast<uint16_t>(row.name[i]);
    std::copy(row.id.begin(), row.id.end(), p.id);
    p.bytes = row.bytes;
    return true;
}

// The row to every client, or to one slot (a joiner at its world-ready).
void SendRow(const names::Row& row, int slot) {
    coop::net::Session* const s = D::Sess();
    coop::net::PictureIdPayload p;
    if (!s || !s->connected() || !ToPayload(row, p)) return;
    if (slot < 0) s->SendReliable(coop::net::ReliableKind::PictureId, &p, sizeof(p));
    else s->SendReliableToSlot(static_cast<uint8_t>(slot), coop::net::ReliableKind::PictureId, &p, sizeof(p));
}

// Pure. Whether `id` shares its first 8 bytes with another announced picture's id that is not it: no such pair is announced.
bool CollidesWith(const std::vector<Announced>& rows, const std::wstring& key, const Id& id) {
    for (const Announced& a : rows) {
        if (KeyOf(a.row.list, a.row.name) == key) continue;
        if (a.row.id != id && PrefixOf(a.row.id) == PrefixOf(id)) return true;
    }
    return false;
}

// A finished encode: the picture is kept, and announced when it is new or changed.
void Announce(const Job& job, const B::EncodeResult& res) {
    Announced made;
    made.row.list = job.list;
    made.row.name = job.name;
    made.row.bytes = static_cast<uint32_t>(res.png->size());
    std::copy(res.sha256, res.sha256 + kIdBytes, made.row.id.begin());
    made.fname = job.fname;
    coop::net::PictureIdPayload p;
    names::Row accepted;
    if (!ToPayload(made.row, p) || !names::Decode(p, accepted))
        return Drop(job, "its name cannot cross (the wire's rules for a name: printable ASCII, 1 to 60 units, ending .png)", true);
    const std::wstring key = KeyOf(job.list, job.name);
    if (!IsKnown(key)) return;   // no piece names it any more (it retired while it was read): nothing to announce
    if (CollidesWith(g_rows, key, made.row.id)) return Drop(job, "its id shares its first 8 bytes with another picture's");
    for (Announced& a : g_rows) {
        if (KeyOf(a.row.list, a.row.name) != key) continue;
        if (a.row.id == made.row.id && a.row.bytes == made.row.bytes) {
            Offer(made.row.id, res.png);   // read again and unchanged: nothing to tell
            return;
        }
        const Id old = a.row.id;
        a = made;   // the host's refresh: the clients' pieces move to the new id, and the old id's bytes go with it
        if (old != made.row.id && !IdNamed(old)) EraseCache(old);
        Offer(made.row.id, res.png);
        SendRow(made.row, -1);
        return;
    }
    if (g_rows.size() >= kCacheMax && !EvictColdRow()) {   // every cold row is being served: the key waits for one to end
        Unlearn(key);
        Wait(job.list, job.name, job.fname);
        return;
    }
    Offer(made.row.id, res.png);
    g_rows.push_back(made);
    SendRow(made.row, -1);
    UE_LOGI("custom_picture: the host announced '%ls' (list %u, %u bytes)", job.name.c_str(), static_cast<unsigned>(job.list), made.row.bytes);
}

void Drain() {
    B::EncodeResult res;
    for (int n = 0; n < kDrainPerTick && B::TakeEncoded(res); ++n) {
        if (!g_flight.on || res.tag != g_flight.tag) continue;   // a past world's
        const Job job = std::move(g_flight.job);
        g_flight.on = false;
        if (res.end == B::EncodeResult::End::TooBig) Drop(job, "no size of the encode's ladder fits what the host sends", true);
        else if (!res.Ok() || !res.png) Drop(job, "the encode failed");
        else Announce(job, res);
    }
}

}  // namespace

// Room for one more: the oldest COLD entry (no warm row names it) goes with its cold rows, a warm one only when all are warm. Bytes
// a slot's queue or stream names are never dropped, so when each is named the cache is one over its bound until a Want ends.
void Offer(const Id& id, BytesPtr bytes) {
    if (!bytes) return;
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);   // announced again: it is the newest
        break;
    }
    if (g_cache.size() >= kCacheMax) {
        auto victim = g_cache.end();
        for (auto it = g_cache.begin(); it != g_cache.end() && victim == g_cache.end(); ++it)
            if (!IdWarm(it->first) && !want::IsServing(it->first)) victim = it;
        for (auto it = g_cache.begin(); it != g_cache.end() && victim == g_cache.end(); ++it)
            if (!want::IsServing(it->first)) victim = it;
        if (victim != g_cache.end()) {
            const Id gone = victim->first;
            g_cache.erase(victim);
            g_rows.erase(std::remove_if(g_rows.begin(), g_rows.end(), [&gone](const Announced& a) { return a.cold && a.row.id == gone; }),
                         g_rows.end());
            DrainWaiting();
        }
    }
    g_cache.emplace_back(id, std::move(bytes));
}

BytesPtr BytesOf(const Id& id) {
    for (const auto& e : g_cache)
        if (e.first == id) return e.second;
    return nullptr;
}

size_t Cached() { return g_cache.size(); }

bool IsAnnounced(names::List list, const std::wstring& name) { return RowOf(KeyOf(list, name)) != nullptr; }

void Clear() {
    g_cache.clear();
    g_queue.clear();
    g_known.clear();
    g_waiting.clear();
    g_barred.clear();
    g_rows.clear();
    g_pieceKey.clear();
    g_uses.clear();
    g_flight = Flight{};
    g_swept = false;
    g_dropped = 0;
}

void Tick() {
    if (!ActiveHost()) return;
    EnsureInstalled();
    SettleWatches();
    if (!g_swept && coop::host_world_settle::Settled()) Sweep();
    Drain();
    StartNext();
}

void OnPick(void* piece) {
    if (ActiveHost()) OnPaint(piece, true);
}

void OnPeerWorldReady(int slot) {
    if (!ActiveHost()) return;
    for (const Announced& a : g_rows)
        if (!a.cold) SendRow(a.row, slot);   // a cold row names no piece of the host's: the joiner's save has none to show it
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    Clear();
    const BytesPtr blob = std::make_shared<const coop::net::bulk::Bytes>(coop::net::bulk::Bytes(4, 1));
    auto idOf = [](size_t n) {
        Id id{};
        id[0] = static_cast<uint8_t>(n);
        id[1] = static_cast<uint8_t>(n >> 8);
        return id;
    };
    check(!BytesOf(idOf(1)), "an id never announced has no bytes");
    Offer(idOf(1), blob);
    check(BytesOf(idOf(1)) == blob && Cached() == 1, "an announced id's bytes are kept");
    Offer(idOf(1), blob);
    check(Cached() == 1, "an id announced again is kept once");
    for (size_t i = 2; i <= kCacheMax + 1; ++i) Offer(idOf(i), blob);
    check(Cached() == kCacheMax && !BytesOf(idOf(1)) && BytesOf(idOf(kCacheMax + 1)),
          "past kCacheMax the oldest id is forgotten");
    Offer(idOf(2), blob);
    Offer(idOf(1000), blob);
    check(BytesOf(idOf(2)) && !BytesOf(idOf(3)), "an id announced again is the newest, not the next forgotten");
    Clear();
    check(Cached() == 0, "a world change empties the cache");

    check(KeyOf(names::List::Posters, L"A.PNG") == KeyOf(names::List::Posters, L"a.png") &&
              KeyOf(names::List::Posters, L"a.png") != KeyOf(names::List::Rugs, L"a.png"),
          "a picture's key is its list and its name without regard to case");
    int32_t tw = 0, th = 0;
    TargetSize(4096, 2048, tw, th);
    check(tw == kMaxSide && th == kMaxSide / 2, "a source over 1024 px is drawn at 1024 on its long side, its shape kept");
    TargetSize(300, 500, tw, th);
    check(tw == 300 && th == 500, "a source under 1024 px is never drawn larger");
    TargetSize(1, 5000, tw, th);
    check(tw == 1 && th == kMaxSide, "a thin source keeps at least one pixel");

    names::Row row;
    row.list = names::List::Flags;
    row.name = L"flag one.png";
    row.id[0] = 7;
    row.bytes = 1234;
    coop::net::PictureIdPayload p;
    names::Row back;
    check(ToPayload(row, p) && names::Decode(p, back) && back.name == row.name && back.list == row.list && back.id == row.id &&
              back.bytes == row.bytes,
          "a row the host announces is one the client's table reads back whole");
    row.name = std::wstring(61, L'a');
    check(!ToPayload(row, p), "a name of more than 60 units cannot cross");
    row.name = L"x.jpg";
    check(ToPayload(row, p) && !names::Decode(p, back), "a name the table's rules refuse is caught on the host");

    std::vector<Announced> rows(2);
    rows[0].row.list = names::List::Posters;
    rows[0].row.name = L"a.png";
    rows[0].row.id[0] = 1;
    rows[1].row.list = names::List::Posters;
    rows[1].row.name = L"b.png";
    rows[1].row.id[0] = 2;
    Id twin = rows[0].row.id;
    twin[31] = 9;
    check(CollidesWith(rows, KeyOf(names::List::Posters, L"c.png"), twin), "an id sharing another picture's first 8 bytes collides");
    check(!CollidesWith(rows, KeyOf(names::List::Posters, L"a.png"), twin), "a picture's changed id does not collide with the one it replaces");
    check(!CollidesWith(rows, KeyOf(names::List::Posters, L"c.png"), rows[0].row.id), "the same id under another name is no collision");

    // The pictures in use: a key lives while a piece names it.
    Clear();
    int p1 = 0, p2 = 0;
    const std::wstring kx = KeyOf(names::List::Posters, L"x.png"), ky = KeyOf(names::List::Posters, L"y.png");
    std::wstring gone;
    check(!Move(&p1, kx, gone) && g_uses[kx] == 1, "a piece naming a key uses it");
    check(!Move(&p1, kx, gone) && g_uses[kx] == 1, "a repaint of the same key is not a second use: the count is the pieces");
    check(Move(&p1, ky, gone) && gone == kx && g_uses.find(kx) == g_uses.end() && g_uses[ky] == 1,
          "a piece repainted to another key retires the first, which no piece names");
    Move(&p2, ky, gone);
    check(g_uses[ky] == 2 && !Move(&p1, kx, gone) && g_uses[ky] == 1, "a key on two pieces survives the end of one");
    Release(&p1);
    check(g_uses.find(kx) == g_uses.end() && g_uses[ky] == 1, "a piece that dies lets its key go");
    Release(&p2);
    check(g_uses.empty() && g_pieceKey.empty(), "the last piece of a key ends it");
    Move(&p1, kx, gone, 7);
    OnDeleted(nullptr, &p1, nullptr, 8);
    check(g_pieceKey.size() == 1 && g_uses[kx] == 1, "a delete event for another index than the piece's own is its successor's: ignored");
    Release(&p1);
    constexpr int32_t kGoneSlot = 0x7FFF0001;   // a slot the object array does not hold: the piece is dead there
    Move(&p1, kx, gone, kGoneSlot);
    OnDeleted(nullptr, &p1, nullptr, kGoneSlot);
    check(g_pieceKey.empty() && g_uses.empty(), "a delete event for the piece's own index, with its slot dead, lets its key go");
    Clear();
    // 33 pieces at once, through OnPaint's own wiring (Observe): the 33rd key waits, and is asked for when a piece lets one go.
    ue_wrap::log::Capture held;   // the warnings and drops below say so on purpose
    const FileFn anyFile = [](names::List, R::FName) { return true; };
    auto posterKey = [](size_t n) { return KeyOf(names::List::Posters, std::to_wstring(n) + L".png"); };
    std::vector<int> pieces(kCacheMax + 1);
    auto paintAll = [&]() {
        for (size_t n = 0; n < pieces.size(); ++n) Observe(&pieces[n], -1, names::List::Posters, std::to_wstring(n) + L".png", R::FName{}, false, anyFile);
    };
    paintAll();
    check(g_known.size() == kCacheMax && g_waiting.size() == 1 && g_queue.size() == kCacheMax && !IsKnown(posterKey(kCacheMax)),
          "33 pieces naming 33 pictures: 32 are asked for and the 33rd waits");
    Release(&pieces[7]);
    check(g_known.size() == kCacheMax && g_waiting.empty() && IsKnown(posterKey(kCacheMax)) && !IsKnown(posterKey(7)),
          "when a piece lets its picture go, the waiting 33rd is asked for");
    Clear();
    paintAll();
    Release(&pieces[kCacheMax]);
    check(g_waiting.empty() && g_known.size() == kCacheMax, "a waiting key whose last piece ends leaves the waiting list");
    Clear();

    // A key no piece names goes COLD and stays: its row and bytes answer a Want, a re-paint warms them again with no read, and it
    // is not sent to a joiner meanwhile. A row with a read still pending is dropped instead.
    Announced hot;
    hot.row.list = names::List::Posters;
    hot.row.name = L"hot.png";
    hot.row.id[0] = 9;
    hot.row.bytes = 4;
    const std::wstring khot = KeyOf(names::List::Posters, L"hot.png");
    g_rows = {hot};
    Offer(hot.row.id, blob);
    g_known = {khot};
    Move(&p1, khot, gone);
    Release(&p1);
    check(g_rows.size() == 1 && g_rows[0].cold && g_known.empty() && BytesOf(hot.row.id), "a key no piece names goes cold: its row and bytes stay");
    want::OnWant(4, hot.row.id);
    check(want::ServedQueued(4) == 1, "a Want for a cold id is still answered");
    want::ClearServed();
    Observe(&p1, -1, names::List::Posters, L"hot.png", R::FName{}, false, anyFile);
    check(!g_rows[0].cold && IsKnown(khot) && g_queue.empty() && BytesOf(hot.row.id), "a re-paint of a cold key warms its row again, with no read");
    g_rows[0].cold = true;
    check(IsAnnounced(names::List::Posters, L"HOT.png") && !IsAnnounced(names::List::Rugs, L"hot.png") &&
              !IsAnnounced(names::List::Posters, L"cold.png"),
          "a row warm or cold is announced, in its own list and whatever the case; another name is not");
    g_rows[0].cold = false;
    Release(&p1);
    Job again;
    again.name = L"hot.png";
    g_queue.push_back(again);
    Move(&p1, khot, gone);
    g_known = {khot};
    Release(&p1);
    check(g_rows.empty() && !BytesOf(hot.row.id), "a row whose read is pending is dropped with its bytes, not kept cold");
    Clear();

    // The cache drops cold entries first, oldest first, a warm one only when every entry is warm, and never bytes a Want waits for.
    for (size_t i = 0; i < kCacheMax; ++i) {
        Announced a;
        a.row.list = names::List::Posters;
        a.row.name = std::to_wstring(i) + L".png";
        a.row.id = idOf(i + 1);
        a.cold = i == 3;
        g_rows.push_back(a);
        Offer(a.row.id, blob);
    }
    Offer(idOf(100), blob);
    check(Cached() == kCacheMax && BytesOf(idOf(1)) && !BytesOf(idOf(4)) && g_rows.size() == kCacheMax - 1,
          "a full cache drops a cold entry and its cold row before the oldest warm one");
    Announced extra;
    extra.row.list = names::List::Posters;
    extra.row.name = L"100.png";
    extra.row.id = idOf(100);
    g_rows.push_back(extra);
    g_rows[0].cold = true;
    want::OnWant(4, idOf(1));
    Offer(idOf(101), blob);
    check(BytesOf(idOf(1)) && !BytesOf(idOf(2)), "bytes a slot's queue names are not dropped: the oldest unserved entry goes");
    want::ClearServed();
    Clear();

    // A refresh that changes a file takes the old id's bytes out of the cache, unless another row has the id.
    Job refreshed;
    refreshed.name = L"r.png";
    g_known = {KeyOf(names::List::Posters, L"r.png")};
    B::EncodeResult res;
    res.end = B::EncodeResult::End::Encoded;
    res.png = blob;
    res.sha256[0] = 1;
    Announce(refreshed, res);
    res.sha256[0] = 2;
    Announce(refreshed, res);
    Id first{}, second{};
    first[0] = 1;
    second[0] = 2;
    check(g_rows.size() == 1 && g_rows[0].row.id == second && !BytesOf(first) && BytesOf(second),
          "a host refresh that changes a file's id drops the old id's bytes");
    Clear();

    // A key the rows' cap refuses while every cold row is being served waits for room, and is not dropped.
    for (size_t i = 0; i < kCacheMax; ++i) {
        Announced a;
        a.row.list = names::List::Posters;
        a.row.name = std::to_wstring(i) + L".png";
        a.row.id = idOf(i + 1);
        a.cold = true;
        g_rows.push_back(a);
        Offer(a.row.id, blob);
        want::OnWant(4, a.row.id);
    }
    Job capped;
    capped.name = L"capped.png";
    const std::wstring kcapped = KeyOf(names::List::Posters, capped.name);
    g_known = {kcapped};
    res.sha256[0] = 200;
    Announce(capped, res);
    check(g_rows.size() == kCacheMax && g_waiting.size() == 1 && !IsKnown(kcapped) && g_waiting[0].name == capped.name,
          "a row refused by the cap while every cold row is served waits for room");
    want::ClearServed();
    Clear();

    // A name the wire's rules refuse is dropped once and not read again until the next importAssets.
    Job odd;
    odd.name = L"caf\x00e9.png";
    Announce(odd, res);
    const std::wstring kodd = KeyOf(names::List::Posters, odd.name);
    check(IsBarred(kodd) && g_rows.empty(), "a name no row can carry is remembered as unreadable");
    Request(names::List::Posters, odd.name, R::FName{}, false, anyFile);
    check(g_queue.empty() && !IsKnown(kodd), "a remembered name is not read again");
    Clear();
    check(!IsBarred(kodd), "a world change forgets what was unreadable");
}

}  // namespace coop::object_content::custom_picture::host
