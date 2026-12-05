// coop/dev/bury_mound_walk.cpp -- see coop/dev/bury_mound_walk.h.

#include "coop/dev/bury_mound_walk.h"

#include "coop/dev/director/director.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::bury_mound_walk {
namespace {

namespace D = ue_wrap::dirthole_item;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace DR = coop::director;

constexpr float kWalkReachCm = 70.f;      // the shovel's trace is 200 cm long from the camera, so the walker stands close
constexpr int kWalkDeadlineS = 300;
constexpr size_t kCandidates = 5;

}  // namespace

void MoundWalk::CancelWalk() {
    if (m_walk && m_walk->state.load() == 0) DR::CancelBackgroundWalk(*m_walk);
    m_walk.reset();
}

void MoundWalk::Reset() {
    CancelWalk();
    m_cands.clear();
    m_candAt = 0;
    m_mound.Reset();
    m_id = 0;
}

bool MoundWalk::Next() {
    while (m_candAt < m_cands.size()) {
        const Candidate& c = m_cands[m_candAt++];
        if (!R::IsLive(c.actor)) continue;
        m_mound.Set(c.actor);
        m_id = c.id;
        m_at = c.at;
        m_walk = DR::StartBackgroundWalk(c.at, kWalkReachCm, kWalkDeadlineS, false, c.actor);   // walked up to, never deleted
        UE_LOGI("bury-drill: %s: walking to mound id %u at %.0f %.0f %.0f (%.0f cm away)", m_arm, c.id, static_cast<double>(c.at.X),
                static_cast<double>(c.at.Y), static_cast<double>(c.at.Z), static_cast<double>(c.dist));
        return true;
    }
    return false;
}

Start MoundWalk::Begin(void* me, Accept accept, const char* arm) {
    Reset();
    m_arm = arm;
    ue_wrap::FVector mine{};
    std::vector<void*> held;
    if (!E::TryGetActorLocation(me, mine) || !D::ReadHeld(held)) return Start::Unread;
    for (void* actor : held) {
        uint32_t id = 0;
        D::Mound m;
        if ((accept && !accept(actor, id)) || D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        const float dx = m.at.X - mine.X, dy = m.at.Y - mine.Y;
        m_cands.push_back({actor, id, m.at, std::sqrt(dx * dx + dy * dy)});
    }
    std::sort(m_cands.begin(), m_cands.end(), [](const Candidate& a, const Candidate& b) { return a.dist < b.dist; });
    if (m_cands.size() > kCandidates) m_cands.resize(kCandidates);
    return Next() ? Start::Walking : Start::NoMound;
}

State MoundWalk::Tick() {
    const int st = m_walk ? m_walk->state.load() : 2;
    if (st == 0) return State::Walking;
    CancelWalk();
    if (st == 1) return State::Arrived;
    return Next() ? State::Moved : State::Exhausted;
}

}  // namespace coop::dev::bury_mound_walk
