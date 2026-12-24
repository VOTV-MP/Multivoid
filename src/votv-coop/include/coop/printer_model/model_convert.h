// coop/printer_model/model_convert.h -- the host's converter: a model's raw folder, as people have it, made into one model
// file (coop/printer_model/model_file) in the work area, named by the SHA-256 of its bytes. It reads the folder through
// the same hash that names the model to a peer and takes only the bytes it hashed, so a folder that changed since gives no
// file. Pure: no engine object; the module's worker runs it.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::printer_model {

class Tree;

// The source bytes of one model's textures a conversion holds at once; more is TooLarge.
inline constexpr size_t kSourceTextureMaxBytes = 256u << 20;

struct ConvertOrder {
    std::filesystem::path dir;  // the model's folder, resolved on the game thread
    std::wstring name;          // the model's
    uint64_t hash = 0;          // of the folder as the game thread took it
};

struct Converted {
    enum class End : uint8_t {
        Ready,       // the file is in the work area
        Changed,     // the folder is not the one `hash` names any more, or could not be read
        Refused,     // `why`: the model cannot cross
        NotWritten,  // the work area did not take the file
    };
    End end = End::Changed;
    Refusal why = Refusal::None;
    uint8_t id[32] = {};
    uint32_t bytes = 0;
    std::filesystem::path file;  // Ready: under `tree`, out/<64 hex of the id>.vpm
};

// Never throws. `tree` must be open.
Converted Convert(const ConvertOrder& order, Tree& tree);

}  // namespace coop::printer_model
