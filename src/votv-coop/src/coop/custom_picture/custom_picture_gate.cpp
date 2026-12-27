// coop/custom_picture/custom_picture_gate.cpp -- the paint gate of a client's custom pictures (see
// coop/custom_picture/custom_picture.h): the one choke point every picture a piece shows passes through.
//
// A piece keeps only the FName `filename` and finds its texture by that name in the game mode's list when it paints. Each
// piece's own paint function is watched (script_gate sees the Blueprint-internal calls too), so every route that paints reaches
// PRE and POST here. On a CLIENT, Decide says what PRE does with a paint:
//   Swap    held and may show: PRE writes the `mv_<16 hex>` name the store listed it under; POST writes the host's name back.
//   Cancel  not held (unknown, wanted, refused, evicted): the body does not run, the piece keeps its material, and the client's
//           own file of that name is never looked up; the picture's landing repaints the piece.
//   Hide    names none, or the policy hides pictures: the body runs and POST writes the class's DEFAULT texture (null if unread).
//   Pass    not a custom piece, or a nested paint of an `mv_` name: the body runs untouched.
// The gate sets nothing on the host. The index (piece -> list and name) is what a landed picture and a policy change repaint
// through, at most kRepaintPerTick pieces a tick. Source asks its spray-disable cvar at draw time too (c_te_playerdecal.cpp:208).

#include "custom_picture_detail.h"

#include "coop/content_policy/policy.h"
#include "coop/net/session.h"
#include "coop/object_content/content_detail.h"   // Sess, IsHost
#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"

#include <deque>
#include <functional>
#include <unordered_map>
#include <vector>

namespace coop::custom_picture::gate {
namespace {

namespace PP = ue_wrap::picture_pieces;
namespace SG = ue_wrap::script_gate;
namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace CP = coop::content_policy;
namespace D = coop::object_content::detail;

constexpr int kTagBase = 0x43504700;   // 'CPG' and the piece's number
constexpr size_t kRepaintPerTick = 16;
constexpr int kDefaultTries = 3;       // a class's default is read at its first hides; a class that never yields one writes null

// What a piece shows, as of its last paint.
struct Entry {
    PP::Piece    piece = PP::Piece::Poster;
    names::List  list = names::List::Posters;
    std::wstring name;        // the host's name as the piece holds it (empty: none)
    bool         queued = false;
    int32_t      index = -1;  // the piece's internal index when entered: a delete event for another index is its successor's
    Decision     last = Decision::None;   // what PRE last decided for this piece (read by the dev drill only)
};
std::unordered_map<void*, Entry> g_index;

// A watched body in progress: what POST must put back or write.
struct Frame {
    void*     obj = nullptr;
    PP::Piece piece = PP::Piece::Poster;
    R::FName  host{};
    bool      acts = false;      // PRE decided the paint: POST writes the host's name back (swapped) or the class default
    bool      swapped = false;   // PRE wrote the `mv_` name
};
std::vector<Frame> g_frames;

// A class's default texture: held as a checked reference, per CLASS (the four frame classes each have their own parent material).
struct Default {
    int                  tries = 0;
    bool                 have = false;
    bool                 said = false;   // a hide that could not be done as asked was said for this class
    ue_wrap::CachedObjRef texture;
};
std::unordered_map<void*, Default> g_default;

std::deque<void*> g_repaint;
bool g_installed = false;
bool g_settled = false;
bool g_staleSaid = false;

// ---- the decision, pure ----

// What PRE knows of one paint, as values.
struct Seen {
    bool acts = false;       // the piece shows a custom picture at all
    bool nestedMv = false;   // a frame of this object is open and the name the piece holds is an `mv_` one: a nested paint
    bool unnamed = false;    // the piece names no picture
    bool mayShow = false;    // the policy lets a held picture show
    bool held = false;       // the picture its name stands for is held
};
enum class Plan : uint8_t { Pass, Swap, Cancel, Hide };

Plan Decide(const Seen& s) {
    if (!s.acts || s.nestedMv) return Plan::Pass;
    if (s.unnamed || !s.mayShow) return Plan::Hide;
    return s.held ? Plan::Swap : Plan::Cancel;
}

// What POST does for a frame.
enum class Post : uint8_t { Nothing, Restore, Default };

Post PostOf(const Frame& f) { return !f.acts ? Post::Nothing : f.swapped ? Post::Restore : Post::Default; }

// The frame PRE pushes when the body runs under `plan`. A cancelled body has no POST, so Cancel pushes none.
Frame FrameFor(Plan plan, const Frame& base) {
    Frame f = base;
    f.acts = plan == Plan::Swap || plan == Plan::Hide;
    f.swapped = plan == Plan::Swap;
    return f;
}

// POST of `obj`'s paint: the frames above its own are ones whose POST never came (handed to `stale`, newest first); its own is
// returned in `out`. False when no frame of `obj` is open.
bool Unwind(std::vector<Frame>& frames, void* obj, Frame& out, const std::function<void(const Frame&)>& stale) {
    size_t at = frames.size();
    for (size_t i = frames.size(); i-- > 0;) {
        if (frames[i].obj != obj) continue;
        at = i;
        break;
    }
    if (at == frames.size()) return false;
    while (frames.size() > at + 1) {
        stale(frames.back());
        frames.pop_back();
    }
    out = frames.back();
    frames.pop_back();
    return true;
}

// What letting a name go asks of the store and tells the module. The selftest puts its own in their place.
struct Room {
    bool (*full)();               // every picture the store can hold is held
    bool (*holds)(const Id& id);
    void (*came)();               // one that found no room may try again
};
constexpr Room kStoreRoom{[] { return store::HeldCount() >= store::kMaxHeld; }, &store::Has,
                          [] { coop::content_fetch::RoomCame(kFileKind); }};
Room g_room = kStoreRoom;

// A piece let (`list`, `name`) go. When that was the last reference to a held picture, the store can evict it, so one that
// found no room may try again. Called after the index says so.
void LetGo(names::List list, const std::wstring& name) {
    if (!g_room.full()) return;   // only a full store leaves one waiting
    names::Row row;
    if (name.empty() || !names::Find(list, name, row) || !g_room.holds(row.id)) return;
    IdSet named;
    Referenced(named);
    if (named.count(row.id) == 0) g_room.came();
}

void Drop(std::unordered_map<void*, Entry>::iterator it) {
    const names::List list = it->second.list;
    const std::wstring name = std::move(it->second.name);
    g_index.erase(it);
    LetGo(list, name);
}

// The piece holds (`list`, `name`) from this paint on; a name it held before and holds no more is let go.
Entry& Enter(void* obj, PP::Piece piece, names::List list, const std::wstring& name, int32_t index) {
    Entry& e = g_index[obj];
    e.piece = piece;
    const bool renamed = !e.name.empty() && (e.list != list || e.name != name);
    const names::List was = e.list;
    const std::wstring wasName = renamed ? std::move(e.name) : std::wstring();
    e.list = list;
    e.name = name;
    e.index = index;
    if (renamed) LetGo(was, wasName);
    return e;
}

// ---- the watch ----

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

bool HasFrame(void* obj) {
    for (const Frame& f : g_frames)
        if (f.obj == obj) return true;
    return false;
}

// POST of a hidden paint: the class's default texture over whatever the body set. A default that cannot be read, or a write that
// does not take, writes a null texture instead (fail closed), and the class says so once.
void WriteDefault(void* obj, PP::Piece piece) {
    if (PP::MaterialPending(obj)) return;  // nothing shows a picture yet, and the material it gets starts at the default
    Default& d = g_default[R::ClassOf(obj)];
    if (d.have && d.texture.Raw() && !d.texture.Get()) {   // the texture it held is gone: read it again
        d.have = false;
        d.tries = 0;
        d.texture.Reset();
    }
    if (!d.have && d.tries < kDefaultTries) {
        ++d.tries;
        void* read = nullptr;
        if (PP::DefaultTexture(obj, read)) {
            d.texture.Set(read);
            d.have = true;
        }
    }
    void* const texture = d.have ? d.texture.Get() : nullptr;
    bool wrote = PP::WriteTexture(obj, texture);
    if (!wrote && texture) wrote = PP::WriteTexture(obj, nullptr);
    // A read that failed with tries left is silent (a later hide reads again, a piece's material is built at its begin play): the
    // class says it once, when its last try failed, or when the default was read and the write did not take.
    const bool readSpent = !d.have && d.tries >= kDefaultTries;
    if ((readSpent || (d.have && !wrote)) && !d.said) {
        d.said = true;
        UE_LOGW("custom_picture: a hidden piece's default picture %s -- it shows a null texture (piece kind %d)",
                d.have ? "could not be written" : "could not be read", static_cast<int>(piece));
    }
}

SG::Verdict OnPre(const SG::Call& c) {
    if (!Active()) return SG::Verdict::Run;
    if (red::GateOff()) return SG::Verdict::Run;   // picture_red_gate_off, the red of the join arm: no index, no swap, no cancel
    Frame f;
    f.obj = c.object;
    names::List list = names::List::Posters;
    names::Row row;
    Seen s;
    Entry* entry = nullptr;   // this paint's index entry, where it is not a nested one
    if (PP::PieceOf(c.object, f.piece) && PP::TakesCustom(c.object, f.piece) && PP::ListOf(c.object, f.piece, list) &&
        PP::ReadFilename(c.object, f.host)) {
        s.acts = true;
        const std::wstring name = NameText(f.host);
        Key prefix = 0;
        s.nestedMv = HasFrame(c.object) && names::ParseMvName(name, prefix);
        s.unnamed = name.empty();
        s.mayShow = CP::MayShow(CP::Kind::Pictures);
        if (!s.nestedMv) {
            entry = &Enter(c.object, f.piece, list, name, R::SlotIndexOf(c.object));
            if (!name.empty() && names::Find(list, name, row)) {
                s.held = store::Has(row.id);
                // Named and not held (a join, an eviction): wanted. Free to repeat at every paint.
                if (!s.held && store::StandingOf(row.id) == store::Standing::Free)
                    coop::content_fetch::Need(kFileKind, row.id, row.bytes);
            }
        }
    } else if (const auto it = g_index.find(c.object); it != g_index.end()) {
        Drop(it);   // a piece showing the game's own picture holds none of the host's
    }
    const Plan plan = Decide(s);
    const bool record = entry && g_drillArmed;   // the drill's reading of the decision: kept only while it is armed
    if (record) {
        entry->last = plan == Plan::Cancel ? Decision::Cancel
                      : plan == Plan::Swap ? Decision::Swap
                      : plan == Plan::Hide ? Decision::Hide
                                           : Decision::Run;
    }
    if (plan == Plan::Cancel) return SG::Verdict::Cancel;
    if (plan == Plan::Swap) {
        R::FName mv{};
        // Held but not listed under its name: the body would look up a name no list holds, so it does not run.
        if (!store::NameOf(row.id, mv) || !store::Enlist(row.id, list) || !PP::WriteFilename(c.object, mv)) {
            if (record) entry->last = Decision::Cancel;
            return SG::Verdict::Cancel;
        }
    }
    g_frames.push_back(FrameFor(plan, f));   // every watched body that runs has its frame, so a nested one pops its own
    return SG::Verdict::Run;
}

void OnPost(const SG::Call& c) {
    Frame f;
    const bool found = Unwind(g_frames, c.object, f, [](const Frame& stale) {
        if (stale.swapped) PP::WriteFilename(stale.obj, stale.host);   // its POST never came: the host's name goes back
        if (g_staleSaid) return;
        g_staleSaid = true;
        UE_LOGW("custom_picture: a watched paint's POST never came -- its frame was dropped and its name put back");
    });
    if (!found) return;   // no frame of this object's: the paint was cancelled, or its PRE ran with the gate off
    switch (PostOf(f)) {
    case Post::Restore: PP::WriteFilename(f.obj, f.host); break;
    case Post::Default: WriteDefault(f.obj, f.piece); break;
    case Post::Nothing: break;
    }
}

// A piece died: it shows nothing of the host's any more. The drain lags the engine, so the address may be its successor's already:
// the event acts only for the index the piece was entered under, and only when that slot no longer holds the piece's own class live.
void OnDeleted(void*, void* obj, void* cls, int32_t index) {
    if (g_index.empty()) return;
    const auto it = g_index.find(obj);
    if (it == g_index.end() || it->second.index != index || !OI::IsDeadTenant(obj, index, cls)) return;
    Drop(it);
}

void EnsureInstalled() {
    if (g_installed) return;
    g_installed = true;
    store::SetReferencedProbe(&ReferencedIds);
    if (!OI::AddListener(OI::Listener{nullptr, nullptr, &OnDeleted}))
        UE_LOGE("custom_picture: the object index refused the gate's delete listener -- a dead piece's entry is not dropped");
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::WatchName(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i), &OnPre, &OnPost))
            UE_LOGE("custom_picture: the watch on piece %zu's paint was refused -- its picture is not gated on this client", i);
}

void SettleWatches() {
    if (g_settled) return;
    g_settled = true;
    int live = 0;
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (SG::NameWatchLive(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i))) ++live;
    UE_LOGI("custom_picture: %d of %zu paint watches are live (poster, held poster, rug, held rug, flag, frame)", live,
            PP::kPieceCount);
}

}  // namespace

void ReferencedIds(IdSet& into) {
    names::Row row;
    for (const auto& kv : g_index)
        if (names::Find(kv.second.list, kv.second.name, row)) into.insert(row.id);
}

size_t Indexed() { return g_index.size(); }

void Note(void* piece, int kind, names::List list, const std::wstring& name, int32_t index) {
    Entry& e = g_index[piece];
    e.piece = static_cast<PP::Piece>(kind);
    e.list = list;
    e.name = name;
    e.index = index;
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

bool NameOf(void* piece, std::wstring& out) {
    const auto it = g_index.find(piece);
    if (it == g_index.end()) return false;
    out = it->second.name;
    return true;
}

Decision LastDecisionOf(void* piece) {
    const auto it = g_index.find(piece);
    return it == g_index.end() ? Decision::None : it->second.last;
}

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
    g_default.clear();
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
    const auto refs = [](const Id& id) {
        IdSet set;
        ReferencedIds(set);
        return set.count(id) != 0;
    };
    check(!refs(a.id), "with no piece indexed no id is referenced");
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"A.PNG");
    Note(&two, static_cast<int>(PP::Piece::Flag), names::List::Flags, L"a.png");
    check(Indexed() == 2 && refs(a.id), "a piece naming a row's (list, name) references its id, whatever the case");
    Forget(&one);
    check(!refs(a.id) && Indexed() == 1, "a piece that died references nothing: a flag's name is another list's");
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"a.png");
    OnLanded(a.id);
    OnLanded(a.id);
    check(RepaintsQueued() == 1, "a landed picture queues each piece that shows it once");
    RepaintAll();
    check(RepaintsQueued() == 2, "a policy change queues every indexed piece once");
    OnWorldChange();
    names::Clear();
    check(Indexed() == 0 && RepaintsQueued() == 0, "a world change empties the index and its queue");

    // The paint's decision, over every combination of what PRE knows.
    Seen shown;
    shown.acts = shown.mayShow = shown.held = true;
    check(Decide(shown) == Plan::Swap && PostOf(FrameFor(Plan::Swap, Frame{})) == Post::Restore,
          "a held picture that may show is swapped in, and POST puts the host's name back");
    Seen unheld = shown;
    unheld.held = false;
    check(Decide(unheld) == Plan::Cancel, "a picture not held (unknown, wanted, refused, evicted) is cancelled: its body never runs");
    Seen hidden = shown;
    hidden.mayShow = false;
    Seen blank = shown;
    blank.unnamed = true;
    check(Decide(hidden) == Plan::Hide && Decide(blank) == Plan::Hide && PostOf(FrameFor(Plan::Hide, Frame{})) == Post::Default,
          "a piece the policy hides, or one that names none, shows the class default");
    Seen nested = shown;
    nested.nestedMv = true;
    Seen plain;
    check(Decide(nested) == Plan::Pass && Decide(plain) == Plan::Pass && PostOf(FrameFor(Plan::Pass, Frame{})) == Post::Nothing,
          "a nested paint of an mv_ name, and a piece that is not a custom one, run untouched");
    bool restores = true, defaultsOnlyHidden = true, cancelsWrite = false;
    for (unsigned bits = 0; bits < 32; ++bits) {
        Seen s;
        s.acts = (bits & 1) != 0;
        s.nestedMv = (bits & 2) != 0;
        s.unnamed = (bits & 4) != 0;
        s.mayShow = (bits & 8) != 0;
        s.held = (bits & 16) != 0;
        const Plan plan = Decide(s);
        const Frame frame = FrameFor(plan, Frame{});
        if (frame.swapped && PostOf(frame) != Post::Restore) restores = false;
        if (PostOf(frame) == Post::Default && plan != Plan::Hide) defaultsOnlyHidden = false;
        if (plan == Plan::Cancel && PostOf(frame) != Post::Nothing) cancelsWrite = true;
    }
    check(restores, "every swapped frame is restored at POST, on every combination");
    check(defaultsOnlyHidden && !cancelsWrite, "the default is written only for a hide, and a cancelled paint writes nothing");

    // POST finds its own frame; the frames above it are ones whose POST never came.
    int pa = 0, pb = 0, pc = 0;
    Frame fa, fb, fc;
    fa.obj = &pa;
    fa.swapped = fa.acts = true;
    fb.obj = &pb;
    fc.obj = &pa;   // a nested paint of the same object
    std::vector<Frame> frames = {fa, fb, fc};
    int staleCount = 0;
    Frame out;
    check(Unwind(frames, &pa, out, [&](const Frame&) { ++staleCount; }) && out.obj == &pa && !out.swapped && staleCount == 0 && frames.size() == 2,
          "a nested paint of the same object pops its own frame, not the outer one");
    check(Unwind(frames, &pa, out, [&](const Frame&) { ++staleCount; }) && out.swapped && staleCount == 1 && frames.empty(),
          "the frames above a POST's own are dropped as stale, and its own is found");
    frames = {fb};
    check(!Unwind(frames, &pc, out, [&](const Frame&) { ++staleCount; }) && frames.size() == 1 && staleCount == 1,
          "a POST with no frame of its own pops nothing");

    // A delete event of another index than the piece was entered under is its successor's at the same address: the entry stays.
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"a.png", 3);
    OnDeleted(nullptr, &one, nullptr, 4);
    check(Indexed() == 1, "a delete event for another index than the piece's own leaves its entry");
    // The piece's own death: its index, a slot the object array does not hold.
    constexpr int32_t kGoneSlot = 0x7FFF0001;
    Note(&one, static_cast<int>(PP::Piece::Poster), names::List::Posters, L"a.png", kGoneSlot);
    OnDeleted(nullptr, &one, nullptr, kGoneSlot);
    check(Indexed() == 0, "a delete event for the piece's own index, with its slot dead, drops its entry");

    // With the store full, the last piece to let a held picture go wakes one that found no room, once.
    static int woken;
    woken = 0;
    g_room = Room{[] { return true; }, [](const Id&) { return true; }, [] { ++woken; }};
    names::Row b = a;
    b.name = L"b.png";
    b.id[0] = 2;
    names::Take(a);   // the table was cleared above
    names::Take(b);
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"a.png", kGoneSlot);
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"a.png", kGoneSlot);
    check(woken == 0, "a piece painted with the name it holds lets nothing go");
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"b.png", kGoneSlot);
    check(woken == 1, "a piece renamed lets the picture it named go");
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"", kGoneSlot);
    check(woken == 2, "a piece that names none any more lets its picture go");
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"a.png", kGoneSlot);
    Enter(&two, PP::Piece::Poster, names::List::Posters, L"a.png", kGoneSlot);
    OnDeleted(nullptr, &two, nullptr, kGoneSlot);
    check(woken == 2, "a piece that dies while another names its picture frees nothing");
    OnDeleted(nullptr, &one, nullptr, kGoneSlot);
    check(woken == 3, "the last piece of a picture dying lets it go");
    g_room.full = [] { return false; };
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"a.png", kGoneSlot);
    Enter(&one, PP::Piece::Poster, names::List::Posters, L"b.png", kGoneSlot);
    check(woken == 3, "with room in the store nothing waits, and nothing is woken");
    g_room = kStoreRoom;
    names::Clear();
    OnWorldChange();
}

}  // namespace coop::custom_picture::gate
