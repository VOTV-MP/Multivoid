// coop/dev/bury_mound_walk.h -- [dev] the bury drills' staging: the director walks the client up to one of the mounds it holds, so it
// stands on ground the game's own dig takes (a mound is only ever spawned on such ground). Shared by the dig_reveal arm
// (coop/dev/bury_drill_dig) and the hostile bury_dig arm (coop/dev/hostile_drill_bury); never a teleport.
//
// Begin lists the mounds the client holds (the gamemode's allDirtholeItems) that `accept` takes, nearest first, at most five, and starts
// the director's walk to the first; Tick says when the walk ended and, when it failed, starts the next mound's. Game thread.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::bury_mound_walk {

// Whether the mound `actor` is one this drill walks to; it sets `id` to the host's id of the mound (0 when the arm has none).
using Accept = bool (*)(void* actor, uint32_t& id);

enum class Start { Walking, Unread, NoMound };   // Unread: the client's mound list does not read
enum class State { Walking, Moved, Arrived, Exhausted };   // Moved: the walk failed and the next mound's began

class MoundWalk {
public:
    // `arm` names the drill in the log line. A null `accept` takes every mound.
    Start Begin(void* me, Accept accept, const char* arm);
    State Tick();
    // Stops the walk and forgets the candidates.
    void Reset();

    void* Mound() { return m_mound.Get(); }
    uint32_t Id() const { return m_id; }
    const ue_wrap::FVector& At() const { return m_at; }

private:
    struct Candidate {
        void* actor;
        uint32_t id;
        ue_wrap::FVector at;
        float dist;
    };
    bool Next();
    void CancelWalk();

    const char* m_arm = "";
    std::vector<Candidate> m_cands;
    size_t m_candAt = 0;
    ue_wrap::CachedObjRef m_mound;
    uint32_t m_id = 0;
    ue_wrap::FVector m_at{};
    std::shared_ptr<coop::director::BackgroundWalk> m_walk;
};

}  // namespace coop::dev::bury_mound_walk
