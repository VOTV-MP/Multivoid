// coop/content_policy/content_kind.h -- the kinds of custom content a client's policy answers for, the one list every
// part of the policy shares: the memory file names a kind by its token, the gates are one atomic per kind, the offer
// is one row per kind. A kind is appended (tokens are never reordered or renamed: a remembered answer names it).
//
// Pictures: the host's custom pictures (posters, rugs, flags, paintings). Models: the models the host prints on the 3D
// printer. Skins: the skin file the host wears.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::content_policy {

enum class Kind : uint8_t {
    Pictures,
    Models,
    Skins,
    Count,  // not a kind
};

inline constexpr size_t kKindCount = static_cast<size_t>(Kind::Count);

// The token a kind has in content_servers.txt, in Kind order.
inline constexpr const char* kKindTokens[] = {"pictures", "models", "skins"};
static_assert(sizeof(kKindTokens) / sizeof(kKindTokens[0]) == kKindCount, "every content kind needs its token");

inline constexpr const char* KindToken(Kind kind) { return kKindTokens[static_cast<size_t>(kind)]; }

}  // namespace coop::content_policy
