// coop/dev/tick_probe_plate.cpp -- see coop/dev/tick_probe_plate.h.

#include "coop/dev/tick_probe_plate.h"

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/world_identity.h"

#include <chrono>
#include <cmath>

namespace coop::dev::tick_probe_plate {
namespace {

namespace E = ue_wrap::engine;
namespace W = ui::nameplate_widget;

constexpr float kSweepDeg = 40.f;  // each side of the bearing to the other player's head
constexpr float kMovedPx = 0.5f;   // a frame counts when the head's projection moved more than this
constexpr float kDegPerRad = 57.29578f;

struct Seen {
    uint64_t frame = 0;  // the call that projected it
    ue_wrap::FVector2D at{};
};

// Game thread only.
Seen g_seen[coop::players::kMaxPeers];
uint64_t g_frame = 0;
float g_phaseDeg = 0.f;  // of the sweep, there and back: 0 to 4 * kSweepDeg
std::chrono::steady_clock::time_point g_turnedAt{};

// The head a slot's plate hangs over, as coop/player/nameplate reads it. False for a slot with no puppet.
bool HeadOf(int slot, ue_wrap::FVector& out) {
    coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return puppet && puppet->valid() && puppet->TryGetHeadPosition(out);
}

Errors Measure(void* controller) {
    Errors errors;
    ue_wrap::FVector2D viewport{};
    if (!E::GetViewportSize(viewport)) return errors;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        ue_wrap::FVector head{};
        ue_wrap::FVector2D at{};
        if (!HeadOf(slot, head) || !E::ProjectWorldToScreen(controller, head, at, false)) continue;
        if (at.X < 0.f || at.X > viewport.X || at.Y < 0.f || at.Y > viewport.Y) continue;
        W::Placement plate;
        if (!W::PlacementOf(slot, at.X, at.Y, plate) || !plate.shown) continue;
        Seen& seen = g_seen[slot];
        const bool moved = seen.frame + 1 == g_frame && std::hypot(at.X - seen.at.X, at.Y - seen.at.Y) > kMovedPx;
        seen = {g_frame, at};
        // A plate held at an edge is not meant to be at its head.
        if (!moved || plate.heldX != at.X || plate.heldY != at.Y) continue;
        errors.Add(std::hypot(plate.writtenX - at.X, plate.writtenY - at.Y));
    }
    return errors;
}

// Sets the view's yaw to the sweep's place about the bearing to the first other player's head.
void Turn(void* player, void* controller, int degreesPerSecond) {
    const auto now = std::chrono::steady_clock::now();
    const float seconds = g_turnedAt == std::chrono::steady_clock::time_point{}
                              ? 0.f
                              : std::chrono::duration<float>(now - g_turnedAt).count();
    g_turnedAt = now;
    ue_wrap::FVector me{};
    if (!E::TryGetActorLocation(player, me)) return;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        ue_wrap::FVector head{};
        if (!HeadOf(slot, head)) continue;
        g_phaseDeg = std::fmod(g_phaseDeg + degreesPerSecond * seconds, 4.f * kSweepDeg);
        const float offset = g_phaseDeg < 2.f * kSweepDeg ? g_phaseDeg - kSweepDeg : 3.f * kSweepDeg - g_phaseDeg;
        ue_wrap::FRotator view = E::GetControlRotation(controller);
        view.Yaw = std::atan2(head.Y - me.Y, head.X - me.X) * kDegPerRad + offset;
        E::SetControlRotation(controller, view);
        return;
    }
}

}  // namespace

void Errors::Add(float px) {
    ++n;
    if (px < 2.f) ++under2;
    sumPx += px;
    if (px > maxPx) maxPx = px;
}

void Errors::Add(const Errors& other) {
    n += other.n;
    under2 += other.under2;
    sumPx += other.sumPx;
    if (other.maxPx > maxPx) maxPx = other.maxPx;
}

Errors BeforeTick(int degreesPerSecond) {
    // The reads and the turn are dispatches from between two ticks: a posted task run by one would move what is measured.
    const ue_wrap::game_thread::DrainHold hold;
    void* const player = coop::players::Registry::Get().Local();
    void* const controller = player ? ue_wrap::world_identity::LocalController() : nullptr;
    if (!controller) return {};
    ++g_frame;
    const Errors errors = Measure(controller);
    Turn(player, controller, degreesPerSecond);
    return errors;
}

}  // namespace coop::dev::tick_probe_plate
