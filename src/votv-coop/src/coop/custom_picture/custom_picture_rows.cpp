// coop/custom_picture/custom_picture_rows.cpp -- the host's picture table, as a client holds it (PictureId; see
// coop/custom_picture/custom_picture.h). Moved out of custom_picture_names.cpp, which keeps a piece's picture NAME.
//
// A row says that the host shows the picture of `id` under `name` in `list`. The table is the client's map from what a piece
// names to what to ask for: it is filled by the host alone (a client's row is refused at the host's receive edge and at the
// dispatcher), holds at most kMaxRows rows, and goes at a world change. A row of a (list, name) held already replaces it, so
// a host that reloaded its files and re-sent the row moves the pieces to the new id. Two rows whose ids share their first 8
// bytes are never both held: the stream's key and the `mv_` name are those 8 bytes (SHEET D2, K8).

#include "coop/custom_picture/custom_picture.h"
#include "custom_picture_detail.h"

#include "coop/content_policy/offer.h"     // NoteOffered
#include "coop/net/bulk/picture_encode.h"  // kEncodeMaxBytes
#include "coop/net/protocol.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::custom_picture {

namespace {
using coop::net::PictureIdPayload;

std::vector<names::Row> g_rows;   // game thread

wchar_t Lower(wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c; }

bool SameName(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (Lower(a[i]) != Lower(b[i])) return false;
    return true;
}

bool EndsPng(const std::wstring& n) {
    static const wchar_t kExt[] = L".png";
    if (n.size() < 4) return false;
    for (size_t i = 0; i < 4; ++i)
        if (Lower(n[n.size() - 4 + i]) != kExt[i]) return false;
    return true;
}

names::Row* FindRow(names::List list, const std::wstring& name) {
    for (names::Row& r : g_rows)
        if (r.list == list && SameName(r.name, name)) return &r;
    return nullptr;
}

// The host names a picture: asked of it when the store neither holds the id nor has it collide. A held one is still told to
// the file module, which lists it with the rest.
void Announce(const names::Row& row) {
    switch (store::StandingOf(row.id)) {
    case store::Standing::Free: coop::content_fetch::Announced(kFileKind, row.id, row.bytes); break;
    case store::Standing::Held: coop::content_fetch::Named(kFileKind, row.id, row.bytes); break;
    case store::Standing::Collides:
        NoteRefusal(0, "a picture whose id shares its first 8 bytes with one this client holds");
        break;
    }
}

// The table no longer names `id`: it is not wanted if it was waiting to be asked, and a held one became evictable.
void Unname(const Id& id) {
    if (names::IdListed(id)) return;
    coop::content_fetch::Forget(kFileKind, id);
    if (store::Has(id)) coop::content_fetch::RoomCame(kFileKind);
}
}  // namespace

namespace names {

bool Decode(const PictureIdPayload& p, Row& out) {
    if (p.list >= ue_wrap::main_gamemode_pictures::kListCount) return false;
    if (p.bytes == 0 || p.bytes > coop::net::bulk::kEncodeMaxBytes) return false;
    size_t len = 0;
    while (len < coop::net::kPictureNameMax && p.name[len] != 0) ++len;
    if (len == 0) return false;
    for (size_t i = len; i < coop::net::kPictureNameMax; ++i)
        if (p.name[i] != 0) return false;   // the padding is zero to the end: one spelling of a name
    std::wstring name;
    for (size_t i = 0; i < len; ++i) {
        const uint16_t c = p.name[i];
        if (c < 32 || c > 126 || c == L'\\' || c == L'/' || c == L':') return false;
        if (c == L'.' && i + 1 < len && p.name[i + 1] == L'.') return false;
        name.push_back(static_cast<wchar_t>(c));
    }
    if (!EndsPng(name)) return false;
    out.list = static_cast<List>(p.list);
    out.name = std::move(name);
    std::copy(p.id, p.id + kIdBytes, out.id.begin());
    out.bytes = p.bytes;
    return true;
}

Took Take(const Row& row, Id* replaced, ReferencedFn referenced, Id* evicted) {
    Row* const same = FindRow(row.list, row.name);
    // Another row's id may not share this id's first 8 bytes unless it is this id.
    for (const Row& other : g_rows) {
        if (&other == same) continue;
        if (other.id != row.id && PrefixOf(other.id) == PrefixOf(row.id)) return Took::Collides;
    }
    if (same) {
        if (same->id == row.id && same->bytes == row.bytes) return Took::Same;
        if (replaced) *replaced = same->id;
        same->id = row.id;
        same->bytes = row.bytes;
        return Took::Replaced;
    }
    if (g_rows.size() >= kMaxRows) {
        // A long session names more pictures than the table holds: the oldest row no piece references makes room.
        if (!referenced) return Took::Full;
        IdSet used;
        referenced(used);
        for (auto it = g_rows.begin(); it != g_rows.end(); ++it) {
            if (used.count(it->id) != 0) continue;
            if (evicted) *evicted = it->id;
            g_rows.erase(it);
            g_rows.push_back(row);
            return Took::Evicted;
        }
        return Took::Full;
    }
    g_rows.push_back(row);
    return Took::Added;
}

bool Find(List list, const std::wstring& name, Row& out) {
    const Row* const r = FindRow(list, name);
    if (!r) return false;
    out = *r;
    return true;
}

bool FindByPrefix(List list, Key prefix, Row& out) {
    for (const Row& r : g_rows) {
        if (r.list != list || PrefixOf(r.id) != prefix) continue;
        out = r;
        return true;
    }
    return false;
}

bool ParseMvName(const std::wstring& name, Key& prefix) {
    if (name.size() != 19 || name.compare(0, 3, L"mv_") != 0) return false;
    Key value = 0;
    for (size_t i = 3; i < name.size(); ++i) {
        const wchar_t c = name[i];
        int digit = -1;
        if (c >= L'0' && c <= L'9') digit = c - L'0';
        else if (c >= L'a' && c <= L'f') digit = c - L'a' + 10;
        else if (c >= L'A' && c <= L'F') digit = c - L'A' + 10;
        if (digit < 0) return false;
        value = (value << 4) | static_cast<Key>(digit);
    }
    prefix = value;
    return true;
}

void IdsNamed(const std::wstring& name, IdSet& into) {
    for (const Row& r : g_rows)
        if (SameName(r.name, name)) into.insert(r.id);
}

bool IdListed(const Id& id) {
    for (const Row& r : g_rows)
        if (r.id == id) return true;
    return false;
}

const std::vector<Row>& Rows() { return g_rows; }

size_t Count() { return g_rows.size(); }

void Clear() { g_rows.clear(); }

namespace {

PictureIdPayload SelfPayload(const char* name, uint8_t list, uint8_t idByte, uint32_t bytes = 1000) {
    PictureIdPayload p{};
    p.list = list;
    for (size_t i = 0; name[i] != 0 && i < coop::net::kPictureNameMax; ++i) p.name[i] = static_cast<uint8_t>(name[i]);
    p.id[0] = idByte;
    p.id[7] = 0x11;
    p.bytes = bytes;
    return p;
}

Id   g_selfFree{};                  // the one id the probe says no piece references
bool g_selfAllReferenced = false;   // true: the probe says every id is referenced

void SelfFreeProbe(IdSet& into) {
    for (const Row& r : g_rows)
        if (g_selfAllReferenced || r.id != g_selfFree) into.insert(r.id);
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    const std::vector<Row> saved = g_rows;
    g_rows.clear();
    Row r;
    check(Decode(SelfPayload("a.png", 0, 1), r) && r.name == L"a.png" && r.list == List::Posters && r.bytes == 1000,
          "a row of a name ending .png in a list of the seven is read");
    check(Decode(SelfPayload("Photo.PNG", 6, 1), r) && r.list == List::PicsT, "the extension is read without regard to case, and the seventh list is a list");
    check(!Decode(SelfPayload("a.png", 7, 1), r), "a list past the seventh is refused");
    check(!Decode(SelfPayload("", 0, 1), r), "a name of no units is refused");
    check(!Decode(SelfPayload("a.jpg", 0, 1), r) && !Decode(SelfPayload("a.png.txt", 0, 1), r), "a name not ending .png is refused");
    check(!Decode(SelfPayload("a\\b.png", 0, 1), r) && !Decode(SelfPayload("a/b.png", 0, 1), r) && !Decode(SelfPayload("c:a.png", 0, 1), r),
          "a name with a backslash, a slash or a colon is refused");
    check(!Decode(SelfPayload("a..png", 0, 1), r) && !Decode(SelfPayload("..a.png", 0, 1), r), "a name with two dots in a row is refused");
    check(!Decode(SelfPayload("a\tb.png", 0, 1), r), "a name with a control unit is refused");
    PictureIdPayload hole = SelfPayload("a.png", 0, 1);
    hole.name[20] = L'x';
    check(!Decode(hole, r), "a name with a unit after its padding began is refused: one spelling of a name");
    PictureIdPayload sixty = SelfPayload("", 0, 1);
    for (size_t i = 0; i < 56; ++i) sixty.name[i] = L'a';
    sixty.name[56] = L'.';
    sixty.name[57] = L'p';
    sixty.name[58] = L'n';
    sixty.name[59] = L'g';
    check(Decode(sixty, r) && r.name.size() == 60, "a name of all sixty units is read");
    check(!Decode(SelfPayload("a.png", 0, 1, 0), r) && !Decode(SelfPayload("a.png", 0, 1, 1900001), r) && Decode(SelfPayload("a.png", 0, 1, 1900000), r),
          "a size of 0 or over what the host sends is refused");

    Row a, b;
    Decode(SelfPayload("a.png", 0, 1), a);
    Decode(SelfPayload("b.png", 0, 2), b);
    check(Take(a) == Took::Added && Take(b) == Took::Added && Count() == 2, "two rows are held");
    check(Take(a) == Took::Same && Count() == 2, "the same row again changes nothing");
    Row a2 = a;
    a2.id[0] = 9;
    check(Take(a2) == Took::Replaced && Count() == 2 && Rows()[0].id[0] == 9, "a row of a held (list, name) with another id replaces it");
    Row shout;
    Decode(SelfPayload("A.PNG", 0, 9), shout);
    check(Take(shout) == Took::Same && Count() == 2, "a name is the same name without regard to case");
    Row other;
    Decode(SelfPayload("a.png", 1, 5), other);
    check(Take(other) == Took::Added && Count() == 3, "the same name in another list is another row");
    Row twin;
    Decode(SelfPayload("c.png", 0, 2), twin);   // b's first 8 bytes
    twin.id[31] = 7;
    check(Take(twin) == Took::Collides && Count() == 3, "a row whose id shares its first 8 bytes with another id is refused");
    Row sameId;
    Decode(SelfPayload("d.png", 0, 2), sameId);   // b's whole id under another name
    check(Take(sameId) == Took::Added && Count() == 4, "a row of an id held under another name is no collision");
    Row at;
    check(Find(List::Posters, L"B.png", at) && at.id[0] == 2 && !Find(List::Rugs, L"b.png", at), "a row is found by its list and its name");
    // A picture a client lists as `mv_<16 hex>` is the host's row by the first 8 bytes of its id.
    Key prefix = 0;
    check(ParseMvName(L"mv_0900000000000011", prefix) && prefix == PrefixOf(a2.id), "an mv_ name is 16 hex digits of an id's first 8 bytes");
    check(!ParseMvName(L"mv_01000000000000", prefix) && !ParseMvName(L"mv_010000000000001g", prefix) &&
              !ParseMvName(L"mx_0100000000000011", prefix) && !ParseMvName(L"a.png", prefix),
          "a name that is not mv_ and 16 hex digits is the client's own file");
    check(FindByPrefix(List::Posters, PrefixOf(a2.id), at) && at.name == L"a.png" && !FindByPrefix(List::Rugs, PrefixOf(a2.id), at) &&
              !FindByPrefix(List::Posters, 12345, at),
          "the host's name for an mv_ picture is found by the list and the prefix");
    g_rows.clear();
    for (size_t i = 0; i < kMaxRows; ++i) {
        Row f;
        Decode(SelfPayload("f.png", 0, 1), f);
        f.name = std::to_wstring(i) + L".png";
        f.id = Id{};
        f.id[0] = static_cast<uint8_t>(i);
        f.id[1] = static_cast<uint8_t>(i >> 8);
        f.id[2] = 0x55;
        if (Take(f) != Took::Added) {
            check(false, "the table holds kMaxRows rows");
            break;
        }
    }
    Row past;
    Decode(SelfPayload("past.png", 0, 1), past);
    past.id[2] = 0x66;
    Row replace = Rows()[3];
    replace.bytes += 1;
    check(Count() == kMaxRows && Take(past) == Took::Full && Take(replace) == Took::Replaced && Count() == kMaxRows,
          "a row past the cap is refused, and a row replacing one is not past it");
    // A full table makes room by dropping the oldest row no piece references; with every row referenced the new one is refused.
    const Id first = Rows()[0].id;
    g_selfFree = first;
    g_selfAllReferenced = false;
    Id dropped{};
    check(Take(past, nullptr, &SelfFreeProbe, &dropped) == Took::Evicted && dropped == first && Count() == kMaxRows &&
              !IdListed(first) && Rows().back().name == past.name,
          "a 257th row takes the place of the oldest row no piece references");
    Row past2;
    Decode(SelfPayload("past2.png", 0, 1), past2);
    past2.id[2] = 0x67;
    g_selfAllReferenced = true;
    check(Take(past2, nullptr, &SelfFreeProbe, &dropped) == Took::Full && Count() == kMaxRows,
          "with every row referenced the 257th is refused, and nothing is dropped");
    Clear();
    check(Count() == 0, "a world change empties the table");
    g_rows = saved;
}

}  // namespace names

void Referenced(IdSet& into) {
    gate::ReferencedIds(into);
    HeldReferenced(into);   // a name held for a copy not bound yet is a reference too: its host key is live
}

// One row off the wire, on a client: shape, then the table's rules. A refusal is tallied; the rest is the lane's.
void OnPictureId(const PictureIdPayload& p) {
    names::Row row;
    if (!names::Decode(p, row)) {
        NoteRefusal(0, "a picture table row of a shape the rules refuse (its list, name or size)");
        return;
    }
    Id old{}, gone{};
    const names::Took took = names::Take(row, &old, &Referenced, &gone);
    if (took == names::Took::Replaced && old != row.id) Unname(old);
    if (took == names::Took::Evicted) Unname(gone);
    switch (took) {
    case names::Took::Replaced:
    case names::Took::Evicted:
    case names::Took::Added:
        UE_LOGI("custom_picture: the host's table now holds '%s' (list %u, %u bytes)", ue_wrap::log::Text(row.name).c_str(),
                static_cast<unsigned>(row.list), row.bytes);
        Announce(row);
        coop::content_policy::offer::NoteOffered(coop::content_policy::Kind::Pictures);
        // A picture already held under another name (the same bytes, one id) never lands again, so the pieces that painted before
        // this row came, and kept their material (the gate's Cancel), are repainted now.
        if (store::Has(row.id)) gate::OnLanded(row.id);
        break;
    case names::Took::Same: Announce(row); break;   // named again: a denied ask opens
    case names::Took::Full: NoteRefusal(0, "a picture table row past the most a client holds, every one referenced by a piece"); break;
    case names::Took::Collides: NoteRefusal(0, "a picture table row whose id shares its first 8 bytes with another row's"); break;
    }
    static const char* const kTook[] = {"added", "replaced", "evicted", "same", "full", "collides"};
    dev::Emit(dev::Event::Row, kTook[static_cast<size_t>(took)]);
}

}  // namespace coop::custom_picture
