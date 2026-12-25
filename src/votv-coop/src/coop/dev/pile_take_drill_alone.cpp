// coop/dev/pile_take_drill_alone.cpp -- the arm plate_alone: a host with no guest takes the computer cover off by the game's own
// action, from the stand and with the view the guest of arm `plate` has, and it is held as that guest holds it. See
// coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/desk/analog_desk.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace AD = ue_wrap::analog_desk;

constexpr uint64_t kBoundMs = 180000;

enum class Step { Settle, Landed, Held };

Step g_step = Step::Settle;
uint64_t g_since = 0;
ue_wrap::FVector g_at{};
ue_wrap::CachedObjRef g_piece;
int g_frame = 0;

void Waiting(const char* what) {
    if (g_since == 0) g_since = NowMs();
    if (NowMs() - g_since > kBoundMs) Verdict(Outcome::Invalid, "%s", what);
}

}  // namespace

void PlateAloneTick() {
    void* const me = coop::players::Registry::Get().Local();
    void* const desk = AD::Find();
    if (g_step == Step::Settle) {
        void* const mesh = desk ? AD::PlateMesh(desk, 0) : nullptr;
        uint8_t bits = 0;
        if (!me || !coop::host_world_settle::Settled() || !mesh || !E::TryGetComponentLocation(mesh, g_at) ||
            !AD::ReadPlates(desk, bits))
            return Waiting("the host's world or its desk never stood");
        if (!(bits & 1u)) return Verdict(Outcome::Invalid, "the desk's plate 0 is off");
        if (!(bits & 0x10u) && (!SetDeskLook(desk, 0) || !ue_wrap::component_calls::CallParamlessNamed(desk, L"unscrewPanel")))
            return Verdict(Outcome::Invalid, "plate 0 could not be unbolted");
        if (!Stage(me, g_at, nullptr, kDeskBackSide, true)) return Verdict(Outcome::Invalid, "no stand beside the desk");
        g_since = 0;
        g_step = Step::Landed;
        return;
    }
    if (g_step == Step::Landed) {
        if (!Landed(me)) return Waiting("the host never stood at its place");
        Face(me, g_at);
        Hands h;
        uint8_t bits = 0;
        if (!ReadHands(me, h) || h.grab) return Verdict(Outcome::Invalid, "the host's hand is not empty before the take");
        if (!desk || !AD::ReadPlates(desk, bits) || (bits & 0x11u) != 0x11u)
            return Verdict(Outcome::Invalid, "plate 0 is not on and unbolted before the press");
        if (!SetDeskLook(desk, 0) || !SetLooking(me) || !PressE(desk, me) || !ReadHands(me, h))
            return Verdict(Outcome::Invalid, "the press could not run");
        if (!h.grab) return Verdict(Outcome::Fail, "the game's take-off put nothing in the hand");
        g_piece.Set(h.grab);
        g_since = 0;
        g_step = Step::Held;
        return;
    }
    void* const piece = g_piece.Get();
    Hands h;
    if (!ReadHands(me, h)) return Waiting("the host's hand could not be read");
    if (!piece || h.grab != piece) {
        SayLetGo(me, piece, g_frame);
        return Verdict(Outcome::Fail, "the cover left the hand by itself at frame %d", g_frame);
    }
    ++g_frame;
    if (g_frame != 1 && g_frame != 15 && g_frame != kNearFrame && g_frame != kHeldFrame) return;
    const float gap = SayHold(me, piece, g_frame);
    if (g_frame < kNearFrame) return;
    if (gap < 0.f) return Verdict(Outcome::Invalid, "the hold point could not be read");
    if (!Gripped(me, piece)) return Verdict(Outcome::Fail, "the cover is named in the hand and not gripped");
    if (gap >= kNearCm) return Verdict(Outcome::Fail, "the cover stands %.0f cm from the hold point", gap);
    if (g_frame == kHeldFrame)
        Verdict(Outcome::Pass, "the game's own take-off puts the cover in the hand, %.0f cm from the hold point, held %d frames", gap,
                g_frame);
}

void PlateAloneReset() {
    g_step = Step::Settle;
    g_since = 0;
    g_piece.Reset();
    g_frame = 0;
}

}  // namespace coop::dev::pile_take_drill::detail
