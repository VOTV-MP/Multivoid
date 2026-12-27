// ue_wrap/devices/printed_model.h -- a printedObject_C and the model it builds: its spawn and `load`, what the built
// object holds, the mesh importer's own answer for one file, and the printer screen's current model. Engine-wrapper
// layer (principle 7): reflected calls and reads, no gameplay or network state. Game thread only.

#pragma once

#include "ue_wrap/core/slot_id.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::printed_model {

// The class, loaded from its asset path when the world has not loaded it. Null when it does not load.
void* Class();

// The class when the world has loaded it, else null; loads nothing. And whether `actor` is a printed object. It is no prop_C,
// and its key is no name for it across peers.
void* LoadedClass();
bool IsObject(void* actor);

// A printed object of the model `name`, spawned deferred with the name written before it finishes. Not loaded. Null when
// the spawn failed.
void* Spawn(const std::wstring& name, const FVector& location, const FRotator& rotation);

// The object's ProceduralMesh component, or null.
void* Mesh(void* actor);

// The object's own `load(configInfo)`. False when the call did not run.
bool Load(void* actor, bool configInfo);

// What the object holds after a load, read from its fields.
struct State {
    bool loaded = false;
    int32_t sections = -1;       // ProceduralMesh GetNumSections
    int32_t hulls = -1;          // ProceduralMesh CollisionConvexElems
    std::vector<std::wstring> sectionNames;
    std::vector<int32_t> diffuseSizes;     // per diffuse texture its width, 0 for none
    std::vector<int32_t> diffuseFilters;   // per diffuse texture its Filter, -1 for none
    std::vector<int32_t> filtersDiffuse;   // the model data's own filter list
    bool isLamp = false, lightToggleData = false;
    float lampIntensity = 0.f;
    int32_t physicalMaterial = -1;
    bool edible = false, toggleLight = false, hasLight = false;
    int32_t bites = 0;
};
// False when `actor` is not a live object whose fields resolve.
bool Read(void* actor, State& out);

// One mesh of one model of a file, as RealTimeImport answers it.
struct Section {
    std::wstring model, geometry, material, texture;
    uint8_t diffuse[4] = {};   // r, g, b, a
    int32_t vertices = 0, triangles = 0;
};
struct Imported {
    bool success = false;
    std::wstring message;
    std::vector<Section> sections;
};
// LoadMeshFile on `path` with the arguments the game's loadPrinterMesh passes. False when the call did not run or the
// answer's layout does not resolve. The answer's engine arrays are left to the process: for a probe, not a lane.
bool Import(const std::wstring& path, Imported& out);

// The model name the printer's screen holds (mainGamemode_C.printer.currentName). False when there is no screen.
bool ScreenModel(std::wstring& name);
bool SetScreenModel(const std::wstring& name);

// The game has one printer screen for all printers and keeps in it the printer it was last opened at; selectMesh takes the
// model's settings (its physical material, its lamp) by the name of THAT printer's model. Opening the screen does this.
bool SetScreenPrinter(void* printer);
// The printer the screen looks at, or null.
void* ScreenPrinter();

// For a print no player started at the screen: it looks at `printer` for the scope's life, then at the one it had. It
// shows that one's name and counts again when it holds a loaded model, else the texts it showed before. With `keep`, a
// developer red arm's, nothing is put back.
class ScreenAt {
public:
    ScreenAt(void* printer, bool keep);
    ~ScreenAt();
    ScreenAt(const ScreenAt&) = delete;
    ScreenAt& operator=(const ScreenAt&) = delete;

private:
    void* was_ = nullptr;
    ue_wrap::reflection::SlotId wasIdx_;
    std::wstring name_;
    std::wstring texts_[4];   // the screen's name and three counts as the scope found them
    bool set_ = false;
};

}  // namespace ue_wrap::printed_model
