// ue_wrap/devices/photo_album.h -- the photographs of the base's laptop, as the game holds them: `saveSlot.photos` (each
// picture's JPEG bytes, an array of a one-member struct), `mainGamemode.photos` (its texture, the same length) and
// `saveSlot.photos_phys` (the bytes a printed photograph shows, filled when one is printed). A picture's number is its place
// in the first two arrays: the game only appends, and a deleted picture leaves an empty entry, so a number names one picture
// for as long as the save lives. A printed photograph (prop_photo_C) carries that number as `index`.
//
// Engine-wrapper layer (principle 7): no network, no idea of whose picture it is. Game thread throughout.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::photo_album {

// The size the game's camera renders at, which every picture of the album has.
inline constexpr uint32_t kPhotoWidth = 704;
inline constexpr uint32_t kPhotoHeight = 576;

// True once the running world's save slot and gamemode hold their arrays and the two are of one length: before that the load
// is still filling the textures in, and nothing may be written.
bool Ready();

// An opaque mark of the save slot the arrays belong to: another value is another world's album. 0 when there is none.
uintptr_t World();

// The entries, empty ones included; -1 when there is no album.
int32_t Count();

// Each entry's byte count (0 for a deleted or a padding one) and the address of its bytes: cheap, no bytes are copied. A
// picture replaced in place changes the address. False when there is no album.
struct Entry {
    int32_t     num = 0;
    const void* data = nullptr;
    bool operator==(const Entry& o) const { return num == o.num && data == o.data; }
};
bool Entries(std::vector<Entry>& out);

// The JPEG bytes of picture `index`; false for an empty entry or one outside the album.
bool Bytes(int32_t index, std::vector<uint8_t>& out);

// Grows both arrays with empty entries until they hold `count`. False, nothing written, when they hold more or cannot grow.
bool PadTo(int32_t count);

// Writes picture `index`, the album grown to hold it: the bytes, the texture decoded from them, and the printed copy's bytes,
// so a print of it shows here. False, nothing written, when the engine's decoder refuses the bytes.
bool Put(int32_t index, const uint8_t* jpeg, size_t len);

// Empties picture `index` as the laptop's delete button does. Its printed copy keeps showing. False outside the album.
bool Clear(int32_t index);

// The laptop's photo page is built again from the arrays (ui_laptop's genPhotos, what the game calls after each photograph).
void RefreshPage();

// Every printed photograph of picture `index` in the world loads its picture again.
void RefreshPrints(int32_t index);

}  // namespace ue_wrap::photo_album
