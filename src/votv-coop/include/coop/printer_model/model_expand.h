// coop/printer_model/model_expand.h -- a checked model file written out as the folder the game loads: the texts its
// reader wrote, and each texture made again from its decoded pixels by our encoder, so no parser of the engine or of its
// plugins sees a byte the host sent. Into <process>/<32 hex of the id>/meshes/printer/<name>/, built in a temporary folder
// and renamed into place, so a folder that stands is whole. Pure: no engine object; the module's worker runs it.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::printer_model {

class Tree;

// The asset folder of the file `id`, under the work area's folder: what the game is told to load from.
std::filesystem::path ExpandedRoot(const coop::content_fetch::Id& id);

// Writes out the file kept at `file` (under `tree`, `bytes` long) under the model name `name`, which the caller has judged
// (CheckModelName). True when the folder stands. Never throws.
bool Expand(Tree& tree, const std::filesystem::path& file, uint32_t bytes, const coop::content_fetch::Id& id,
            const std::wstring& name);

}  // namespace coop::printer_model
