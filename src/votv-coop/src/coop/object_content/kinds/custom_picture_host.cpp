// coop/object_content/kinds/custom_picture_host.cpp -- the host's side of its custom pictures (see
// coop/object_content/kinds/custom_picture.h): which pictures its pieces show, their normalised bytes and ids, the rows that
// announce them, and the cache a client's Want is answered from.
//
// Which: every (list, name) a custom piece names. The session-start sweep finds the pieces already in the world; the POST of
// each piece's paint function (script_gate) finds the ones born or changed later; a pick in a picker goes to the front of the
// queue. A (list, name) is queued once; the host's own importAssets (the settings' refresh) queues every announced one again.
// How: one readback a frame, and one encode in flight. The game thread draws the list's texture over a render target of at most
// 1024 px on its long side (never up) and reads it in one call (LowEntry's TextureRenderTarget2DToPixels); the bulk worker
// steps the size down, encodes the PNG and hashes it (coop/net/bulk/picture_encode.h), and the result is drained here the way a
// receive's is. A finished picture is announced to every client as a PictureId row, and to a joiner at its world-ready.
// MTA names a resource's file by its checksum and sends the list to a joiner (CPacketHandler.cpp:5280-5296); the row is ours.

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
};

std::deque<Job>               g_queue;   // waiting for the next readback
std::vector<std::wstring>     g_known;   // the keys queued, in flight or announced: a paint of one is not queued again
std::vector<Announced>        g_rows;    // the picture table, as announced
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

// A picture that could not be made: forgotten, so a later paint of it tries again.
void Drop(const Job& job, const char* why) {
    Unlearn(KeyOf(job.list, job.name));
    if (++g_dropped <= kDropSaid)
        UE_LOGW("custom_picture: the host's picture '%ls' (list %u) was not announced -- %s", job.name.c_str(),
                static_cast<unsigned>(job.list), why);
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

std::unordered_map<void*, std::wstring> g_pieceKey;
std::unordered_map<std::wstring, int>   g_uses;

// `piece` now names `key` (empty: no picture). True, and the key in `retired`, when that was the last piece of another key.
bool Move(void* piece, const std::wstring& key, std::wstring& retired) {
    const auto it = g_pieceKey.find(piece);
    if (it != g_pieceKey.end() && it->second == key) return false;
    bool gone = false;
    if (it != g_pieceKey.end()) {
        const std::wstring old = it->second;
        if (--g_uses[old] <= 0) {
            g_uses.erase(old);
            retired = old;
            gone = true;
        }
        if (key.empty()) g_pieceKey.erase(it);
        else g_pieceKey[piece] = key;
    } else if (!key.empty()) {
        g_pieceKey[piece] = key;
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

// A key no piece names: out of the known keys, the queue, the announced rows and the cache (unless another row has the same id).
void RetireKey(const std::wstring& key) {
    Unlearn(key);
    for (auto it = g_queue.begin(); it != g_queue.end();) it = KeyOf(it->list, it->name) == key ? g_queue.erase(it) : std::next(it);
    for (auto it = g_rows.begin(); it != g_rows.end(); ++it) {
        if (KeyOf(it->row.list, it->row.name) != key) continue;
        const Id id = it->row.id;
        g_rows.erase(it);
        const bool shared = std::any_of(g_rows.begin(), g_rows.end(), [&id](const Announced& a) { return a.row.id == id; });
        if (!shared) EraseCache(id);
        break;
    }
}

void Release(void* piece) {
    std::wstring retired;
    if (Move(piece, std::wstring(), retired)) RetireKey(retired);
}

// A piece died.
void OnDeleted(void*, void* obj, void*, int32_t) {
    if (g_pieceKey.empty()) return;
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

// A piece names this picture: queued once. A picker's pick (`front`) goes to the head of the queue.
void Request(names::List list, const std::wstring& name, R::FName fname, bool front) {
    if (name.empty()) return;
    const std::wstring key = KeyOf(list, name);
    if (IsKnown(key)) {
        if (front) PutFront(key);
        return;
    }
    if (MGP::FindName(list, fname) < 0) return;   // not a file of the host's own folders: nothing to read
    if (g_known.size() >= kCacheMax) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("custom_picture: the host shows more than %u pictures at once -- the rest are not announced until a piece lets one go",
                    static_cast<unsigned>(kCacheMax));
        }
        return;
    }
    g_known.push_back(key);
    Job job;
    job.list = list;
    job.name = name;
    job.fname = fname;
    if (front) g_queue.push_front(std::move(job));
    else g_queue.push_back(std::move(job));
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
    // The old key is let go before the new one is asked for, so the host's cap counts the pictures in use at once.
    std::wstring retired;
    if (Move(piece, KeyOf(list, name), retired)) RetireKey(retired);
    Request(list, name, fname, front);
}

void OnPaintPost(const SG::Call& c) {
    if (ActiveHost()) OnPaint(c.object, false);
}

// POST of the host's own importAssets: the lists were refilled from its folders, so every announced picture is read again.
void OnImportPost(const SG::Call&) {
    if (!ActiveHost()) return;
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
    if (!ToPayload(made.row, p) || !names::Decode(p, accepted)) return Drop(job, "its name cannot cross (the table's rules for a name)");
    const std::wstring key = KeyOf(job.list, job.name);
    if (!IsKnown(key)) return;   // no piece names it any more (it retired while it was read): nothing to announce
    if (CollidesWith(g_rows, key, made.row.id)) return Drop(job, "its id shares its first 8 bytes with another picture's");
    for (Announced& a : g_rows) {
        if (KeyOf(a.row.list, a.row.name) != key) continue;
        if (a.row.id == made.row.id && a.row.bytes == made.row.bytes) {
            Offer(made.row.id, res.png);   // read again and unchanged: nothing to tell
            return;
        }
        Offer(made.row.id, res.png);
        a = made;
        SendRow(a.row, -1);   // the host's refresh: the clients' pieces move to the new id
        return;
    }
    if (g_rows.size() >= kCacheMax) return Drop(job, "the host already announces the most it keeps");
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
        if (!res.Ok() || !res.png) Drop(job, "the encode failed");
        else Announce(job, res);
    }
}

}  // namespace

void Offer(const Id& id, BytesPtr bytes) {
    if (!bytes) return;
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);   // announced again: it is the newest
        break;
    }
    if (g_cache.size() >= kCacheMax) g_cache.erase(g_cache.begin());
    g_cache.emplace_back(id, std::move(bytes));
}

BytesPtr BytesOf(const Id& id) {
    for (const auto& e : g_cache)
        if (e.first == id) return e.second;
    return nullptr;
}

size_t Cached() { return g_cache.size(); }

void Clear() {
    g_cache.clear();
    g_queue.clear();
    g_known.clear();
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
    for (const Announced& a : g_rows) SendRow(a.row, slot);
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
    Clear();
    for (int n = 0; n < static_cast<int>(kCacheMax) + 1; ++n) {
        const std::wstring key = KeyOf(names::List::Posters, std::to_wstring(n) + L".png");
        Move(&p1, key, gone);
        g_known.push_back(key);   // what Request does for a key the host's list holds
        if (n > 0) RetireKey(KeyOf(names::List::Posters, std::to_wstring(n - 1) + L".png"));
    }
    check(g_known.size() == 1, "33 pictures painted in turn on one piece are never more than one in use: none is refused");
    Clear();

    // A retired key leaves the queue, the announced rows and the cache; a row's id another row shares stays cached.
    Announced one, two;
    one.row.list = two.row.list = names::List::Posters;
    one.row.name = L"one.png";
    two.row.name = L"two.png";
    one.row.id[0] = two.row.id[0] = 5;   // the same picture under two names
    g_rows = {one, two};
    Offer(one.row.id, blob);
    g_known = {KeyOf(names::List::Posters, L"one.png"), KeyOf(names::List::Posters, L"two.png")};
    Job queued;
    queued.name = L"one.png";
    g_queue.push_back(queued);
    RetireKey(KeyOf(names::List::Posters, L"one.png"));
    check(g_rows.size() == 1 && g_queue.empty() && g_known.size() == 1 && BytesOf(one.row.id),
          "a retired key leaves the queue, the rows and the known keys, and an id another row has stays cached");
    RetireKey(KeyOf(names::List::Posters, L"two.png"));
    check(g_rows.empty() && !BytesOf(one.row.id), "the last row of an id takes its bytes out of the cache");
    Clear();
}

}  // namespace coop::object_content::custom_picture::host
