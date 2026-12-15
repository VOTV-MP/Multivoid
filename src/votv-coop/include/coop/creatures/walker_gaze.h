// coop/creatures/walker_gaze.h -- a client's visibility reports for bound walking mannequin copies.

#pragma once

#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::walker_gaze {

inline constexpr float kWalkerGazeReachCm = 30000.f;

// Bind the client session. Game thread.
void Install(coop::net::Session& session);

// A walker mirror was bound under its prop key. Game thread.
void OnBound(void* copy, const std::wstring& key);

// A walker mirror ended. Game thread.
void OnCopyEnd(void* copy);

// Per client gameplay tick, evaluate the local frustum and recent rendering for bound copies.
// These reads have no engine event. With no copies, the tick returns immediately. Game thread.
void Tick();

// [dev] The mannequin drill's no_level red holds back this client's unseen words from this call on, so that only the
// drill's step 4 sight is kept (an earlier sight on the way in would freeze the walker before the step). Game thread.
void ArmNoLevelRed();

// The session ended: nothing is held and nothing is sent. Game thread.
void OnDisconnect();

}  // namespace coop::walker_gaze
