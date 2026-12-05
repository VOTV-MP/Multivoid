// coop/world/bury/bury_apply_latch.h -- the bury lane's apply latch: while one is open the lane is making a mound's copy for the
// host's row, and the client's choke (coop/world/bury/bury_choke) lets that copy's BeginPlay run. Game thread, nests.

#pragma once

namespace coop::bury_apply_latch {

inline int& Depth() {
    static int depth = 0;
    return depth;
}

// Whether an apply of the lane is open now.
inline bool Applying() { return Depth() > 0; }

class Scope {
public:
    Scope() { ++Depth(); }
    ~Scope() { --Depth(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

}  // namespace coop::bury_apply_latch
