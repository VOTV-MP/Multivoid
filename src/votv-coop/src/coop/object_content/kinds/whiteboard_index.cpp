// coop/object_content/kinds/whiteboard_index.cpp -- the whiteboards of this world by their key (see whiteboard.h).
//
// A board is a prop_whiteboard_C with a child actor whiteboard_C (its drawing surface). The lane names a board by the hash
// of its prop's key, which the prop writes in its own init, after the object is listed: so the index keeps every listed
// prop and reads its key, its surface and its resolution when they are there. A birth, a makeRT of a surface and a move of
// the prop key index's version are the events that can make a board known; nothing is polled while every board is.
//
// What the net thread and the worker may read -- a board's facts, for the admit and the walk -- is a snapshot the game
// thread publishes under a mutex when a board becomes known.

#include "coop/object_content/kinds/whiteboard.h"
#include "whiteboard_detail.h"

#include "coop/object_content/content.h"  // OnObjectKnown: a held copy's wake
#include "coop/props/prop_key_index.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cwchar>
#include <mutex>
#include <vector>

namespace coop::object_content::whiteboard::impl {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace WB = ue_wrap::whiteboard_draw;

struct Board {
    void*                 rawProp = nullptr;   // as the listener named it, until it is held by a CachedObjRef
    R::SlotId             slot;                // rawProp's, taken at its listing
    ue_wrap::CachedObjRef prop;
    ue_wrap::CachedObjRef surface;
    bool                  held = false;        // `prop` is set
    Key                   key = 0;             // 0: the prop has no key yet
    int32_t               w = 0, h = 0;        // 0: makeRT has not run
    bool                  published = false;
    bool                  dupSaid = false;     // another board holds this key: said once, not at every re-read
};

std::vector<Board> g_boards;   // a few: the base's boards and what a player carries
std::vector<Key>   g_gone;     // keys of boards that died, for the lane
bool               g_dirty = true;
uint64_t           g_lastVersion = 0;
bool               g_listening = false;
bool               g_seeded = false;

// The classes, looked up again when the class set moves.
void*    g_propCls = nullptr;
void*    g_surfaceCls = nullptr;
uint64_t g_clsVersion = ~0ull;

std::mutex                          g_pubMu;
struct Pub { Key key; uint32_t w, h; };
std::vector<Pub>                    g_pub;

void RefreshClasses() {
    const uint64_t v = OI::ClassSetVersion();
    if (v == g_clsVersion && g_propCls) return;
    g_clsVersion = v;
    g_propCls = OI::ClassByName(L"prop_whiteboard_C");
    g_surfaceCls = OI::ClassByName(L"whiteboard_C");
}

// The board listed as this very object: an entry of a dead one at its address is a miss, as for a board not listed yet.
// Its death report takes the older entry, which stands first.
Board* ByRaw(void* prop) {
    for (Board& b : g_boards)
        if (b.rawProp == prop && R::IsSlotStill(prop, b.slot)) return &b;
    return nullptr;
}

void AddProp(void* prop) {
    if (!prop || ByRaw(prop)) return;
    Board b;
    b.rawProp = prop;
    b.slot = R::SlotOf(prop);
    g_boards.push_back(std::move(b));
    g_dirty = true;
}

void OnCreated(void*, void* obj, void* cls, int32_t) {
    if (cls && cls == g_propCls) AddProp(obj);
}

void OnDeleted(void*, void* obj, void*, int32_t) {
    // A death's object may be freed: only its pointer is compared.
    for (size_t i = 0; i < g_boards.size(); ++i) {
        Board& b = g_boards[i];
        if (b.rawProp != obj && b.surface.Raw() != obj) continue;
        // Only a published board owns its key in the lane's tables: an unpublished twin of one dying leaves the live one's state.
        if (b.published) {
            g_gone.push_back(b.key);
            std::lock_guard<std::mutex> lk(g_pubMu);
            g_pub.erase(std::remove_if(g_pub.begin(), g_pub.end(), [&](const Pub& p) { return p.key == b.key; }), g_pub.end());
        }
        g_boards.erase(g_boards.begin() + static_cast<std::ptrdiff_t>(i));
        return;
    }
}

void SeedOne(void*, void* obj, int32_t) { AddProp(obj); }

// Reads what a board has so far. True when it is fully known and published.
bool Resolve(Board& b) {
    if (!b.held) {
        if (!R::IsLiveAt(b.rawProp, b.slot)) return false;
        b.prop.Set(b.rawProp);
        b.held = true;
    }
    void* const prop = b.prop.Get();
    if (!prop) return false;
    if (b.key == 0) {
        const std::wstring claim = ue_wrap::device_screen::PropKey(L"wb_", prop);
        Key k = 0;
        if (!claim.empty() && ParseClaimKey(claim.c_str(), k)) b.key = k;
    }
    if (!b.surface.Get()) {
        if (void* const s = WB::SurfaceOf(prop)) b.surface.Set(s);
    }
    void* const surface = b.surface.Get();
    if (b.w == 0 && surface) {
        int32_t x = 0, y = 0;
        if (WB::ResolutionOf(surface, x, y) && x > 0 && y > 0) {
            b.w = x;
            b.h = y;
        }
    }
    const bool ready = b.key != 0 && surface && b.w > 0;
    if (ready && !b.published) {
        for (const Board& o : g_boards)
            if (&o != &b && o.published && o.key == b.key) {
                if (!b.dupSaid)
                    UE_LOGW("object_content: two whiteboards hold the key %016llx -- the second is not synced",
                            static_cast<unsigned long long>(b.key));
                b.dupSaid = true;
                return false;
            }
        b.published = true;
        std::lock_guard<std::mutex> lk(g_pubMu);
        g_pub.push_back(Pub{b.key, static_cast<uint32_t>(b.w), static_cast<uint32_t>(b.h)});
        UE_LOGI("object_content: whiteboard %016llx known (%d x %d)", static_cast<unsigned long long>(b.key), b.w, b.h);
        NoteReachStale();   // the host's view of who stands near it is read at the next tick
        // A copy held for this board, which had no listed object under its key, can land now.
        coop::object_content::OnObjectKnown(kKind, b.key);
    }
    return ready;
}

bool AllKnown() {
    for (const Board& b : g_boards)
        if (!b.published) return false;
    return true;
}

// Reads every board that is not known yet; a board that did not survive its listing is dropped.
void ReadUnknown() {
    for (size_t i = 0; i < g_boards.size();) {
        Board& b = g_boards[i];
        if (b.published) {
            ++i;
            continue;
        }
        if (!b.held && !R::IsLiveAt(b.rawProp, b.slot)) {
            g_boards.erase(g_boards.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        Resolve(b);
        ++i;
    }
}

Board* BySurface(void* surface) {
    for (Board& b : g_boards)
        if (surface && b.surface.Raw() == surface && R::IsSlotStill(surface, b.surface.Slot())) return &b;
    void* const parent = surface ? ue_wrap::engine::ParentActorOf(surface) : nullptr;
    if (Board* const b = parent ? ByRaw(parent) : nullptr) return b;
    return nullptr;
}

}  // namespace

bool ClaimKeyOf(Key key, wchar_t* out, size_t cap) {
    return out && cap >= kClaimKeyCap && swprintf_s(out, cap, L"wb_%016llx", static_cast<unsigned long long>(key)) > 0;
}

bool ParseClaimKey(const wchar_t* claimKey, Key& key) {
    if (!claimKey || claimKey[0] != L'w' || claimKey[1] != L'b' || claimKey[2] != L'_') return false;
    Key v = 0;
    for (int i = 3; i < 19; ++i) {
        const wchar_t c = claimKey[i];
        const int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1;
        if (d < 0) return false;
        v = (v << 4) | static_cast<Key>(d);
    }
    if (claimKey[19] != L'\0') return false;
    key = v;
    return true;
}

void IndexTick() {
    RefreshClasses();
    if (!g_listening) {
        g_listening = OI::AddListener(OI::Listener{nullptr, &OnCreated, &OnDeleted});
        static bool sRefusalSaid = false;
        if (!g_listening && !sRefusalSaid) {
            sRefusalSaid = true;
            UE_LOGE("whiteboard_index: the object index refused the listener (a drain was running); the next tick retries");
        }
    }
    // The listener hears births from its registration on; boards listed before it are read once, when the class is there.
    if (g_listening && !g_seeded && g_propCls) {
        OI::ForEachInstance(g_propCls, &SeedOne, nullptr);
        g_seeded = true;
    }
    if (g_boards.empty() || (AllKnown() && !g_dirty)) return;
    // A key is written in the prop's own init, with no event of ours: the key index's version moves when a prop is keyed.
    const uint64_t version = coop::prop_key_index::Version();
    if (!g_dirty && version == g_lastVersion) return;
    g_lastVersion = version;
    g_dirty = false;
    ReadUnknown();
}

void NoteMadeRt(void* surface) {
    if (Board* const b = BySurface(surface)) {
        if (!b->surface.Get() && R::IsLive(surface)) b->surface.Set(surface);
        g_dirty = true;
    }
}

bool KeyOfSurface(void* surface, Key& out) {
    Board* const b = BySurface(surface);
    if (!b) return false;
    if (b->key == 0 || !b->published) Resolve(*b);
    if (b->key == 0) return false;
    out = b->key;
    return true;
}

void* SurfaceOfKey(Key key) {
    for (int pass = 0; pass < 2; ++pass) {
        for (Board& b : g_boards)
            if (b.published && b.key == key) return b.surface.Get();
        if (pass == 0) ReadUnknown();   // a key asked for is one this peer may not have read yet
    }
    return nullptr;
}

bool FactsOf(Key key, ObjectFacts& out) {
    std::lock_guard<std::mutex> lk(g_pubMu);
    for (const Pub& p : g_pub) {
        if (p.key != key) continue;
        // A PNG of 8-bit RGBA, w x h, is at most (w * 4 + 1) * h bytes of rows (each row a filter byte and four bytes a
        // pixel, stored) plus the signature, IHDR, IEND and chunk headers; the sheet's hard ceiling is 2 MiB.
        const uint64_t bound = (static_cast<uint64_t>(p.w) * 4u + 1u) * p.h + kFramingBytes;
        out.width = p.w;
        out.height = p.h;
        out.boundBytes = static_cast<uint32_t>(std::min<uint64_t>(bound, kCeilingBytes));
        return true;
    }
    return false;
}

bool OwnsClass(void* cls) {
    RefreshClasses();
    return cls && (cls == g_propCls || cls == g_surfaceCls);
}

void PublishedProps(std::vector<std::pair<Key, void*>>& out) {
    for (const Board& b : g_boards)
        if (b.published && b.prop.Get()) out.emplace_back(b.key, b.prop.Get());
}

bool TakeGone(Key& out) {
    if (g_gone.empty()) return false;
    out = g_gone.back();
    g_gone.pop_back();
    return true;
}

}  // namespace coop::object_content::whiteboard::impl
