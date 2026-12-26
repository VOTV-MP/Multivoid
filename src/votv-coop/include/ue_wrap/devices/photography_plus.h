// ue_wrap/devices/photography_plus.h -- the Photography Plus mod's own objects, when the player has it: the actor that keeps
// its progress and the actor that runs it.
//
// Everything the mod remembers between sessions is one array of named values, `SaveVariables`, on its
// pplus_SaveData_Handler_C; every write goes through that actor's SetModdedVariable. Its ModActor_C holds many of the same
// values again in fields of the same names, read from the array once at load, so a value written from outside goes to both.
// Every Blueprint mod names its actor ModActor_C: this one is told apart by a field only it declares.
//
// Engine-wrapper layer (principle 7): no network, no idea whose value it is. Game thread throughout.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::photography_plus {

// One named value as the mod keeps it: all seven members exist in every entry, and a name uses one or two of them.
struct Value {
    std::wstring id;
    bool         flag = false;
    int32_t      number = 0;
    float        real = 0.f;
    std::wstring text;
    float        vec[3] = {};
    float        xform[12] = {};  // FTransform as the engine lays it out: rotation 4, translation 3 and a pad, scale 3 and a pad

    bool operator==(const Value& o) const;
    bool operator!=(const Value& o) const { return !(*this == o); }
};

// Both of the mod's actors stand in the running world and the entry struct is the one this build knows. A miss looks again
// at most once a second.
bool Present();

// Whether `obj` is this mod's ModActor_C (or its class), for a watch that fires for every mod's.
bool IsModActor(void* obj);

// The mod's ModActor_C, null when absent; Present() finds it.
void* Actor();

// An opaque mark of the value array's holder: another value is another world's. 0 when absent.
uintptr_t World();

// Every value the mod holds. False when absent.
bool ReadAll(std::vector<Value>& out);

// Writes one value through the mod's own SetModdedVariable, and into the ModActor's copy of it. False when absent.
bool Write(const Value& v);

// The ModActor reads its picture numbers from the values again (setPhotoIndexMap), after values that carry them changed.
void ReloadPhotoNumbers();

// Tells the ModActor that the album now ends at picture `last` without a photograph having been taken here, so it does not
// take a picture that arrived for one its player made. Nothing when the mod is absent.
void NoteAlbumEnd(int32_t last);

// Runs what the ModActor does when it sees the game pause (OnGamePaused). False when the mod is absent.
bool NotePaused();

// Runs the ModActor's own note of a photograph of the special thing `name`, made of the album's last picture.
bool NoteSpecialPhoto(const wchar_t* name);

// Writes the file the mod keeps for the player across their saves (SaveModdedData_HELL).
bool SaveOwnFile();

// The mod waits for the drone to stand idle before it pays: a photograph it counted went off with the drone (its ModActor's
// photoDeliveryOngoing, entityPhotoDeliveryOngoing, or a name in mundaneClassesInDrone). False when the mod is absent.
bool DeliveryWaiting();

// The price the mod's own shop page asks for the upgrade named `id`; false when the page or the row is not there.
bool UpgradePrice(const std::wstring& id, int32_t& price);

}  // namespace ue_wrap::photography_plus
