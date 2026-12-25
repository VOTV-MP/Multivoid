// coop/dev/pile_take_probe_brick.cpp -- the guest's leg on a prop the host made: the pick-up of the host's brick copy by the
// game's own pickupObjectDirect, what the hands then hold, and the times of the hand take and of the brick's arrival. See
// coop/dev/pile_take_probe.h.

#include "pile_take_probe_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_peer.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/local_streams.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <string>
#include <unordered_map>

namespace coop::dev::pile_take_probe::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;

constexpr uint64_t kArrivalBoundMs = 120000;   // the host's brick never arrives: INVALID
constexpr uint64_t kStreamBoundMs = 10000;     // the held stream never takes the copy: printed
constexpr int      kHandFrames = 60;

enum class Step { Await, Watch, Stream, Release };

// The host's word: two markers, the wall clock of its spawn (low 32 bits) and the brick's element id.
uint32_t g_read = 0, g_giveWall = 0, g_eid = 0, g_presentWall = 0;
bool g_worded = false, g_present = false, g_presentAtSpawn = false;
int g_presentPing = -1;
std::unordered_map<uint32_t, uint32_t> g_arrived;   // brick spawns applied from the host: element id -> wall clock

Step g_step = Step::Await;
ue_wrap::CachedObjRef g_copy;
uint64_t g_at = 0, g_logMark = 0;
int g_frame = 0;
void* g_grab = nullptr;   // compared only, to print a change
void* g_hold = nullptr;

int Mobility(void* actor) {
    void* const root = E::RootComponentOf(actor);
    const int32_t off = root ? R::FindPropertyOffset(R::ClassOf(root), L"Mobility") : -1;
    return off >= 0 ? *(static_cast<const uint8_t*>(root) + off) : -1;
}

std::wstring HeldText(void* held) {
    std::wstring t = ClassOrNone(held);
    if (held && held == g_copy.Get()) t += L" (the copy)";
    return t;
}

void SayHands(void* me, bool always) {
    Hands h;
    if (!ReadHands(me, h)) return;
    if (always || h.grab != g_grab || h.hold != g_hold)
        Say("hostborn: frame %d grabbing_actor=%ls holding_actor=%ls", g_frame, HeldText(h.grab).c_str(), HeldText(h.hold).c_str());
    g_grab = h.grab;
    g_hold = h.hold;
}

void SayTimes() {
    const TakeTimes& t = HandTimes();
    if (t.grabbed)
        Say("timing: the hand take's call to grabbing_actor set %llu ms, ping %d ms",
            static_cast<unsigned long long>(t.grabbedMs - t.callMs), t.pingMs);
    else
        Say("timing: the hand take's call to grabbing_actor set: never set, ping %d ms", t.pingMs);
    Say("timing: the host's brick spawn to its copy on this peer %u ms (%s), ping %d ms", g_presentWall - g_giveWall,
        g_presentAtSpawn ? "the copy stood as its spawn was applied" : "the copy was first seen at a later tick", g_presentPing);
    Say("timing done");
}

}  // namespace

void GuestNoteSpawn(const coop::net::PropSpawnPayload& p) {
    const uint32_t eid = p.elementId;
    if (!eid || ProbeWireText(p.propName.data, p.propName.len, sizeof(p.propName.data)) != kBrickRow) return;
    if (coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)))
        g_arrived.emplace(eid, static_cast<uint32_t>(WallMs()));
}

void BrickPoll(coop::net::Session& s) {
    if (!g_worded && DM::Count(DM::Tag::kPileTake) >= g_read + 2) {
        g_giveWall = DM::TokenAt(DM::Tag::kPileTake, g_read);
        g_eid = DM::TokenAt(DM::Tag::kPileTake, g_read + 1);
        g_read += 2;
        g_worded = true;
        Say("hostborn: the host names its brick eid=%u", g_eid);
    }
    if (!g_worded || g_present || !coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid))) return;
    const auto it = g_arrived.find(g_eid);
    g_presentAtSpawn = it != g_arrived.end();
    g_presentWall = g_presentAtSpawn ? it->second : static_cast<uint32_t>(WallMs());
    g_presentPing = s.rttMsForSlot(0);
    g_present = true;
}

bool BrickStep(void* me) {
    if (g_step == Step::Await) {
        if (!g_at) g_at = NowMs();
        void* const copy = g_present ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
        if (!copy) {
            if (NowMs() - g_at > kArrivalBoundMs)
                Invalid("hostborn", "no copy of the host's brick to pick up in 120 s (the host's word here=%d, a copy seen=%d)",
                        g_worded ? 1 : 0, g_present ? 1 : 0);
            return false;
        }
        if (!HandsReleased("hostborn", me)) return false;
        g_copy.Set(copy);
        Say("hostborn: copy %ls %ls", PieceText(copy).c_str(), EidText(g_eid).c_str());
        Say("hostborn: copy root simulates=%d collision=%d mobility=%d root class=%ls", E::IsActorRootSimulatingPhysics(copy) ? 1 : 0,
            E::GetActorRootCollisionEnabled(copy), Mobility(copy), ClassOrNone(E::RootComponentOf(copy)).c_str());
        Say("hostborn: before the pick-up, copy to the hold point %.0f cm", HoldGap(me, copy));
        g_logMark = coop::dev::drill_peer::LogSize();
        g_frame = 0;
        if (!SetLooking(me) || !CallPickupDirect(me, copy)) {
            Invalid("hostborn", "isLookingAt has no field, or pickupObjectDirect could not run");
            return false;
        }
        SayHands(me, true);
        g_step = Step::Watch;
        return false;
    }
    if (g_step == Step::Watch) {
        ++g_frame;
        SayHands(me, false);
        if (g_frame < kHandFrames) return false;
        SayHands(me, true);
        if (g_copy.Get()) Say("hostborn: after %d frames, copy to the hold point %.0f cm", g_frame, HoldGap(me, g_copy.Get()));
        else Say("hostborn: after %d frames the copy is gone", g_frame);
        g_at = NowMs();
        g_step = g_grab || g_hold ? Step::Stream : Step::Release;
        return false;
    }
    if (g_step == Step::Stream) {
        void* const copy = g_copy.Get();
        if (copy && coop::local_streams::LastHeldActor() == copy) {
            std::string line;
            const bool said = coop::dev::drill_peer::LineSince(g_logMark, "net: NEW held actor", line);
            const size_t from = said ? line.find("net: NEW held actor") : std::string::npos;
            Say("hostborn: the held stream has the copy; its line: %s",
                from == std::string::npos ? "none" : line.c_str() + from);
        } else if (NowMs() - g_at < kStreamBoundMs) {
            return false;
        } else {
            Say("hostborn: the held stream did not take the copy in 10 s");
        }
        g_step = Step::Release;
        return false;
    }
    if (!HandsReleased("hostborn", me)) return false;
    Say("hostborn done");
    SayTimes();
    return true;
}

void BrickReset() {
    g_read = DM::Count(DM::Tag::kPileTake);
    g_giveWall = g_eid = g_presentWall = 0;
    g_worded = g_present = g_presentAtSpawn = false;
    g_presentPing = -1;
    g_arrived.clear();
    g_step = Step::Await;
    g_copy.Reset();
    g_at = g_logMark = 0;
    g_frame = 0;
    g_grab = g_hold = nullptr;
}

}  // namespace coop::dev::pile_take_probe::detail
