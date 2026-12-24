// ue_wrap/devices/asset_folder_scope.h -- answer the game's asset folder for the length of one call of ours.
//
// Every read of a player's custom content asks lib_C::GetAssetFolder first (a printed object's model, its textures, its
// properties.cfg). While a Scope lives, the model loader's two callers (loadPrinterMesh, gatherConfigInfo) are answered
// at the script gate with the scope's folder and the body is not run: no property is written, so nothing is left to
// restore, and the game builds no folder tree there. Everybody else gets the player's own folder. The hints of a
// failed load (the loader's, one naming a full path; load's) and the printer's own are cancelled, and so is
// ui_printer_C.createConfig, which would write a properties.cfg into the player's own folder. The watches and the gate
// are held only while a scope lives. Scopes nest, the innermost answering. Engine-wrapper layer (principle 7). Game
// thread only.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <cstdint>
#include <string>

namespace ue_wrap::asset_folder_scope {

// What the gate saw while a scope was the innermost one: the calls, those answered, and who asked (the calling
// Blueprint function, null for a call that came through ProcessEvent; the first kCallers distinct ones).
struct Tally {
    static constexpr int kCallers = 16;
    struct Caller {
        void* function;
        uint32_t calls;
    };
    uint32_t calls = 0;
    uint32_t answered = 0;   // below `calls` for a caller not answered, or an out parameter that could not be written
    Caller callers[kCallers] = {};
    int callerCount = 0;
};

// The scopes that went live since the process began, a nested one counted once with its outer. Game thread.
uint64_t ScopesOpened();

class Scope {
public:
    // `folder` is written as the game writes one: back slashes, none at the end.
    explicit Scope(std::wstring folder);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    // The folder and createConfig watches are live: false means the game would answer with, or write into, the
    // player's own folder, so the caller does not read.
    bool Active() const { return active_; }
    const Tally& Seen() const { return tally_; }

private:
    static script_gate::Verdict OnGetAssetFolderPre(const script_gate::Call& call);
    static script_gate::Verdict OnAddHintPre(const script_gate::Call& call);
    static script_gate::Verdict OnCreateConfigPre(const script_gate::Call& call);

    script_gate::Hold hold_{"asset_folder_scope"};
    std::wstring folder_;
    Scope* outer_ = nullptr;
    Tally tally_;
    bool active_ = false;
};

// The printer screen keeps the last model selected on it, and its button writes that model's properties.cfg into the
// player's own folder with no scope open: while held, ui_printer_C.createConfig is cancelled. Returns what was held.
bool HoldScreenConfig(bool on);

// What GetAssetFolder answers now, by a reflected call that asks the game to build nothing (skipCreation). False when
// the call did not run. `worldContext` is any live actor of the world.
bool Ask(void* worldContext, std::wstring& folder);

}  // namespace ue_wrap::asset_folder_scope
