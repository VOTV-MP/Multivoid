// coop/object_content/kinds/custom_picture_gate.cpp -- the paint gate of a client's custom pictures (see
// coop/object_content/kinds/custom_picture.h): the one choke point every picture a piece shows passes through.
//
// A piece (a poster, a rug, a flag, a frame) keeps only the FName `filename` and finds its texture by that name in the game
// mode's list when it paints. Each piece's own paint function is watched (script_gate sees the Blueprint-internal calls too),
// so every route that paints reaches PRE and POST here. On a CLIENT:
//   held and shown   PRE writes the `mv_<16 hex>` name the store listed the host's picture under, so the body finds it; POST
//                    writes the host's name back, so every other reader of `filename` (the record lane, the names lane)
//                    sees the host's.
//   otherwise        the body runs on the host's name (a name no list of this client holds), and POST writes the class's
//                    DEFAULT texture over what it did: never the client's own file of the same name, never a stale host
//                    picture while the policy hides them. A default that cannot be read is written as a null: fail closed.
// The gate sets nothing on the host, which shows its own files. The index (piece -> list and name) is what a landed picture and
// a policy change repaint through, at most kRepaintPerTick pieces a tick, and what the store asks to know an id is shown.
// Source asks its spray-disable cvar at draw time, not at download (c_te_playerdecal.cpp:208); the gate does the same.

#include "custom_picture_detail.h"

#include "coop/content_policy/policy.h"
#include "coop/net/session.h"
#include "coop/object_content/content_detail.h"   // Sess, IsHost
#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"

#include <deque>
#include <unordered_map>
#include <vector>

namespace coop::object_content::custom_picture::gate {
namespace {

namespace PP = ue_wrap::picture_pieces;
namespace SG = ue_wrap::script_gate;
namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace CP = coop::content_policy;
namespace D = coop::object_content::detail;

constexpr int kTagBase = 0x43504700;   // 'CPG' and the piece's number
constexpr size_t kRepaintPerTick = 16;
constexpr int kDefaultTries = 3;       // a class's default is read at its first paints; a class that never yields one is null

// What a piece shows, as of its last paint.
struct Entry {
    PP::Piece    piece = PP::Piece::Poster;
    names::List  list = names::List::Posters;
    std::wstring name;        // the host's name as the piece holds it (empty: none)
    bool         queued = false;
};
std::unordered_map<void*, Entry> g_index;

// A watched body in progress: what POST must put back or write.
struct Frame {
    void*     obj = nullptr;
    PP::Piece piece = PP::Piece::Poster;
    R::FName  host{};
    bool      acts = false;      // the piece shows a custom picture: POST writes its name back or its default
    bool      swapped = false;
};
std::vector<Frame> g_frames;

struct Default {
    int   tries = 0;
    bool  have = false;
    void* texture = nullptr;
};
Default g_default[PP::kPieceCount];

std::deque<void*> g_repaint;
bool g_installed = false;
bool g_settled = false;

// Pieces are gated on a client in a session, and nowhere else.
bool Active() {
    coop::net::Session* const s = D::Sess();
    return s && s->running() && !D::IsHost();
}

std::wstring NameText(const R::FName& n) {
    std::wstring s = R::ToString(n);
    return s == L"None" ? std::wstring() : s;
}

void Enqueue(void* obj, Entry& e) {
    if (e.queued) return;
    e.queued = true;
    g_repaint.push_back(obj);
}

// POST of a body that was not shown a held picture: the class's default texture over whatever the body set.
void WriteDefault(void* obj, PP::Piece piece) {
    Default& d = g_default[static_cast<size_t>(piece)];
    if (!d.have && d.tries < kDefaultTries) {
        ++d.tries;
        d.have = PP::DefaultTexture(obj, d.texture);
        if (!d.have && d.tries == kDefaultTries)
            UE_LOGW("custom_picture: a piece's default picture could not be read -- a hidden piece shows nothing (a null texture)");
    }
    PP::WriteTexture(obj, d.have ? d.texture : nullptr);
}

SG::Verdict OnPre(const SG::Call& c) {
    if (!Active()) return SG::Verdict::Run;
    Frame f;
    f.obj = c.object;
    names::List list = names::List::Posters;
    if (!PP::PieceOf(c.object, f.piece) || !PP::TakesCustom(c.object, f.piece)) {
        g_index.erase(c.object);   // a piece showing the game's own picture holds none of the host's
    } else if (!PP::ListOf(c.object, f.piece, list) || !PP::ReadFilename(c.object, f.host)) {
        g_index.erase(c.object);
    } else {
        f.acts = true;
    }
    if (!f.acts) {
        g_frames.push_back(f);   // every watched body of an active gate has its frame, so a nested one pops its own
        return SG::Verdict::Run;
    }
    Entry& e = g_index[c.object];
    e.piece = f.piece;
    e.list = list;
    e.name = NameText(f.host);
    names::Row row;
    if (!e.name.empty() && names::Find(list, e.name, row)) {
        if (store::Has(row.id)) {
            R::FName mv{};
            // Shown only while the policy lets a held picture show; the list it is read from holds the entry.
            if (CP::MayShow(CP::Kind::Pictures) && store::NameOf(row.id, mv) && store::Enlist(row.id, list) &&
                PP::WriteFilename(c.object, mv))
                f.swapped = true;
        } else if (!store::Refused(row.id)) {
            want::Queue(row.id, row.bytes);   // named and not held (a join, an eviction): asked for when the policy lets it
        }
    }
    g_frames.push_back(f);
    return SG::Verdict::Run;
}

void OnPost(const SG::Call& c) {
    if (g_frames.empty() || g_frames.back().obj != c.object) return;
    const Frame f = g_frames.back();
    g_frames.pop_back();
    if (!f.acts) return;
    if (f.swapped) PP::WriteFilename(f.obj, f.host);
    else WriteDefault(f.obj, f.piece);
}

// A piece died: it shows nothing of the host's any more.
void OnDeleted(void*, void* obj, void*, int32_t) {
    if (g_index.empty()) return;
    g_index.erase(obj);
}

void EnsureInstalled() {
    if (g_installed) return;
    g_installed = true;
    store::SetReferencedProbe(&References);
    OI::AddListener(OI::Listener{nullptr, nullptr, &OnDeleted});
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::WatchName(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i), &OnPre, &OnPost))
            UE_LOGE("custom_picture: the watch on piece %zu's paint was refused -- its picture is not gated on this client", i);
}

void SettleWatches() {
    if (g_settled) return;
    SG::ResolvePendingNames();
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::NameWatchSettled(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i))) return;
    g_settled = true;
    int live = 0;
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (SG::NameWatchLive(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i))) ++live;
    UE_LOGI("custom_picture: %d of %zu paint watches are live (poster, held poster, rug, held rug, flag, frame)", live,
            PP::kPieceCount);
}

}  // namespace

bool References(const Id& id) {
    names::Row row;
    for (const auto& kv : g_index)
        if (names::Find(kv.second.list, kv.second.name, row) && row.id == id) return true;
    return false;
}

size_t Indexed() { return g_index.size(); }

void Note(void* piece, int kind, names::List list, const std::wstring& name) {
    Entry& e = g_index[piece];
    e.piece = static_cast<PP::Piece>(kind);
    e.list = list;
    e.name = name;
}

void Forget(void* piece) { g_index.erase(piece); }

void OnLanded(const Id& id) {
    names::Row row;
    for (auto& kv : g_index)
        if (names::Find(kv.second.list, kv.second.name, row) && row.id == id) Enqueue(kv.first, kv.second);
}

void RepaintAll() {
    for (auto& kv : g_index) Enqueue(kv.first, kv.second);
}

size_t RepaintsQueued() { return g_repaint.size(); }

void Tick() {
    EnsureInstalled();
    SettleWatches();
    for (size_t n = 0; n < kRepaintPerTick && !g_repaint.empty(); ++n) {
        void* const obj = g_repaint.front();
        g_repaint.pop_front();
        const auto it = g_index.find(obj);
        if (it == g_index.end()) continue;   // it died since
        it->second.queued = false;
        const PP::Piece piece = it->second.piece;
        PP::Paint(obj, piece);   // through the same PRE and POST: the gate decides what it shows now
    }
}

void OnWorldChange() {
    g_index.clear();
    g_frames.clear();
    g_repaint.clear();
    for (Default& d : g_default) d = Default{};
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    names::Clear();
    OnWorldChange();
    names::Row a;
    a.list = names::List::Posters;
    a.name = L"a.png";
    a.id[0] = 1;
    a.bytes = 10;
    names::Take(a);
    int one = 0, two = 0;
    check(!References(a.id), "with no piece indexed no id is referenced");
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"A.PNG");
    Note(&two, static_cast<int>(PP::Piece::Flag), names::List::Flags, L"a.png");
    check(Indexed() == 2 && References(a.id), "a piece naming a row's (list, name) references its id, whatever the case");
    Forget(&one);
    check(!References(a.id) && Indexed() == 1, "a piece that died references nothing: a flag's name is another list's");
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"a.png");
    OnLanded(a.id);
    OnLanded(a.id);
    check(RepaintsQueued() == 1, "a landed picture queues each piece that shows it once");
    RepaintAll();
    check(RepaintsQueued() == 2, "a policy change queues every indexed piece once");
    OnWorldChange();
    names::Clear();
    check(Indexed() == 0 && RepaintsQueued() == 0, "a world change empties the index and its queue");
}

}  // namespace coop::object_content::custom_picture::gate
