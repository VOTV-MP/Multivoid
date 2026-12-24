// coop/printer_model/model_kind.h -- the printer models as a kind of custom content, and the types its files share: the
// number the kind is registered under, where a named model stands on a guest, and the calls handed in from outside it.
#pragma once

#include "coop/content_policy/content_kind.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::printer_model {

class Tree;
struct Converted;

inline constexpr uint8_t kFileKind = static_cast<uint8_t>(coop::content_policy::Kind::Models);

// Where a model a job or a printed object names stands on this guest.
struct Standing {
    enum class Where : uint8_t {
        Own,   // the player's own folder is the host's
        Host,  // the host's file is written out: the game loads `name` with `root` as its asset folder
        Box,   // neither, or not known yet
    };
    Where where = Where::Box;
    std::filesystem::path root;
};
using StandingFn = void (*)(uint64_t hash, const std::wstring& name);
using OwnFolderFn = std::filesystem::path (*)(const std::wstring& name);

// [dev] The model drill's seams (coop/dev/printer_model_drill).
namespace dev {
// HOST: told each made file on the worker, before its row; it may put other bytes in its place. Game thread sets it once.
using ForgeFn = void (*)(const std::wstring& name, Tree& tree, Converted& made);
}  // namespace dev

}  // namespace coop::printer_model
