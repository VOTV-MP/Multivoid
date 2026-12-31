// coop/dev/content_proof_paper_legs.cpp -- the host's script and judge of the paper legs of the content drill (see
// coop/dev/content_proof.h): `paper_draw` (a client draws and closes; the host and a second client equal), `paper_host` (the host
// draws; a client equal), `paper_forced` (the host ends a drawer's claim; the drawing still crosses), `paper_join` (one paper drawn
// before a joiner's cut, one after; the joiner equal on both) and `paper_join_open` (a joiner arrives while the host's screen is
// open and gets the drawing once it closes) and `paper_stale` (a client whose copy is behind meets the revision gate at its open).
// `paper_new`: a client's pencil makes a paper of a sheet; drawn and closed, it is on the host and the second client too.
// Each verdict is said at the event that decides it; a bound says only INVALID (content_proof_host.cpp).

#include "content_proof_detail.h"

#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/paper_drawable.h"

#include <vector>

namespace coop::dev::content_proof::detail {
namespace {

namespace PD = coop::object_content::paper_drawable;
namespace OCD = coop::object_content::dev;

constexpr int kA = 1, kB = 2;   // the clients' slots

constexpr int kNew = 2;         // paper_new: the board the client's paper is, behind the host's own two

// A writer's capture, the host's paper after applying it, a remote's paper after the host's copy, and the bytes of that copy.
struct Three {
    bool cap = false, host = false, app = false, by = false;
    uint32_t cCap = 0, cHost = 0, cApp = 0, cBy = 0;
};

struct State {
    int ph = 0;
    Three t;
    bool haveBlank = false;
    uint32_t blank = 0;
    bool keysSent = false;
    int joiner = 0;
    bool h0 = false, h1 = false, j0 = false, j1 = false;
    uint32_t ch0 = 0, ch1 = 0, cj0 = 0, cj1 = 0;
    bool gateRefused = false, bHeld = false, bLanded = false;   // paper_stale: B's open met the gate, B's copy was held, B's copy landed
    uint32_t cb = 0;                                            // and B's paper after that copy
};
State g_p;

int PapersOf(Leg leg) { return leg == Leg::PaperJoin ? 2 : 1; }

// The three-way agreement of a paper leg: the writer's own capture, the host's paper after applying it, and (when `remote` is a
// slot) that remote's paper and the bytes it was sent. False when a verdict was said.
bool Agree(const Ev& e, int writer, int remote, const char* leg) {
    Three& t = g_p.t;
    if (e.code == PCaptured && e.who == writer) { t.cap = true; t.cCap = e.crc; }
    else if (e.code == HApplied && e.slot == writer) { t.host = true; t.cHost = e.crc; }
    else if (remote > 0 && e.code == PApplied && e.who == remote && e.aux != 2) { t.app = true; t.cApp = e.crc; }
    else if (remote > 0 && e.code == PBytes && e.who == remote) { t.by = true; t.cBy = e.crc; }
    else return true;
    if (t.cap && t.host && t.cCap != t.cHost) {
        Fail("the writer's capture (CRC %08x) and the host's paper after applying it (%08x) differ", t.cCap, t.cHost);
        return false;
    }
    if (t.app && t.host && t.cApp != t.cHost) {
        Fail("the remote's paper after the host's copy (CRC %08x) differs from the host's (%08x)", t.cApp, t.cHost);
        return false;
    }
    if (t.by && t.host && t.cBy != t.cHost) {
        Fail("the bytes the remote received (CRC %08x) are not the host's re-encode of its paper (%08x)", t.cBy, t.cHost);
        return false;
    }
    const bool done = t.cap && t.host && (remote <= 0 || (t.app && t.by));
    if (!done) return true;
    if (g_p.haveBlank && g_p.blank == t.cHost) {
        Invalid("%s: the stroke left no mark on the paper", leg);
        return false;
    }
    if (CurrentLeg() == Leg::PaperNew)
        if (const char* const wrong = NewPaperWrong(kNew)) {
            Fail("the client's new paper: %s", wrong);
            return false;
        }
    Pass("%s: the capture, the host's paper%s agree (CRC %08x)", leg, remote > 0 ? ", the remote's paper and its received bytes" : "", t.cHost);
    return false;
}

// The refusals of a write that any leg with a client writer says FAIL on, at the event.
bool WriterOk(const Ev& e, int writer) {
    if (e.code == PCancelled && e.who == writer) {
        Invalid("the writer's open of the paper was cancelled (reason %u)", e.aux);
        return false;
    }
    if (e.code == PSendEnded && e.who == writer && writer > 0 && e.aux == 0) {
        Fail("the host did not apply the writer's picture: its send ended refused");
        return false;
    }
    if (e.code == PNoInk && e.who == writer) {
        Fail("the lane read the writer's paper back as unchanged after its stroke: nothing was sent");
        return false;
    }
    return true;
}

// The joiner's paper reports, kept as they come; JoinCheck compares them with the host's as soon as both are known.
void JoinStore(const Ev& e) {
    if (e.who != g_p.joiner || g_p.joiner == 0 || e.code != PApplied) return;
    if (e.k == 0) { g_p.j0 = true; g_p.cj0 = e.crc; }
    else if (e.k == 1) { g_p.j1 = true; g_p.cj1 = e.crc; }
}

bool JoinCheck(int papers) {
    State& s = g_p;
    if (s.h0 && s.j0 && s.ch0 != s.cj0) {
        Fail("the joiner's paper 0 (CRC %08x) differs from the host's (%08x)%s", s.cj0, s.ch0,
             papers == 2 ? ": a drawing the host saved before the joiner's cut did not arrive as it was" : "");
        return false;
    }
    if (s.h1 && s.j1 && s.ch1 != s.cj1) {
        Fail("the joiner's paper 1 (CRC %08x) differs from the host's (%08x): a drawing made after the cut did not cross", s.cj1, s.ch1);
        return false;
    }
    if (s.h0 && s.j0 && (papers == 1 || (s.h1 && s.j1))) {
        Pass("paper_join%s: the joiner's papers equal the host's (CRC %08x%s)", papers == 1 ? "_open" : "", s.ch0,
             papers == 2 ? ", and the paper drawn after the cut" : "");
        return false;
    }
    return true;
}

// paper_stale: A draws and closes; B's open comes at the free of A's claim, while B's copy of A's picture is held (content_hold_copy_ms),
// so the revision gate refuses it; PASS when B's copy then equals the host's paper after A. A B whose open passes inks and closes, and
// FAIL is said at the host's apply of its picture, which the gate would have kept from drawing over A's.
void StaleJudge(coop::net::Session& s, const Ev& e) {
    State& p = g_p;
    if (!WriterOk(e, kA)) return;
    if (e.code == PCopyHeld && e.who == kB) p.bHeld = true;
    if (e.code == PGranted && e.who == kA && p.ph == 0) {
        p.ph = 1;
        SendCmd(s, kA, CmdPaperInk, 0, 1);
        SendCmd(s, kA, CmdPaperClose, 0);
        return;
    }
    if (e.code == PGranted && e.who == kB && p.ph == 1) {
        p.ph = 2;
        SendCmd(s, kB, CmdPaperInk, 0, 2);
        SendCmd(s, kB, CmdPaperClose, 0);
        return;
    }
    if (e.code == HApplied && e.slot == kB)
        return Fail("B opened the paper while its copy of A's picture was behind, and its picture applied on the host over A's (CRC %08x, "
                    "A's %08x)", e.crc, p.ch0);
    if (e.code == HApplied && e.slot == kA && !p.h0) { p.h0 = true; p.ch0 = e.crc; }
    if (e.code == PCancelled && e.who == kB && e.aux == OCD::kCancelGate) p.gateRefused = true;
    if (e.code == PApplied && e.who == kB && e.aux != 2) { p.bLanded = true; p.cb = e.crc; }
    if (!p.gateRefused || !p.h0 || !p.bLanded) return;
    if (p.cb != p.ch0) return Fail("B's paper after the host's copy (CRC %08x) differs from the host's (%08x)", p.cb, p.ch0);
    if (!p.bHeld) return Invalid("paper_stale: B held no copy: set content_hold_copy_ms on the clients");
    Pass("paper_stale: B's open was refused while its copy was behind, and its copy then equals A's (CRC %08x)", p.ch0);
}

}  // namespace

void PaperBegin(coop::net::Session& s) {
    std::vector<uint8_t> png;
    if (Readback(0, png)) {
        g_p.haveBlank = true;
        g_p.blank = CrcOf(png.data(), png.size());
    }
    switch (CurrentLeg()) {
    case Leg::PaperDraw:
    case Leg::PaperForced:
        SendCmd(s, kA, CmdDown, 0);
        break;
    case Leg::PaperNew:
        SendCmd(s, kA, CmdPaperNew, kNew);
        break;
    case Leg::PaperStale:
        SendCmd(s, kB, CmdArmFree, 0);   // B opens at the free of A's claim, while its copy of A's picture is held
        SendCmd(s, kA, CmdDown, 0);
        break;
    case Leg::PaperHost:
    case Leg::PaperJoin:
    case Leg::PaperJoinOpen:
        QueueStep(Op::Down, 0, 0);
        break;
    default:
        break;
    }
}

void PaperJudge(coop::net::Session& s, const Ev& e) {
    State& p = g_p;
    switch (CurrentLeg()) {
    case Leg::PaperDraw:
        if (!WriterOk(e, kA)) return;
        if (e.code == PGranted && e.who == kA && p.ph == 0) {
            p.ph = 1;
            SendCmd(s, kA, CmdPaperInk, 0, 1);
            SendCmd(s, kA, CmdPaperClose, 0);
            return;
        }
        Agree(e, kA, kB, "paper_draw");
        return;
    case Leg::PaperHost:
        if (!WriterOk(e, 0)) return;
        if (e.code == PGranted && e.who == 0 && p.ph == 0) {
            p.ph = 1;
            QueueStep(Op::Ink, 0, 1);
            QueueStep(Op::Up, 0, 0);
            return;
        }
        Agree(e, 0, kA, "paper_host");
        return;
    case Leg::PaperForced:
        if (!WriterOk(e, kA)) return;
        if (e.code == PGranted && e.who == kA && p.ph == 0) {
            p.ph = 1;
            SendCmd(s, kA, CmdPaperInk, 0, 1);   // inked, and the screen left open: nothing closes it but the host
            return;
        }
        if (e.code == PInked && e.who == kA && p.ph == 1) {
            wchar_t claimKey[24];
            if (!PD::drill::ClaimKeyOf(KeyOfBoard(0), claimKey, 24)) return Invalid("the paper's claim key did not form");
            p.ph = 2;
            Fact("the drawer's paper is inked and open: the host ends its claim");
            coop::device_occupancy::RequestEnd(claimKey);
            return;
        }
        Agree(e, kA, 0, "paper_forced");
        return;
    case Leg::PaperJoin:
        JoinStore(e);
        if (!WriterOk(e, 0)) return;
        if (e.code == PGranted && e.who == 0 && p.ph == 0 && e.k == 0) {
            p.ph = 1;
            QueueStep(Op::Ink, 0, 1);
            QueueStep(Op::Up, 0, 0);
        } else if (e.code == HApplied && e.slot == 0 && e.k == 0 && p.ph == 1) {
            p.ph = 2;
            p.h0 = true;
            p.ch0 = e.crc;
            Fact("paper 0 is drawn and applied on the host: it waits for a joiner's cut");
        } else if (e.code == HJoinCut && p.ph == 2) {
            // After the joiner's save was cut: this drawing is newer than what its world holds, so it is owed.
            p.ph = 3;
            p.joiner = e.slot;
            QueueStep(Op::Down, 1, 0);
        } else if (e.code == PGranted && e.who == 0 && e.k == 1 && p.ph == 3) {
            p.ph = 4;
            QueueStep(Op::Ink, 1, 2);
            QueueStep(Op::Up, 1, 0);
        } else if (e.code == HApplied && e.slot == 0 && e.k == 1 && p.ph == 4) {
            p.ph = 5;
            p.h1 = true;
            p.ch1 = e.crc;
        }
        JoinCheck(2);
        return;
    case Leg::PaperJoinOpen:
        JoinStore(e);
        if (!WriterOk(e, 0)) return;
        if (e.code == PGranted && e.who == 0 && p.ph == 0) {
            p.ph = 1;
            QueueStep(Op::Ink, 0, 1);   // inked and left open: the joiner arrives while the screen shows
        } else if (e.code == PInked && e.who == 0 && p.ph == 1) {
            Fact("paper 0 is inked and open: it waits for a joiner");
        } else if (e.code == HJoinCut && p.ph == 1) {
            p.ph = 2;
            p.joiner = e.slot;
            QueueStep(Op::Up, 0, 0);
        } else if (e.code == HApplied && e.slot == 0 && e.k == 0 && p.ph == 2) {
            p.ph = 3;
            p.h0 = true;
            p.ch0 = e.crc;
        }
        JoinCheck(1);
        return;
    case Leg::PaperNew:
        if (!WriterOk(e, kA)) return;
        if (e.code == PRefusedHere && e.who == kA) return Fail("the host refused the client's claim of the paper it made (reason %u)", e.aux);
        if (e.code == PUnsent && e.who == kA) return Fail("the client's drawing on the paper it made was never sent");
        if (e.code == PNewPaper && e.who == kA) {
            SetKey(e.k, e.key);
            SendKey(s, kB, e.k, e.key);
            SendCmd(s, kA, CmdPaperInk, e.k, 1);
            SendCmd(s, kA, CmdPaperClose, e.k);
            return;
        }
        Agree(e, kA, kB, "paper_new");
        return;
    case Leg::PaperStale:
        StaleJudge(s, e);
        return;
    default:
        return;
    }
}

// The host's tick: the joiner is named the papers once its world is up (a key is three marker words, and a joiner is told nothing
// before it loads).
void PaperTick(coop::net::Session& s) {
    if ((CurrentLeg() != Leg::PaperJoin && CurrentLeg() != Leg::PaperJoinOpen) || g_p.keysSent) return;
    const int joiner = VariantSlot();
    if (joiner < 1) return;
    for (int k = 0; k < PapersOf(CurrentLeg()); ++k) SendKey(s, joiner, k, KeyOfBoard(k));
    g_p.keysSent = true;
    Fact("slot %d is up: it is named the paper(s)", joiner);
}

void PaperReset() { g_p = State{}; }

}  // namespace coop::dev::content_proof::detail
