// ue_wrap/devices/photo_album.cpp -- see ue_wrap/devices/photo_album.h.

#include "ue_wrap/devices/photo_album.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::photo_album {
namespace {

namespace R = ue_wrap::reflection;
using field_io::TArrayView;

// An album past this many entries is a corrupt read, not an album.
constexpr int32_t kSaneEntries = 1 << 18;
constexpr int32_t kSaneBytes = 16 << 20;

// The entry struct holds its byte array and nothing else; a build where it holds more refuses every call.
constexpr int32_t kEntrySize = static_cast<int32_t>(sizeof(TArrayView));

R::InstanceOffset g_offBytes{L"photos"};         // saveSlot_C
R::InstanceOffset g_offPrinted{L"photos_phys"};  // saveSlot_C
R::InstanceOffset g_offTextures{L"photos"};      // mainGamemode_C
R::InstanceOffset g_offLaptop{L"laptop"};        // mainGamemode_C
R::InstanceOffset g_offIndex{L"index"};          // prop_photo_C

TArrayView* ArrayAt(void* obj, R::InstanceOffset& off) {
    const int32_t o = obj ? off.Of(obj) : -1;
    if (o < 0) return nullptr;
    auto* const v = reinterpret_cast<TArrayView*>(static_cast<uint8_t*>(obj) + o);
    if (v->num < 0 || v->num > kSaneEntries || (v->num > 0 && !v->data)) return nullptr;
    return v;
}

// The entry struct's size is checked once per process: the class is the game's own and does not change.
bool LayoutKnown(void* slot) {
    static int s_state = 0;  // 0 not asked, 1 known, -1 refused
    if (s_state == 0) {
        void* const inner = R::PropertyArrayInnerStruct(R::ClassOf(slot), L"photos");
        void* const printed = R::PropertyArrayInnerStruct(R::ClassOf(slot), L"photos_phys");
        if (!inner || !printed) return false;
        s_state = R::StructSize(inner) == kEntrySize && R::StructSize(printed) == kEntrySize ? 1 : -1;
        if (s_state < 0)
            UE_LOGE("photo_album: a photograph's entry is %d bytes, not the %d this build knows -- the album is left alone",
                    R::StructSize(inner), kEntrySize);
    }
    return s_state > 0;
}

struct Album {
    TArrayView* bytes = nullptr;
    TArrayView* printed = nullptr;
    TArrayView* textures = nullptr;
    void*       slot = nullptr;
    void*       gamemode = nullptr;
};

bool Open(Album& a) {
    a.slot = economy::SaveSlotPtr();
    a.gamemode = world_singleton::Gamemode();
    if (!a.slot || !a.gamemode || !LayoutKnown(a.slot)) return false;
    a.bytes = ArrayAt(a.slot, g_offBytes);
    a.printed = ArrayAt(a.slot, g_offPrinted);
    a.textures = ArrayAt(a.gamemode, g_offTextures);
    return a.bytes && a.printed && a.textures;
}

// Grows `v` to `count` elements of `size` bytes, the new ones zero (an empty entry, a null texture). Every old element is
// plain memory to a move: a byte array's header or a pointer.
bool Grow(TArrayView* v, int32_t count, int32_t size) {
    if (count <= v->num) return true;
    if (count > kSaneEntries) return false;
    if (count <= v->max && v->data) {
        std::memset(v->data + static_cast<size_t>(v->num) * size, 0, static_cast<size_t>(count - v->num) * size);
        v->num = count;
        return true;
    }
    const int32_t room = count + count / 4 + 4;
    auto* const buf = static_cast<uint8_t*>(R::EngineAlloc(static_cast<size_t>(room) * size));
    if (!buf) return false;
    std::memset(buf, 0, static_cast<size_t>(room) * size);
    if (v->num > 0) std::memcpy(buf, v->data, static_cast<size_t>(v->num) * size);
    if (v->data) R::EngineFree(v->data);
    v->data = buf;
    v->num = count;
    v->max = room;
    return true;
}

TArrayView* EntryAt(TArrayView* v, int32_t index) {
    return reinterpret_cast<TArrayView*>(v->data + static_cast<size_t>(index) * kEntrySize);
}

// Replaces an entry's bytes with a copy of [jpeg, jpeg + len); len 0 empties it.
bool SetEntry(TArrayView* e, const uint8_t* jpeg, size_t len) {
    uint8_t* buf = nullptr;
    if (len > 0) {
        buf = static_cast<uint8_t*>(R::EngineAlloc(len));
        if (!buf) return false;
        std::memcpy(buf, jpeg, len);
    }
    if (e->data) R::EngineFree(e->data);
    e->data = buf;
    e->num = e->max = static_cast<int32_t>(len);
    return true;
}

// The texture the game itself would make of the bytes (LowEntry's BytesToImage, image format 2, as the camera calls it).
void* Decode(const uint8_t* jpeg, size_t len) {
    static void* s_lib = nullptr;
    static void* s_fn = nullptr;
    if (!s_fn) {
        s_lib = R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary");
        void* const cls = R::FindClass(L"LowEntryExtendedStandardLibrary");
        s_fn = cls ? R::FindFunction(cls, L"BytesToImage") : nullptr;
        if (!s_lib || !s_fn) {
            UE_LOGE("photo_album: BytesToImage did not resolve -- no photograph can be shown");
            s_fn = nullptr;
            return nullptr;
        }
    }
    struct InArray {
        const uint8_t* data;
        int32_t num, max;
    };
    ParamFrame f(s_fn);
    if (!f.valid() || f.ParamOffset(L"ByteArray") < 0 || f.ParamOffset(L"ReturnValue") < 0) return nullptr;
    f.Set<InArray>(L"ByteArray", InArray{jpeg, static_cast<int32_t>(len), static_cast<int32_t>(len)});
    f.Set<uint8_t>(L"ImageFormat", 2);
    f.Set<int32_t>(L"Index", 0);
    f.Set<int32_t>(L"Length", 0x7FFFFFFF);
    if (!Call(s_lib, f)) return nullptr;
    void* const tex = f.Get<void*>(L"ReturnValue");
    return tex && R::IsLive(tex) ? tex : nullptr;
}

}  // namespace

bool Ready() {
    Album a;
    return Open(a) && a.bytes->num == a.textures->num;
}

uintptr_t World() { return reinterpret_cast<uintptr_t>(economy::SaveSlotPtr()); }

int32_t Count() {
    Album a;
    return Open(a) ? a.bytes->num : -1;
}

bool Entries(std::vector<Entry>& out) {
    Album a;
    if (!Open(a)) return false;
    out.resize(static_cast<size_t>(a.bytes->num));
    for (int32_t i = 0; i < a.bytes->num; ++i) {
        const TArrayView* const e = EntryAt(a.bytes, i);
        const bool holds = e->data && e->num > 0;
        out[static_cast<size_t>(i)] = Entry{holds ? e->num : 0, holds ? e->data : nullptr};
    }
    return true;
}

bool Bytes(int32_t index, std::vector<uint8_t>& out) {
    Album a;
    if (!Open(a) || index < 0 || index >= a.bytes->num) return false;
    const TArrayView* const e = EntryAt(a.bytes, index);
    if (!e->data || e->num <= 0 || e->num > kSaneBytes) return false;
    out.assign(e->data, e->data + e->num);
    return true;
}

bool PadTo(int32_t count) {
    Album a;
    if (!Open(a) || a.bytes->num != a.textures->num || count < a.bytes->num) return false;
    return Grow(a.bytes, count, kEntrySize) && Grow(a.textures, count, static_cast<int32_t>(sizeof(void*)));
}

bool Put(int32_t index, const uint8_t* jpeg, size_t len) {
    if (index < 0 || index >= kSaneEntries || !jpeg || len == 0 || len > static_cast<size_t>(kSaneBytes) || !Ready()) return false;
    // Decoded first, and the arrays opened after it: the call may collect or build engine objects, and a texture is only safe
    // from the collector once the gamemode's own array holds it.
    void* const tex = Decode(jpeg, len);
    Album a;
    if (!tex || !Open(a)) return false;
    const int32_t need = index + 1 > a.bytes->num ? index + 1 : a.bytes->num;
    if (!Grow(a.bytes, need, kEntrySize) || !Grow(a.textures, need, static_cast<int32_t>(sizeof(void*))) ||
        !Grow(a.printed, index + 1, kEntrySize))
        return false;
    if (!SetEntry(EntryAt(a.bytes, index), jpeg, len) || !SetEntry(EntryAt(a.printed, index), jpeg, len)) return false;
    reinterpret_cast<void**>(a.textures->data)[index] = tex;
    return true;
}

bool Clear(int32_t index) {
    Album a;
    if (!Open(a) || index < 0 || index >= a.bytes->num) return false;
    SetEntry(EntryAt(a.bytes, index), nullptr, 0);
    if (index < a.textures->num) reinterpret_cast<void**>(a.textures->data)[index] = nullptr;
    return true;
}

void RefreshPage() {
    void* const gm = world_singleton::Gamemode();
    const int32_t off = gm ? g_offLaptop.Of(gm) : -1;
    if (off < 0) return;
    void* const page = *reinterpret_cast<void**>(static_cast<uint8_t*>(gm) + off);
    if (!page || !R::IsLive(page)) return;
    void* const fn = R::FindDispatchFunction(R::ClassOf(page), L"genPhotos", nullptr);
    if (!fn) return;
    ParamFrame f(fn);
    if (f.valid()) Call(page, f);
}

void RefreshPrints(int32_t index) {
    void* const cls = object_index::ClassByName(L"prop_photo_C");
    if (!cls) return;  // nobody has printed one yet
    std::vector<void*> prints;
    object_index::ForEachInstanceOfKind(
        cls, [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &prints);
    for (void* const p : prints) {
        if (!R::IsLive(p)) continue;
        const int32_t off = g_offIndex.Of(p);
        if (off < 0 || *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(p) + off) != index) continue;
        void* const fn = R::FindDispatchFunction(R::ClassOf(p), L"loadImage", nullptr);
        if (!fn) continue;
        ParamFrame f(fn);
        if (f.valid()) Call(p, f);
    }
}

}  // namespace ue_wrap::photo_album
