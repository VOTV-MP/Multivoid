// ue_wrap/devices/photo_album.cpp -- see ue_wrap/devices/photo_album.h.

#include "ue_wrap/devices/photo_album.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/engine/engine_component.h"  // GetTextureParameterValue
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::photo_album {
namespace {

namespace R = ue_wrap::reflection;
using field_io::TArrayView;

// An album past this many entries, or an entry past this many bytes, is a corrupt read.
constexpr int32_t kSaneEntries = 1 << 17;
constexpr int32_t kSaneBytes = 16 << 20;
// The quality the game's camera encodes at, and LowEntry's ELowEntryImageFormat for JPEG.
constexpr int32_t kQuality = 85;
constexpr uint8_t kJpegFormat = 2;

// The entry struct holds its byte array and nothing else; a build where it holds more refuses every call.
constexpr int32_t kEntrySize = static_cast<int32_t>(sizeof(TArrayView));

R::InstanceOffset g_offBytes{L"photos"};         // saveSlot_C
R::InstanceOffset g_offPrinted{L"photos_phys"};  // saveSlot_C
R::InstanceOffset g_offTextures{L"photos"};      // mainGamemode_C
R::InstanceOffset g_offSlotNumber{L"ind"};       // uicomp_photoSlot_C
R::InstanceOffset g_offPrintNumber{L"index"};    // prop_photo_C
R::InstanceOffset g_offCanPrint{L"canPrint"};    // prop_digcam_C
R::InstanceOffset g_offPrintSurface{L"dynmat"};  // prop_photo_C
R::InstanceOffset g_offReload{L"protoReload"};   // mainGamemode_C
R::InstanceOffset g_offPageSlots{L"photosSlots"};  // ui_laptop_C
R::InstanceOffset g_offFaxPrinting{L"printing"};   // prop_fax_C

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
        void* const pictures = R::PropertyArrayInnerStruct(R::ClassOf(slot), L"photos");
        void* const printed = R::PropertyArrayInnerStruct(R::ClassOf(slot), L"photos_phys");
        if (!pictures || !printed) return false;
        s_state = R::StructSize(pictures) == kEntrySize && R::StructSize(printed) == kEntrySize ? 1 : -1;
        if (s_state < 0)
            UE_LOGE("photo_album: a photograph's entry is %d bytes, not the %d this build knows -- the album is left alone",
                    R::StructSize(pictures), kEntrySize);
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

TArrayView* EntryAt(TArrayView* v, int32_t index) {
    return reinterpret_cast<TArrayView*>(v->data + static_cast<size_t>(index) * kEntrySize);
}

// The entry at `index` of `v` when it holds bytes, else null.
const TArrayView* Holding(TArrayView* v, int32_t index) {
    if (index < 0 || index >= v->num) return nullptr;
    const TArrayView* const e = EntryAt(v, index);
    return e->data && e->num > 0 && e->num <= kSaneBytes ? e : nullptr;
}

// Grows the struct array `off` of the save slot with empty entries to `count`. The old entries are plain memory to a
// move: each is a byte array's header.
bool GrowEntries(void* slot, R::InstanceOffset& off, int32_t count) {
    const TArrayView* const v = ArrayAt(slot, off);
    if (!v) return false;
    if (count <= v->num) return true;
    if (count > kSaneEntries) return false;
    std::vector<uint8_t> all(static_cast<size_t>(count) * kEntrySize, 0);
    if (v->num > 0) std::memcpy(all.data(), v->data, static_cast<size_t>(v->num) * kEntrySize);
    return save_record::ReplaceArray(slot, off.Of(slot), all.data(), count, kEntrySize);
}

// Grows the texture array with empty ones to `count`, in one step.
bool GrowTextures(void* gamemode, int32_t count) {
    const TArrayView* const v = ArrayAt(gamemode, g_offTextures);
    if (!v) return false;
    if (count <= v->num) return true;
    if (count > kSaneEntries) return false;
    std::vector<void*> all(static_cast<size_t>(count), nullptr);
    if (v->num > 0) std::memcpy(all.data(), v->data, static_cast<size_t>(v->num) * sizeof(void*));
    return save_record::ReplaceArray(gamemode, g_offTextures.Of(gamemode), all.data(), count,
                                     static_cast<int32_t>(sizeof(void*)));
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

// Empties the entries of a byte-array array from `keep` on and shortens it to them; its buffer stays.
void CutEntries(TArrayView* v, int32_t keep) {
    if (keep >= v->num) return;
    for (int32_t i = keep; i < v->num; ++i) SetEntry(EntryAt(v, i), nullptr, 0);
    v->num = keep;
}

// The texture the game itself would make of the bytes (LowEntry's BytesToImage, image format 2, as the game calls it).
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
    const int32_t length = static_cast<int32_t>(len);
    // The array is ours and the call only reads it: a view of the caller's bytes, never freed by the engine.
    const TArrayView array{const_cast<uint8_t*>(jpeg), length, length};
    ParamFrame f(s_fn);
    if (!f.valid() || !f.SetRaw(L"ByteArray", &array, static_cast<int32_t>(sizeof(array))) || !f.Set<uint8_t>(L"ImageFormat", kJpegFormat) ||
        !f.Set<int32_t>(L"Index", 0) || !f.Set<int32_t>(L"Length", 0x7FFFFFFF) || !Call(s_lib, f))
        return nullptr;
    void* const tex = f.Get<void*>(L"ReturnValue");
    return tex && R::IsLive(tex) ? tex : nullptr;
}

int32_t ReadInt(void* obj, R::InstanceOffset& off) {
    const int32_t o = obj ? off.Of(obj) : -1;
    return o < 0 ? -1 : *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(obj) + o);
}

// The live instances of `className` and of a class of its, the class default objects left out. None while the class is
// not loaded.
std::vector<void*> InstancesOf(const wchar_t* className) {
    std::vector<void*> all;
    if (void* const cls = object_index::ClassByName(className)) {
        object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &all);
    }
    std::erase_if(all, [](void* o) { return !R::IsLive(o) || R::IsDefaultObject(o); });
    return all;
}

// Calls a parameterless function of the object's own class.
bool CallNamed(void* obj, const wchar_t* name) {
    void* const fn = obj && R::IsLive(obj) ? R::FindDispatchFunction(R::ClassOf(obj), name, nullptr) : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(obj, f);
}

bool CopyOut(const TArrayView* e, std::vector<uint8_t>& out) {
    if (!e) return false;
    out.assign(e->data, e->data + e->num);
    return true;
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

bool Sizes(std::vector<int32_t>& pictures, std::vector<int32_t>& printed) {
    Album a;
    if (!Open(a)) return false;
    pictures.assign(static_cast<size_t>(a.bytes->num), 0);
    printed.assign(static_cast<size_t>(a.printed->num), 0);
    for (int32_t i = 0; i < a.bytes->num; ++i)
        if (const TArrayView* const e = Holding(a.bytes, i)) pictures[static_cast<size_t>(i)] = e->num;
    for (int32_t i = 0; i < a.printed->num; ++i)
        if (const TArrayView* const e = Holding(a.printed, i)) printed[static_cast<size_t>(i)] = e->num;
    return true;
}

int32_t Size(int32_t index) {
    Album a;
    const TArrayView* const e = Open(a) ? Holding(a.bytes, index) : nullptr;
    return e ? e->num : 0;
}

int32_t PrintedSize(int32_t index) {
    Album a;
    const TArrayView* const e = Open(a) ? Holding(a.printed, index) : nullptr;
    return e ? e->num : 0;
}

bool Bytes(int32_t index, std::vector<uint8_t>& out) {
    Album a;
    return Open(a) && CopyOut(Holding(a.bytes, index), out);
}

bool PrintedBytes(int32_t index, std::vector<uint8_t>& out) {
    Album a;
    return Open(a) && CopyOut(Holding(a.printed, index), out);
}

bool PadTo(int32_t count) {
    Album a;
    if (!Open(a) || a.bytes->num != a.textures->num || count < a.bytes->num) return false;
    return GrowEntries(a.slot, g_offBytes, count) && GrowTextures(a.gamemode, count);
}

bool Put(int32_t index, const uint8_t* jpeg, size_t len) {
    if (index < 0 || index >= kSaneEntries || !jpeg || len == 0 || len > static_cast<size_t>(kSaneBytes) || !Ready()) return false;
    // Decoded first, and the arrays opened after it: the call builds engine objects, and a texture is only safe from the
    // collector once the gamemode's own array holds it.
    void* const tex = Decode(jpeg, len);
    Album a;
    if (!tex || !Open(a)) return false;
    const int32_t need = index + 1 > a.bytes->num ? index + 1 : a.bytes->num;
    if (!GrowEntries(a.slot, g_offBytes, need) || !GrowTextures(a.gamemode, need) || !Open(a)) return false;
    if (!SetEntry(EntryAt(a.bytes, index), jpeg, len)) return false;
    reinterpret_cast<void**>(a.textures->data)[index] = tex;
    return true;
}

bool PutPrinted(int32_t index, const uint8_t* jpeg, size_t len) {
    if (index < 0 || index >= kSaneEntries || !jpeg || len == 0 || len > static_cast<size_t>(kSaneBytes)) return false;
    Album a;
    if (!Open(a) || !GrowEntries(a.slot, g_offPrinted, index + 1) || !Open(a)) return false;
    return SetEntry(EntryAt(a.printed, index), jpeg, len);
}

bool Clear(int32_t index) {
    Album a;
    if (!Open(a) || index < 0 || index >= a.bytes->num) return false;
    SetEntry(EntryAt(a.bytes, index), nullptr, 0);
    if (index < a.textures->num) reinterpret_cast<void**>(a.textures->data)[index] = nullptr;
    return true;
}

void ClearAll() {
    Album a;
    if (!Open(a)) return;
    for (int32_t i = 0; i < a.bytes->num; ++i) SetEntry(EntryAt(a.bytes, i), nullptr, 0);
    for (int32_t i = 0; i < a.printed->num; ++i) SetEntry(EntryAt(a.printed, i), nullptr, 0);
    for (int32_t i = 0; i < a.textures->num; ++i) reinterpret_cast<void**>(a.textures->data)[i] = nullptr;
}

int32_t TrimTail() {
    Album a;
    if (!Open(a) || a.bytes->num != a.textures->num) return 0;
    int32_t keep = 0;  // one past the last number that holds or shows anything
    for (int32_t i = 0; i < a.bytes->num; ++i)
        if (EntryAt(a.bytes, i)->num > 0) keep = i + 1;
    for (int32_t i = keep; i < a.printed->num; ++i)
        if (EntryAt(a.printed, i)->num > 0) keep = i + 1;
    std::vector<void*> standing;
    StandingPrints(-1, standing);
    for (void* const p : standing) {
        // Only a number inside the album holds an entry.
        const int32_t n = PrintNumber(p);
        if (n >= keep && n < a.bytes->num) keep = n + 1;
    }
    if (keep >= a.bytes->num) return 0;
    const int32_t gone = a.bytes->num - keep;
    CutEntries(a.bytes, keep);
    CutEntries(a.printed, keep);
    std::memset(a.textures->data + static_cast<size_t>(keep) * sizeof(void*), 0, static_cast<size_t>(gone) * sizeof(void*));
    a.textures->num = keep;
    return gone;
}

void RefreshPage() {
    void* const page = laptop_widget::Widget();
    if (!page) return;
    void* const fn = R::FindDispatchFunction(R::ClassOf(page), L"genPhotos", nullptr);
    if (!fn) return;
    ParamFrame f(fn);
    if (f.valid()) Call(page, f);
}

void RefreshPrints(int32_t index) {
    std::vector<void*> prints;
    StandingPrints(index, prints);
    for (void* const p : prints) CallNamed(p, L"loadImage");
}

bool IsPrint(void* actor) {
    void* cls = actor ? object_index::ClassByName(L"prop_photo_C") : nullptr;  // null until one is printed
    return cls && R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1);
}

int32_t SlotNumber(void* photoSlot) { return ReadInt(photoSlot, g_offSlotNumber); }

int32_t PrintNumber(void* print) { return ReadInt(print, g_offPrintNumber); }

bool CameraWillPrint(void* camera) {
    const int32_t o = camera ? g_offCanPrint.Of(camera) : -1;
    return o >= 0 && *(static_cast<const uint8_t*>(camera) + o) != 0;
}

void StandingPrints(int32_t number, std::vector<void*>& out) {
    out = InstancesOf(L"prop_photo_C");
    if (number >= 0) std::erase_if(out, [number](void* p) { return PrintNumber(p) != number; });
}

bool ShowsPicture(void* print) {
    const int32_t o = print ? g_offPrintSurface.Of(print) : -1;
    if (o < 0) return false;
    void* const surface = *reinterpret_cast<void**>(static_cast<uint8_t*>(print) + o);
    if (!surface || !R::IsLive(surface)) return false;
    void* const texture = engine::GetTextureParameterValue(surface, fname_utils::StringToFName(L"tex"));
    int32_t width = 0, height = 0;
    // The size tells the camera's picture from the material's own default one.
    return texture && whiteboard_draw::TextureSize(texture, width, height) && width == static_cast<int32_t>(kPhotoWidth) &&
           height == static_cast<int32_t>(kPhotoHeight);
}

bool CameraReloading(bool& reloading) {
    void* const gamemode = world_singleton::Gamemode();
    const int32_t o = gamemode ? g_offReload.Of(gamemode) : -1;
    if (o < 0) return false;
    reloading = *(static_cast<const uint8_t*>(gamemode) + o) != 0;
    return true;
}

void* PageSlot(int32_t number) {
    void* const page = laptop_widget::Widget();
    const TArrayView* const slots = ArrayAt(page, g_offPageSlots);
    if (!slots) return nullptr;
    void* const* const entries = reinterpret_cast<void* const*>(slots->data);
    for (int32_t i = 0; i < slots->num; ++i)
        if (entries[i] && R::IsLive(entries[i]) && SlotNumber(entries[i]) == number) return entries[i];
    return nullptr;
}

bool PressPrint(void* photoSlot) { return CallNamed(photoSlot, L"goPrint"); }

bool PressDelete(void* photoSlot) {
    return CallNamed(photoSlot, L"BndEvt__Button_65_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature");
}

bool FaxPrinting(bool& printing) {
    printing = false;
    bool found = false;
    for (void* const fax : InstancesOf(L"prop_fax_C")) {
        const int32_t o = g_offFaxPrinting.Of(fax);
        if (o < 0) continue;
        found = true;
        printing = printing || *(static_cast<const uint8_t*>(fax) + o) != 0;
    }
    return found;
}

bool EncoderHeader(std::vector<uint8_t>& out) {
    out.clear();
    void* const target = whiteboard_draw::CreateTarget(world_singleton::Gamemode(), static_cast<int32_t>(kPhotoWidth),
                                                       static_cast<int32_t>(kPhotoHeight));
    if (!target) return false;
    std::vector<uint8_t> empty;
    const bool encoded = whiteboard_draw::EncodeTarget(target, kJpegFormat, kQuality, empty);
    whiteboard_draw::ReleaseTarget(target);
    const size_t header = encoded ? HeaderLength(empty.data(), empty.size()) : 0;
    if (header == 0) return false;
    out.assign(empty.begin(), empty.begin() + header);
    return true;
}

size_t HeaderLength(const uint8_t* jpeg, size_t len) {
    if (!jpeg || len < 4 || jpeg[0] != 0xFF || jpeg[1] != 0xD8) return 0;
    size_t pos = 2;
    while (len - pos >= 4 && jpeg[pos] == 0xFF) {
        const size_t segment = (static_cast<size_t>(jpeg[pos + 2]) << 8) | jpeg[pos + 3];  // counts its two length bytes
        if (segment < 2 || segment > len - pos - 2) return 0;
        const bool scan = jpeg[pos + 1] == 0xDA;
        pos += 2 + segment;
        if (scan) return pos;
    }
    return 0;
}

}  // namespace ue_wrap::photo_album
