// coop/dev/drill_packs.h -- [dev] what the backpack drills share (coop/dev/carried_drill, pack_probe, pack_drill): the
// classes of the fixtures, the walk over the backpacks standing here, the pack's own option call, and the player's own
// list filled to its volume by the game's own put-in. Game thread.

#pragma once

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::drill_packs {

inline constexpr const wchar_t* kPackPath  = L"/Game/objects/prop_backpack.prop_backpack_C";
inline constexpr const wchar_t* kPackClass = L"prop_backpack_C";
inline constexpr const wchar_t* kBoxPath   = L"/Game/objects/prop_container_gembox.prop_container_gembox_C";
inline constexpr const wchar_t* kBoxClass  = L"prop_container_gembox_C";
inline constexpr const wchar_t* kDiscPath  = L"/Game/objects/prop_floppyDisc_R.prop_floppyDisc_R_C";
inline constexpr const wchar_t* kDiscClass = L"prop_floppyDisc_R_C";
inline constexpr const wchar_t* kDriveClass = L"prop_drive_C";

inline constexpr uint8_t kOptionOpen  = 0x4;   // the pack's "open" option, which equips while the run key is down
inline constexpr uint8_t kOptionEquip = 0xC;   // the pack's "equip" option

// The actor's element id, 0 when it has none.
uint32_t EidOf(void* actor);

// Every backpack actor standing here, the class default object left out.
template <class F>
void ForEachPack(F&& fn) {
    void* cls = ue_wrap::object_index::ClassByName(kPackClass);
    if (!cls) return;
    ue_wrap::object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
        namespace R = ue_wrap::reflection;
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        (*static_cast<F*>(c))(obj);
    }, &fn);
}

// "2x prop_drive_C, 1x prop_container_gembox_C{3x prop_floppyDisc_R_C}"; "nothing" for none.
std::wstring Tree(const std::vector<ue_wrap::save_record::SaveRecord>& recs);

// A point `ahead` of `at` along `fwd`, `side` to its right, `up` above.
ue_wrap::FVector SpotBefore(const ue_wrap::FVector& at, const ue_wrap::FVector& fwd, float ahead, float side, float up);

// The pack's own option entry, the one a press reaches (actionOptionIndex). False when it could not run.
bool PressOption(void* player, void* pack, uint8_t option);

// The pack's "open" option with the run key down, pressed and released by the game's own input events: it equips without
// asking whether the pack lies loose, which the "equip" option does. False, `why` set, when the key was not down or the
// option did not run.
bool PressWithRun(void* player, void* pack, const char*& why);

// What a fill of the player's own list has come to.
struct ListFill {
    int boxes = 0;         // the gem boxes it took
    float boxVol = 0.f;    // the volume of one
    float fullVol = 0.f;   // the list's volume when it refused the next
    char why[160] = {};    // the cause, when the fill failed
};
enum class FillStep : uint8_t { More, Full, Failed };

// Puts gem boxes into the local player's own list by the game's addObject, `perCall` of them a call, until one is refused
// for volume (Full). `tag` heads the progress line said every twenty boxes. Failed: a read or a spawn did not go, the
// list refused with room left, or it still took boxes at `cap`.
FillStep FillOwnList(ListFill& fill, int perCall, int cap, const char* tag);

}  // namespace coop::dev::drill_packs
