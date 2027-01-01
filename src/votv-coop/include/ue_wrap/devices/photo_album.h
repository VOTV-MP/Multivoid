// ue_wrap/devices/photo_album.h -- the photographs of the base's laptop, as the game holds them: `saveSlot.photos` (each
// picture's JPEG bytes, an array of a one-member struct), `mainGamemode.photos` (its texture, the same length) and
// `saveSlot.photos_phys` (the bytes a printed photograph shows, filled when one is printed). A picture's number is its
// place in the first two arrays: the game only appends, and a deleted picture leaves an empty entry, so a number names one
// picture for as long as the save lives. A printed photograph (prop_photo_C) carries that number as `index`.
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

// True once the running world's save slot and gamemode hold their arrays and the pictures and textures are of one length:
// before that the load is still filling the textures in, and nothing may be written.
bool Ready();

// An opaque mark of the save slot the arrays belong to: another value is another world's album. 0 when there is none.
uintptr_t World();

// The entries, empty ones included; -1 when there is no album.
int32_t Count();

// Each entry's byte count, 0 for a deleted or a padding one: of the pictures and of the printed copies (the second array
// is often shorter than the first). No bytes are copied. False when there is no album.
bool Sizes(std::vector<int32_t>& pictures, std::vector<int32_t>& printed);

// One entry's byte count; 0 for an empty entry or one outside the array.
int32_t Size(int32_t index);
int32_t PrintedSize(int32_t index);

// The JPEG bytes of picture `index`, and of its printed copy; false for an empty entry or one outside the array.
bool Bytes(int32_t index, std::vector<uint8_t>& out);
bool PrintedBytes(int32_t index, std::vector<uint8_t>& out);

// Grows the pictures and textures with empty entries until they hold `count`. False when they hold more or cannot grow.
bool PadTo(int32_t count);

// Writes picture `index`, the album grown to hold it: the bytes and the texture decoded from them by the game's own
// decoder. The printed copy is left alone. False, nothing written, when the decoder refuses the bytes.
bool Put(int32_t index, const uint8_t* jpeg, size_t len);

// Writes the printed copy's bytes of `index`, which a print of that number shows.
bool PutPrinted(int32_t index, const uint8_t* jpeg, size_t len);

// Empties picture `index` as the laptop's delete button does: its bytes and its texture. The printed copy keeps showing.
bool Clear(int32_t index);

// Empties every picture, texture and printed copy in place; no array changes length.
void ClearAll();

// Cuts the entries at the album's end that hold no picture and no printed copy and that no printed photograph in the
// world shows: the pictures, textures and printed copies are shortened to one length. Returns how many entries went.
int32_t TrimTail();

// The laptop's photo page is built again from the arrays (ui_laptop's genPhotos, what the game calls after each change).
void RefreshPage();

// Every printed photograph of picture `index` in the world loads its picture again.
void RefreshPrints(int32_t index);

// True for a printed photograph, prop_photo_C or a class of its.
bool IsPrint(void* actor);

// The printed photographs standing in the world that show picture `number`, every number's when it is below 0.
void StandingPrints(int32_t number, std::vector<void*>& out);

// True while the surface of a printed photograph holds a picture of the camera's size.
bool ShowsPicture(void* print);

// The camera takes no new picture for half a second after one (mainGamemode's `protoReload`). False when it did not read.
bool CameraReloading(bool& reloading);

// The laptop page's own slot for picture `number`, as genPhotos last built it; null when the page holds none.
void* PageSlot(int32_t number);

// A slot's print button and its delete button, as a player presses them: `goPrint` and the button's click event.
bool PressPrint(void* photoSlot);
bool PressDelete(void* photoSlot);

// Whether a fax is printing now. False when no fax stands in the world.
bool FaxPrinting(bool& printing);

// The number a slot of the photo page stands for (uicomp_photoSlot's `ind`); -1 when it does not resolve.
int32_t SlotNumber(void* photoSlot);
// The number a printed photograph shows (prop_photo_C's `index`); -1 when it does not resolve.
int32_t PrintNumber(void* print);
// An instant camera's `canPrint`: false means its click takes nothing.
bool CameraWillPrint(void* camera);

// The bytes the game's own encoder puts before the scan of a picture of the album's size: one empty target is encoded the
// way the camera encodes its view. False when it did not come out.
bool EncoderHeader(std::vector<uint8_t>& out);

// The length of `jpeg`'s bytes up to and including its start-of-scan segment, 0 when it has none.
size_t HeaderLength(const uint8_t* jpeg, size_t len);

}  // namespace ue_wrap::photo_album
