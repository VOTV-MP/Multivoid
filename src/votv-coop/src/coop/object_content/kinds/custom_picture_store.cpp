// coop/object_content/kinds/custom_picture_store.cpp -- the textures a client holds for the host's custom pictures (see
// coop/object_content/kinds/custom_picture.h): rooted against collection for as long as they are held, listed in the game
// mode's picture lists under `mv_<16 hex of the id>`, and re-listed after the game's own refresh clears the lists.
//
// A held texture is the picture of one id. At most kMaxHeld are held (4 MiB each at the largest side); when one more is wanted
// the oldest that no piece references goes, off the lists first and then unrooted, and when every one is referenced the new id
// is not held (it stays named: a later paint asks again). One whose name or root could not be made, or whose name another held
// id has, is not held at all; coop/content_fetch refuses it for the connection.
//
// The root is ue_wrap::GcPin, held BY VALUE in each entry: erasing the entry unroots the texture whatever path erased it.

#include "custom_picture_detail.h"

#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace coop::object_content::custom_picture::store {
namespace {

namespace MGP = ue_wrap::main_gamemode_pictures;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

// The tag of the importAssets watch ('CPST').
constexpr int kTag = 0x43505354;

struct Held {
    Id          id{};
    ue_wrap::GcPin pin;
    void*       texture = nullptr;
    R::FName    name{};
    uint8_t     lists = 0;   // bit i: the list MGP::List(i) holds this entry
};

std::vector<Held> g_held;     // oldest first
ReferencedFn      g_referenced = nullptr;
bool              g_watchTried = false;

Held* Find(const Id& id) {
    for (Held& h : g_held)
        if (h.id == id) return &h;
    return nullptr;
}

// The name a client lists the picture under: "mv_" and the 16 hex digits of the id's first 8 bytes.
std::wstring NameText(const Id& id) {
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring s = L"mv_";
    const Key prefix = PrefixOf(id);
    for (int shift = 60; shift >= 0; shift -= 4) s += kHex[(prefix >> shift) & 0xF];
    return s;
}

// What making room for one more entry did.
enum class Room : uint8_t { Roomy, Evicted, Full };

// Pure. With kMaxHeld held, the oldest entry no piece references is moved into `evicted` and erased; with every one
// referenced nothing changes. With no probe set nothing can be known unreferenced, so nothing is evicted (fail closed).
Room MakeRoom(std::vector<Held>& held, ReferencedFn referenced, Held& evicted) {
    if (held.size() < kMaxHeld) return Room::Roomy;
    if (!referenced) return Room::Full;
    IdSet used;
    referenced(used);
    for (auto it = held.begin(); it != held.end(); ++it) {
        if (used.count(it->id) != 0) continue;
        evicted = std::move(*it);
        held.erase(it);
        return Room::Evicted;
    }
    return Room::Full;
}

// Pure. `id` against the held entries: the very id first, then another with its first 8 bytes.
Standing Stand(const std::vector<Held>& held, const Id& id) {
    for (const Held& h : held)
        if (h.id == id) return Standing::Held;
    const Key prefix = PrefixOf(id);
    for (const Held& h : held)
        if (PrefixOf(h.id) == prefix) return Standing::Collides;
    return Standing::Free;
}

// An evicted entry goes off every list it was on; its pin releases when the entry is destroyed.
void TakeOffLists(const Held& h) {
    for (size_t i = 0; i < MGP::kListCount; ++i)
        if ((h.lists & (1u << i)) != 0) MGP::Remove(static_cast<MGP::List>(i), h.name);
}

// POST of mainGamemode_C::importAssets: the game cleared every list and refilled it from the player's own folders, which
// dropped every entry this store appended. A piece painted from now on finds its `mv_` name again.
void OnImportAssetsPost(const SG::Call&) {
    if (red::ReappendOff()) return;   // picture_red_reappend_off, the red of the clientrefresh arm: nothing is listed again
    int relisted = 0, failed = 0;
    for (const Held& h : g_held) {
        for (size_t i = 0; i < MGP::kListCount; ++i) {
            if ((h.lists & (1u << i)) == 0) continue;
            const MGP::List list = static_cast<MGP::List>(i);
            if (MGP::FindName(list, h.name) >= 0) continue;
            if (MGP::Append(list, h.texture, h.name)) ++relisted;
            else ++failed;
        }
    }
    if (relisted != 0 || failed != 0)
        UE_LOGI("custom_picture: importAssets cleared the lists; %d entries listed again, %d could not be", relisted, failed);
}

// Every entry goes off the lists first (they hold a raw pointer the collector does not follow) and then its root is let go,
// by the entry's destruction.
void DropAllOf(std::vector<Held>& held) {
    for (const Held& h : held) TakeOffLists(h);
    held.clear();
}

void EnsureWatch() {
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (SG::WatchName(MGP::ImportAssetsRow(), kTag, nullptr, &OnImportAssetsPost))
        UE_LOGI("custom_picture: the watch on importAssets is registered");
    else
        UE_LOGE("custom_picture: the watch on importAssets was refused -- a refresh of the picture lists drops every picture");
}

}  // namespace

Took Take(const Id& id, void* texture) {
    if (Find(id)) return Took::Present;
    if (Stand(g_held, id) == Standing::Collides) {
        UE_LOGW("custom_picture: a picture shares its name with another the host named -- not held");
        return Took::Failed;
    }
    Held entry;
    entry.id = id;
    entry.texture = texture;
    entry.name = ue_wrap::fname_utils::StringToFName(NameText(id));
    if (entry.name.ComparisonIndex == 0 || !entry.pin.Pin(texture)) {
        UE_LOGW("custom_picture: a picture could not be held (its name or its root did not resolve)");
        return Took::Failed;
    }
    Held evicted;
    const Room room = MakeRoom(g_held, g_referenced, evicted);
    if (room == Room::Full) {
        // Transient: a piece that dies or repaints frees a place, and the ask's entry waits for it (RoomCame); a decode failure
        // or a prefix collision is permanent, this is not.
        UE_LOGW("custom_picture: all %u pictures held are shown by a piece -- a new one is not held until a piece lets one go",
                static_cast<unsigned>(kMaxHeld));
        return Took::Full;   // `entry` goes out of scope: its pin releases
    }
    bool evictedReferenced = false;
    if (room == Room::Evicted) {
        if (g_drillArmed) {   // the probe's answer for the dropped id, which the drill's event carries (custom_picture_dev.h)
            IdSet used;
            g_referenced(used);
            evictedReferenced = used.count(evicted.id) != 0;
        }
        TakeOffLists(evicted);   // `evicted` goes out of scope: its pin releases
    }
    g_held.push_back(std::move(entry));
    EnsureWatch();
    for (const names::Row& r : names::Rows())   // listed in every list a row of it names, the moment it is held (SHEET D6)
        if (r.id == id) Enlist(id, r.list);
    if (room == Room::Evicted) dev::Evicted(evicted.id, evictedReferenced);
    return Took::Held;
}

bool Has(const Id& id) { return Find(id) != nullptr; }

void* TextureOf(const Id& id) {
    const Held* const h = Find(id);
    return h ? h->texture : nullptr;
}

bool NameOf(const Id& id, R::FName& out) {
    const Held* const h = Find(id);
    if (!h) return false;
    out = h->name;
    return true;
}

Standing StandingOf(const Id& id) { return Stand(g_held, id); }

bool Enlist(const Id& id, MGP::List list) {
    Held* const h = Find(id);
    if (!h) return false;
    if (MGP::FindName(list, h->name) < 0 && !MGP::Append(list, h->texture, h->name)) return false;
    h->lists |= static_cast<uint8_t>(1u << static_cast<size_t>(list));
    return true;
}

void SetReferencedProbe(ReferencedFn fn) { g_referenced = fn; }

size_t HeldCount() { return g_held.size(); }

void Clear() { g_held.clear(); }

void DropAll() { DropAllOf(g_held); }

// ---- the boot selftest: the rules of eviction and of standing, on entries that hold no engine object ----

namespace {

std::vector<Id> g_selfReferenced;

Id SelfId(size_t n);

void SelfReferenced(IdSet& into) { into.insert(g_selfReferenced.begin(), g_selfReferenced.end()); }

Id SelfId(size_t n) {
    Id id{};
    id[0] = static_cast<uint8_t>(n);
    id[1] = static_cast<uint8_t>(n >> 8);
    return id;
}

std::vector<Held> SelfFull() {
    std::vector<Held> v;
    for (size_t i = 0; i < kMaxHeld; ++i) {
        Held h;
        h.id = SelfId(i);
        v.push_back(std::move(h));
    }
    return v;
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    Held out;
    std::vector<Held> v = SelfFull();
    g_selfReferenced.clear();
    v.pop_back();
    check(MakeRoom(v, &SelfReferenced, out) == Room::Roomy && v.size() == kMaxHeld - 1, "a store under its bound makes room for one more");

    v = SelfFull();
    check(MakeRoom(v, &SelfReferenced, out) == Room::Evicted && out.id == SelfId(0) && v.size() == kMaxHeld - 1 && v.front().id == SelfId(1),
          "a full store evicts the oldest id when none is referenced");

    v = SelfFull();
    g_selfReferenced = {SelfId(0), SelfId(1)};
    check(MakeRoom(v, &SelfReferenced, out) == Room::Evicted && out.id == SelfId(2) && v.size() == kMaxHeld - 1,
          "the oldest ids a piece references are passed over: the oldest unreferenced one goes");

    v = SelfFull();
    g_selfReferenced.clear();
    for (size_t i = 0; i < kMaxHeld; ++i) g_selfReferenced.push_back(SelfId(i));
    check(MakeRoom(v, &SelfReferenced, out) == Room::Full && v.size() == kMaxHeld && v.front().id == SelfId(0),
          "when every id is referenced the new one is refused and nothing is evicted");

    v = SelfFull();
    check(MakeRoom(v, nullptr, out) == Room::Full && v.size() == kMaxHeld && v.front().id == SelfId(0),
          "with no reference probe set nothing is evicted: the store fails closed");

    // An id stands against the held by its full id, and by the name its first 8 bytes make.
    v = SelfFull();
    Id twin = SelfId(3);
    twin[31] = 9;   // the same first 8 bytes, another id
    check(Stand(v, SelfId(3)) == Standing::Held && Stand(v, SelfId(700)) == Standing::Free,
          "an id held is Held, and one nothing names is Free");
    check(Stand(v, twin) == Standing::Collides, "an id whose first 8 bytes a held id has is a collision");

    // A policy that stops showing pictures drops every held id off the lists and unroots it; the ids are named again.
    v = SelfFull();
    DropAllOf(v);
    check(v.empty(), "dropping every held picture empties the store");
    check(Stand(v, SelfId(3)) == Standing::Free, "a dropped id is named again");
    DropAllOf(v);
    check(v.empty(), "dropping an empty store does nothing");

    check(NameText(SelfId(0x0102)).size() == 19 && NameText(SelfId(0x0102)).compare(0, 3, L"mv_") == 0 &&
              NameText(SelfId(0x0102)).compare(3, 4, L"0201") == 0,
          "a picture is listed as mv_ and the 16 hex digits of its id's first 8 bytes");
    g_selfReferenced.clear();
}

}  // namespace coop::object_content::custom_picture::store
