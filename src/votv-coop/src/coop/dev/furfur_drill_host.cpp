// coop/dev/furfur_drill_host.cpp -- see coop/dev/furfur_drill_host.h.

#include "furfur_drill_host.h"

#include "coop/creatures/furfur_gaze.h"
#include "coop/creatures/furfur_haunt.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/moderation/moderation.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::furfur_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr float kMaxTimer = 600.f;  // its own timer must not end a showing the drill is still judging

struct Line {
    uint32_t seq = 0, answeredSeq = 0, value = 0;
    Cmd cmd = Cmd::Hello;
    int hellos = 0;
};
Line g_lines[coop::net::kMaxPeers];
uint32_t g_read = 0;
Host g_host;
bool g_told = false;  // the guests know the drill ended

void ReadAnswers() {
    for (const uint32_t n = DM::Count(DM::Tag::kFurfur); g_read < n; ++g_read) {
        const Word w = ReadWord(DM::TokenAt(DM::Tag::kFurfur, g_read));
        if (!w.answer || w.slot <= 0 || w.slot >= coop::net::kMaxPeers) continue;
        Line& line = g_lines[w.slot];
        if (w.cmd == Cmd::Hello) {
            ++line.hellos;
            Fact("slot %d's world is ready (%d)", w.slot, line.hellos);
        } else if (w.cmd == line.cmd && w.seq == (line.seq & 0xFFF)) {
            line.answeredSeq = line.seq;
            line.value = w.value;
        }
    }
}

}  // namespace

void Next(Host& h, int step) {
    h.step = step;
    h.ticks = 0;
    h.since = Now();
}

bool Late(Host& h, const char* waiting, uint64_t bound) {
    if (Now() - h.since <= bound) return false;
    Invalid("step %d waited %llu s on %s", h.step, static_cast<unsigned long long>(bound / 1000), waiting);
    return true;
}

void Order(Host& h, Cmd cmd, int slot) {
    Line& line = g_lines[slot];
    ++line.seq;
    line.cmd = cmd;
    DM::SendToSlot(*h.s, slot, DM::Tag::kFurfur, OrderWord(cmd, slot, line.seq));
    Fact("order %u to slot %d", static_cast<unsigned>(cmd), slot);
}

bool Answered(int slot, uint32_t& value) {
    const Line& line = g_lines[slot];
    if (line.seq == 0 || line.answeredSeq != line.seq) return false;
    value = line.value;
    return true;
}

int Hellos(int slot) { return g_lines[slot].hellos; }

void* Furfur(const Host& h) { return h.f.Get(); }

coop::furfur_haunt::DevView View(const Host& h) {
    coop::furfur_haunt::DevView v{};
    coop::furfur_haunt::DevRead(h.f.Get(), v);
    return v;
}

void Quiet(const Host& h) {
    for (void* o : R::FindObjectsByClass(L"wendussy_C"))
        if (o && o != h.f.Get() && R::IsLive(o)) F::Tune(o, 0.f, 30.f, kMaxTimer);
}

bool PlayerAt(int slot, ue_wrap::FVector& out) {
    if (slot == 0) return E::TryGetActorLocation(coop::players::Registry::Get().Local(), out);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->GetActor() && E::TryGetActorLocation(rp->GetActor(), out);
}

bool Here(int slot) {
    ue_wrap::FVector at{};
    return Hellos(slot) > 0 && PlayerAt(slot, at);
}

// Where its `move` may begin beside `slot`'s player: `move` asks of the place it stands at, not of the one it has found, that
// it is farther than radius.X from the player and within 700 m of the map's middle on each axis.
static bool Beside(int slot, ue_wrap::FVector& at) {
    if (!PlayerAt(slot, at)) return false;
    at.X += at.X > 0.f ? -(kRadiusNear + 500.f) : kRadiusNear + 500.f;
    return std::fabs(at.X) < kMapHalfCm && std::fabs(at.Y) < kMapHalfCm;
}

bool LetMove(Host& h, int slot) {
    void* const f = h.f.Get();
    ue_wrap::FVector at{};
    if (!f || !F::SetRadius(f, h.radius)) return false;
    return View(h).shown || (Beside(slot, at) && E::SetActorLocation(f, at));
}

bool Spawn(Host& h, int slot) {
    void* const cls = ue_wrap::object_index::ClassByName(L"wendussy_C");
    ue_wrap::FVector at{};
    if (!cls || !F::EnsureResolved() || !Beside(slot, at)) return false;
    void* const f = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, 0);
    if (!f || !F::Tune(f, 1.f, 1.f, kMaxTimer) || !Reach(f, kRadiusNear, kRadiusFar) || !F::Radius(f, h.radius) ||
        !E::FinishDeferredSpawn(f, at, ue_wrap::FRotator{}))
        return false;
    h.f.Set(f);
    Fact("a Furfur stands beside slot %d", slot);
    return true;
}

uint32_t Answers(const Host& h, bool* last) {
    uint32_t n = 0;
    bool said = false;
    if (!coop::furfur_gaze::DevSens(h.f.Get(), n, said)) n = 0, said = false;
    if (last) *last = said;
    return n;
}

bool Setup(Host& h, int slot, bool hostFaces) {
    void* const f = h.f.Get();
    if (h.setup > 0 && !f) {
        Invalid("the drill's Furfur is gone");
        return false;
    }
    if (f) {
        if (hostFaces) Face(f);
        else if (h.setup >= 2) TurnAway(f);
    }
    switch (h.setup) {
    case 0: {
        if (!f) {
            if (!Spawn(h, slot)) Invalid("no Furfur could be born beside slot %d", slot);
            else Quiet(h);
            return false;
        }
        if (!LetMove(h, slot)) {
            Invalid("the drill's Furfur could not be put back beside slot %d", slot);
            return false;
        }
        h.appears0 = View(h).appears;
        coop::furfur_haunt::DevHaunt(f, static_cast<uint8_t>(slot));
        h.setup = 1;
        h.since = Now();
        return false;
    }
    case 1: {
        const auto v = View(h);
        if (v.appears > h.appears0 && v.shown) {
            if (v.slot != slot) {
                Fail("it haunts slot %u, not slot %d that was asked", v.slot, slot);
                return false;
            }
            Order(h, Cmd::Face, slot);
            h.setup = 2;
            h.since = Now();
        } else {
            Late(h, "its own `move` to place it behind cover");
        }
        return false;
    }
    default: {
        const auto v = View(h);
        if (!v.shown) {  // nothing but its cover line can end it yet: radius.X still keeps it
            h.setup = 0;
            if (++h.retakes > kRetakes) Invalid("its cover line ended it %d times before it was faced", h.retakes);
            return false;
        }
        uint32_t seen = 0;
        if (!Answered(slot, seen)) {
            Late(h, "the haunted guest to see it");
            return false;
        }
        ue_wrap::FVector who{}, where{};
        if (!PlayerAt(slot, who) || !E::TryGetActorLocation(f, where)) return false;
        const float dx = who.X - where.X, dy = who.Y - where.Y, dz = who.Z - where.Z;
        const float past = std::sqrt(dx * dx + dy * dy + dz * dz) + 1000.f;
        Reach(f, past, (std::max)(past + 500.f, kRadiusFar));
        h.answers0 = Answers(h);
        h.vanishes0 = v.vanishes;
        h.setup = 0;
        Fact("set up: slot %d faces it, radius.X %.0f: only the view keeps it", slot, past);
        return true;
    }
    }
}

int Keeps(const Host& h) {
    if (View(h).vanishes > h.vanishes0) return -1;
    return Answers(h) >= h.answers0 + kKeeps ? 1 : 0;
}

void Retake(Host& h, const char* what, int setupStep) {
    bool lastSeen = false;
    const uint32_t n = Answers(h, &lastSeen);
    if (n == 0 || !lastSeen) {
        Fail("%s", what);
        return;
    }
    if (++h.retakes > kRetakes) {
        Invalid("its cover line ended the showing %d times", h.retakes);
        return;
    }
    Fact("its cover line ended the showing: taken again (%d)", h.retakes);
    h.setup = 0;
    Next(h, setupStep);
}

bool Kick(int slot) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(slot);
    return row.occupied() && coop::moderation::KickPlayer(
                                 coop::moderation::TokenFor(slot, row.playerNo, row.bornGeneration), "furfur drill",
                                 "") == coop::moderation::ModResult::Done;
}

void HostTick(coop::net::Session& s) {
    if (Ended()) {
        if (!g_told) {
            g_told = true;
            if (g_host.walk) coop::director::CancelBackgroundWalk(*g_host.walk);
            for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
                if (g_lines[slot].hellos > 0) Order(g_host, Cmd::End, slot);
        }
        return;
    }
    if (!coop::host_world_settle::Settled()) return;   // a host announces no world: the word is a guest's
    g_host.s = &s;
    if (!g_host.since) g_host.since = Now();
    ++g_host.ticks;
    ReadAnswers();
    if (g_host.watch.on && g_host.ticks % 5 == 0) g_host.watch.Look();
    switch (TheArm()) {
    case Arm::Seen: SeenArm(g_host); break;
    case Arm::Own: OwnArm(g_host); break;
    case Arm::Last: LastArm(g_host); break;
    case Arm::Alone: AloneArm(g_host); break;
    case Arm::Every: EveryArm(g_host); break;
    case Arm::Skull: SkullArm(g_host); break;
    case Arm::Toilet: ToiletArm(g_host); break;
    default: break;
    }
}

}  // namespace coop::dev::furfur_drill::detail
