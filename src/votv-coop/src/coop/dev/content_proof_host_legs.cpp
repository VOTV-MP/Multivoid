// coop/dev/content_proof_host_legs.cpp -- the host's judging of the board, claim, cross, claimjoin, handoff and cap legs (see
// coop/dev/content_proof.h). Each leg is a short script of the host's commands and the events it waits on; an event that breaks a
// rule says FAIL at once, and the PASS is said at the point after which nothing it rests on can change. A bound says only INVALID
// (the host's tick, content_proof_host.cpp).

#include "content_proof_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/whiteboard.h"

#include <map>
#include <vector>

namespace coop::dev::content_proof::detail {
namespace {

namespace OCD = coop::object_content::dev;
namespace WBK = coop::object_content::whiteboard;

constexpr int kA = 1, kB = 2;   // the two clients' slots

struct Crcs {
    std::map<uint32_t, uint32_t> byRev;   // a revision's CRC, when said
    bool Has(uint32_t rev) const { return byRev.count(rev) != 0; }
    uint32_t Of(uint32_t rev) const { return byRev.at(rev); }
};

// The host's board before any ink: a picture that reads back as this has not been inked, and equal CRCs then prove nothing.
struct Blank {
    bool have = false;
    uint32_t crc = 0;
};
Blank g_blank;

bool InkLeftMark(uint32_t crc) { return !g_blank.have || g_blank.crc != crc; }

// ---- board ----

struct BoardState {
    bool capA = false, host = false, appB = false, byB = false;
    uint32_t cA = 0, cH = 0, cAppB = 0, cBy = 0;
};
BoardState g_bd;

void BoardJudge(coop::net::Session&, const Ev& e) {
    BoardState& b = g_bd;
    if (e.code == PCancelled && e.who == kA) return Invalid("A's pen-down was cancelled: the board is not free");
    if (e.code == PCaptured && e.who == kA) { b.capA = true; b.cA = e.crc; }
    else if (e.code == HApplied && e.slot == kA) { b.host = true; b.cH = e.crc; }
    else if (e.code == PApplied && e.who == kB) { b.appB = true; b.cAppB = e.crc; }
    else if (e.code == PBytes && e.who == kB) { b.byB = true; b.cBy = e.crc; }
    else return;
    if (b.capA && b.host && b.cA != b.cH)
        return Fail("A's capture (CRC %08x) and the host's board after applying it (%08x) differ", b.cA, b.cH);
    if (b.appB && b.host && b.cAppB != b.cH)
        return Fail("B's board after the host's copy (CRC %08x) differs from the host's (%08x)", b.cAppB, b.cH);
    if (b.byB && b.host && b.cBy != b.cH)
        return Fail("the bytes B received (CRC %08x) are not the host's re-encode of its board (%08x)", b.cBy, b.cH);
    if (b.capA && b.host && b.appB && b.byB && !InkLeftMark(b.cH))
        return Invalid("board: the author's ink left no mark on the board (the pen material's first draw may have been lost)");
    if (b.capA && b.host && b.appB && b.byB)
        Pass("board: A's capture, the host's board, B's board and B's received bytes agree (CRC %08x)", b.cH);
}

// ---- claim ----

struct ClaimState {
    int st = 0;   // 0 the host holds, 1 the client's pen-down is out, 2 the host's picture, 3 the client's next pen-down
    bool hostGranted = false, sawEnd = false, freed = false, hHave = false, cHave = false;
    uint32_t hCrc = 0, cCrc = 0;
};
ClaimState g_cl;

void ClaimJudge(coop::net::Session& s, const Ev& e) {
    ClaimState& c = g_cl;
    if ((c.st == 1 || c.st == 2) && e.code == PRan && e.who == kA)
        return Fail("the client's pen-down on the board the host holds ran (its table named holder %u)", e.aux);
    switch (c.st) {
    case 0:
        if (e.code == PGranted && e.who == 0) c.hostGranted = true;
        // The client's table names the host: the pen-down it makes next is the one the lane must refuse.
        if (e.code == PMirrored && e.who == kA && e.aux == 0 && c.hostGranted) {
            SendCmd(s, kA, CmdDown, 0);
            c.st = 1;
        }
        return;
    case 1:
        if (e.code == PCancelled && e.who == kA) {
            Fact("the client's pen-down was cancelled (reason %u)", e.aux);
            QueueStep(Op::Up, 0, 0);
            QueueStep(Op::Ink, 0, 1);
            c.st = 2;
        }
        return;
    case 2:
        if (e.code == PSendEnded && e.who == 0 && e.aux == 1) c.sawEnd = true;
        else if ((e.code == CFreed && e.slot == 0) || (e.code == PFreed && e.who == kA)) {
            if (!c.sawEnd) return Fail("the host's claim was released before its picture's end");
            c.freed = true;
        } else if (e.code == HApplied && e.slot == 0) { c.hHave = true; c.hCrc = e.crc; }
        else if (e.code == PApplied && e.who == kA) { c.cHave = true; c.cCrc = e.crc; }
        else return;
        if (c.hHave && c.cHave && c.hCrc != c.cCrc)
            return Fail("the client's board after the host's copy (CRC %08x) differs from the host's (%08x)", c.cCrc, c.hCrc);
        if (c.freed && c.hHave && c.cHave && !InkLeftMark(c.hCrc))
            return Invalid("claim: the host's ink left no mark on its board (the pen material's first draw may have been lost)");
        if (c.freed && c.hHave && c.cHave) {
            SendCmd(s, kA, CmdDown, 0);
            c.st = 3;
        }
        return;
    case 3:
        if (e.code == PGranted && e.who == kA)
            Pass("claim: the client's pen-down on the host's board was cancelled, the host's release followed its picture's end, "
                 "and the client's next pen-down is granted (CRC %08x)", c.hCrc);
        else if (e.code == PCancelled && e.who == kA)
            Fail("the client's pen-down was cancelled although the host's picture applied there (reason %u)", e.aux);
        return;
    }
}

// ---- cross ----

struct CrossState {
    int holder = -1, loser = -1;
    bool forced[3] = {}, held[3] = {}, winnerSent = false, capW = false, host = false, appL = false;
    uint32_t cW = 0, cH = 0, cL = 0;
};
CrossState g_cr;

void CrossJudge(coop::net::Session& s, const Ev& e) {
    CrossState& c = g_cr;
    // A client's claims base held a row back (content_hold_claim_rows_ms): the crossing is made by it, so no PASS without both.
    if (e.code == PRowHeld) {
        if (e.who < 3) c.held[e.who] = true;
        return;
    }
    if (e.code == CGranted && e.k == 0) {
        if (c.holder >= 0 && c.holder != e.slot) return Fail("the claim table granted board 0 to slots %d and %d", c.holder, e.slot);
        c.holder = e.slot;
        return;
    }
    if (e.code == PCancelled && c.holder >= 0 && e.who != c.holder)
        return Invalid("no crossing: the second client's pen-down was cancelled by the first's claim already in its table");
    if (e.code == PForced && e.aux == coop::object_content::dev::kForceLost && e.who < 3) c.forced[e.who] = true;
    // The loser's table names the winner: its pen-up is asked for next, and the lane must have nothing to send for it.
    if (e.code == PMirrored && c.holder >= 0 && e.who != c.holder && e.aux == static_cast<uint32_t>(c.holder) && c.loser < 0) {
        c.loser = e.who;
        SendCmd(s, c.loser, CmdUp, 0);
        return;
    }
    if (e.code == PUpDone && c.loser >= 0 && e.who == c.loser && !c.winnerSent) {
        if (e.aux == 1) return;   // the loser's lane armed a picture: the host's refusal of it is the event that says so
        if (!c.forced[c.loser]) return Fail("the loser's lane did not end its stroke when it lost the claim");
        c.winnerSent = true;
        SendCmd(s, c.holder, CmdUp, 0, 1);
        return;
    }
    if (e.code == HRefused && c.loser >= 0 && e.slot == c.loser)
        return Fail("the loser of the crossing claim sent a picture and the host refused it (reason %u)", e.aux);
    if (e.code == PCaptured && e.who == c.holder) { c.capW = true; c.cW = e.crc; }
    else if (e.code == HApplied && e.slot == c.holder) { c.host = true; c.cH = e.crc; }
    // A lost race is answered with the board as it stands (the push-back), before the winner's stroke: the loser's copy
    // judged is the one it applies after the host applied the winner's picture.
    else if (e.code == PApplied && c.loser >= 0 && e.who == c.loser && c.host) { c.appL = true; c.cL = e.crc; }
    else return;
    if (c.capW && c.host && c.cW != c.cH) return Fail("the holder's capture (CRC %08x) and the host's board (%08x) differ", c.cW, c.cH);
    if (c.appL && c.host && c.cL != c.cH) return Fail("the loser's board after the host's copy (CRC %08x) differs from the host's (%08x)", c.cL, c.cH);
    if (c.capW && c.host && c.appL && !InkLeftMark(c.cH))
        return Invalid("cross: the holder's ink left no mark on the board (the pen material's first draw may have been lost)");
    if (c.capW && c.host && c.appL && !(c.held[kA] && c.held[kB]))
        return Invalid("cross: the hold was not applied (no held claim row from slot %d): set content_hold_claim_rows_ms on both "
                       "clients", c.held[kA] ? kB : kA);
    if (c.capW && c.host && c.appL)
        Pass("cross: slot %d held the claim, slot %d was forced out and sent nothing, every picture agrees (CRC %08x)", c.holder,
             c.loser, c.cH);
}

// ---- claimjoin ----

struct JoinState {
    int slot = 0;
    bool held = false, cut = false, owed = false, streamed = false, mirrored = false, applied = false, hHave = false, cmdDown = false;
    uint32_t rev = 0, hCrc = 0, jCrc = 0;
};
JoinState g_jn;

void JoinJudge(coop::net::Session& s, const Ev& e) {
    JoinState& j = g_jn;
    if (e.code == PGranted && e.who == 0 && !j.held) {
        j.held = true;
        Fact("HOLDING board 0 key %016llx: the joiner may start now", static_cast<unsigned long long>(KeyOfBoard(0)));
        return;
    }
    if (e.code == HJoinCut && j.held && !j.cut) {
        j.cut = true;
        j.slot = e.slot;
        // After the joiner's save was cut: the host's revision moves, so the board is owed to it.
        j.rev = OCD::ForceBump(WBK::kKind, KeyOfBoard(0));
        Ev read;
        read.code = HRead;
        read.k = 0;
        read.rev = j.rev;
        ScheduleRead(read);
        Fact("the joiner's save was cut for slot %d; the board's revision moved to %u", j.slot, j.rev);
        return;
    }
    if (!j.cut) return;
    // The order is judged at the apply, both events on the game thread: PBytes is said where a stream's bytes start on the
    // network side, so its place in the queue says nothing about which message arrived first.
    if (e.code == HRead) { j.hHave = true; j.hCrc = e.crc; }
    else if (e.code == HOwed && e.slot == j.slot && e.k == 0) j.owed = true;
    else if (e.code == HStream && e.slot == j.slot && e.k == 0 && e.rev == j.rev) j.streamed = true;
    else if (e.code == HDrained && e.slot == j.slot) {
        if (j.owed && !j.streamed) return Fail("the joiner's send set drained and the owed board (revision %u) was never sent", j.rev);
    } else if (e.code == PMirrored && e.who == j.slot && e.aux == 0) j.mirrored = true;
    else if (e.code == PApplied && e.who == j.slot) {
        if (!j.mirrored) return Fail("the board's picture reached the joiner before any claim row of the host's");
        j.applied = true;
        j.jCrc = e.crc;
    } else if (e.code == PRan && e.who == j.slot) return Fail("the joiner's pen-down on the board the host holds ran");
    else if (e.code == PCancelled && e.who == j.slot && j.cmdDown)
        return Pass("claimjoin: the joiner heard the host's claim before the board's picture, applied it (CRC %08x) and its pen-down "
                    "on the held board was cancelled", j.jCrc);
    else return;
    if (j.hHave && j.applied && j.hCrc != j.jCrc)
        return Fail("the joiner's board (CRC %08x) differs from the host's (%08x)", j.jCrc, j.hCrc);
    if (j.hHave && j.applied && !j.cmdDown) {
        j.cmdDown = true;
        SendCmd(s, j.slot, CmdDown, 0);
    }
}

// ---- handoff ----

struct HandoffState {
    int ph = 0;
    bool gateCancelled = false, bLanded = false, bHeld = false;
    Crcs host, b, a;
    uint32_t r1 = 0, r2 = 0, r3 = 0, capB = 0;
    bool haveCapB = false;
};
HandoffState g_hd;

void HandoffJudge(coop::net::Session& s, const Ev& e) {
    HandoffState& h = g_hd;
    // B's apply of a copy was held back (content_hold_copy_ms): the gate is met by it, so no PASS without it.
    if (e.code == PCopyHeld) {
        if (e.who == kB) h.bHeld = true;
        return;
    }
    // The crc tables, by whose board read them.
    if (e.code == HApplied) h.host.byRev[e.rev] = e.crc;
    if (e.code == PBytes && e.who == kB) h.bLanded = true;   // the copy came, before its board is read
    if (e.code == PApplied && e.who == kB) h.b.byRev[e.rev] = e.crc;
    if (e.code == PApplied && e.who == kA) h.a.byRev[e.rev] = e.crc;
    if (e.code == PApplied) {
        const Crcs& mine = e.who == kB ? h.b : h.a;
        if (h.host.Has(e.rev) && mine.Of(e.rev) != h.host.Of(e.rev))
            return Fail("slot %u's board after the host's copy of revision %u (CRC %08x) differs from the host's (%08x)",
                        static_cast<unsigned>(e.who), e.rev, mine.Of(e.rev), h.host.Of(e.rev));
    }
    if (e.code == HApplied) {
        for (const Crcs* c : {&h.b, &h.a})
            if (c->Has(e.rev) && c->Of(e.rev) != e.crc)
                return Fail("a client's board after the host's copy of revision %u (CRC %08x) differs from the host's (%08x)", e.rev,
                            c->Of(e.rev), e.crc);
    }
    switch (h.ph) {
    case 0:
        // A's first picture; B's pen-down fires at the free and must meet the gate.
        if (e.code == HApplied && e.slot == kA && h.r1 == 0) h.r1 = e.rev;
        if (e.code == PCancelled && e.who == kB && e.aux == OCD::kCancelGate) h.gateCancelled = true;
        if (e.code == PRan && e.who == kB && !h.gateCancelled) {
            if (h.bLanded) return Invalid("the host's copy landed on B before the free: the gate was not met");
            return Fail("B's pen-down passed while the host's copy of A's picture had not applied there");
        }
        if (h.gateCancelled && h.r1 != 0 && h.b.Has(h.r1) && h.host.Has(h.r1)) {
            SendCmd(s, kA, CmdDown, 0);   // A is not held back for its own picture
            h.ph = 1;
        }
        return;
    case 1:
        if (e.code == PGranted && e.who == kA) {
            SendCmd(s, kA, CmdUp, 0);
            h.ph = 2;
        } else if (e.code == PCancelled && e.who == kA) {
            Fail("the author's pen-down was held back for its own picture (reason %u)", e.aux);
        }
        return;
    case 2:
        if (e.code == HApplied && e.slot == kA && e.rev != h.r1) h.r2 = e.rev;
        if (h.r2 != 0 && h.b.Has(h.r2) && h.host.Has(h.r2)) {
            SendCmd(s, kB, CmdStroke, 0, 2);
            h.ph = 3;
        }
        return;
    case 3:
        if (e.code == PCancelled && e.who == kB) return Fail("B's pen-down was cancelled although its copy of the board had applied");
        if (e.code == PCaptured && e.who == kB) { h.haveCapB = true; h.capB = e.crc; }
        if (e.code == HApplied && e.slot == kB) h.r3 = e.rev;
        if (h.r3 == 0 || !h.haveCapB || !h.host.Has(h.r3)) return;
        if (h.capB != h.host.Of(h.r3)) return Fail("B's capture (CRC %08x) and the host's board after it (%08x) differ: B's ink is not intact",
                                                   h.capB, h.host.Of(h.r3));
        if (!InkLeftMark(h.capB)) return Invalid("handoff: B's ink left no mark on the board (the pen material's first draw may have been lost)");
        if (!h.a.Has(h.r3)) return;
        {
            // A refused copy at B: the host announces a revision B has not got and sends it bytes that fail the walk.
            const uint32_t big = h.r3 + 5;
            const Key key = KeyOfBoard(0);
            OCD::HostAnnounce(kB, WBK::kKind, key, big);
            if (!OCD::SendRaw(kB, WBK::kKind, key, big, std::vector<uint8_t>(64, 0xEE), nullptr))
                return Invalid("the host's sender is not up to send the copy that fails");
            h.ph = 4;
        }
        return;
    case 4:
        if (e.code == PCopyEnded && e.who == kB) {
            SendCmd(s, kB, CmdDown, 0);
            h.ph = 5;
        }
        return;
    case 5:
        if (e.code == PGranted && e.who == kB && !h.bHeld)
            Invalid("handoff: the hold was not applied (B held no copy): set content_hold_copy_ms on the clients");
        else if (e.code == PGranted && e.who == kB)
            Pass("handoff: B's pen-down met the gate and waited for the host's copy, A's was not held, B's ink is intact (CRC %08x) "
                 "and a copy that failed opened the gate", h.capB);
        else if (e.code == PCancelled && e.who == kB)
            Fail("B's pen-down is still cancelled after the host's copy ended without applying (reason %u)", e.aux);
        return;
    }
}

// ---- cap ----

struct CapState {
    bool downSent = false, granted = false, capSeen = false, applied = false, freed = false, reclaim = false, stimulus = false;
    bool bound = false, lost = false;
    int grants = 0;
    uint64_t stimulusAt = 0;
};
CapState g_cp;

void CapJudge(coop::net::Session& s, const Ev& e) {
    CapState& c = g_cp;
    const bool ignore = ClientIgnoresEnd();
    if (e.code == CGranted && e.slot == kA && e.k == 0) {
        ++c.grants;
        if (c.grants == 1) {
            c.stimulusAt = Now() + static_cast<uint64_t>(coop::config::ResolveInt(::coop::config_registry::rows::wb_cap_sec)) * 2000u + 2000u;
        } else if (c.reclaim) {
            return Fail("the re-claim within the cooldown was granted");
        }
        return;
    }
    if (e.code == CCapFired && e.slot == kA) { c.capSeen = true; return; }
    if (e.code == HLanded && e.slot == kA) {
        if (!c.capSeen) return Fail("the holder's picture applied with no end request before it: the age cap did not ask for it");
        if (ignore) return Fail("a holder that ignores the end request sent its picture");
        c.applied = true;
        return;
    }
    if (ignore) {
        if (e.code == CBound && e.slot == kA) c.bound = true;
        else if (e.code == PForced && e.who == kA && e.aux == OCD::kForceLost) c.lost = true;
        else return;
        if (c.bound && c.lost) Pass("cap: the holder ignored the end request and the host ended its claim after the bound; its lane lost it");
        return;
    }
    if (e.code == CFreed && e.slot == kA && !c.freed) {
        if (!c.applied) return Fail("the row was freed with the holder's picture never applied");
        c.freed = true;
        c.reclaim = true;
        SendCmd(s, kA, CmdDown, 0);
        return;
    }
    if (e.code == CRefused && e.slot == kA && c.reclaim) {
        if (e.aux == coop::net::claim_refusal::kCooldown)
            Pass("cap: the age cap asked the holder, its picture applied and its row ended, and the re-claim inside the cooldown was refused");
        else
            Fail("the re-claim was refused for the reason %u, not the cooldown", e.aux);
    }
}

}  // namespace

void LegsBegin(coop::net::Session& s) {
    if (PaperLeg()) return PaperBegin(s);
    if (CurrentLeg() == Leg::Board || CurrentLeg() == Leg::Claim || CurrentLeg() == Leg::Cross || CurrentLeg() == Leg::Handoff) {
        // The board stands blank and settled: its read now is the CRC no inked picture may equal.
        std::vector<uint8_t> png;
        if (Readback(0, png)) g_blank = Blank{true, CrcOf(png.data(), png.size())};
    }
    switch (CurrentLeg()) {
    case Leg::Board:
        SendCmd(s, kA, CmdStroke, 0, 1);
        break;
    case Leg::Claim:
    case Leg::ClaimJoin:
        QueueStep(Op::Down, 0, 0);
        break;
    case Leg::Cross:
        SendCmd(s, kA, CmdDown, 0);
        SendCmd(s, kB, CmdDown, 0);
        break;
    case Leg::Handoff:
        SendCmd(s, kB, CmdArmFree, 0);
        SendCmd(s, kA, CmdStroke, 0, 1);
        break;
    case Leg::Cap:
        SendCmd(s, kA, CmdDown, 0);
        break;
    case Leg::Share:
        break;
    case Leg::Hostile:
        HostileBegin(s);
        break;
    default:
        break;
    }
}

void HostLegJudge(coop::net::Session& s, const Ev& e) {
    switch (CurrentLeg()) {
    case Leg::Board: BoardJudge(s, e); break;
    case Leg::Claim: ClaimJudge(s, e); break;
    case Leg::Cross: CrossJudge(s, e); break;
    case Leg::ClaimJoin: JoinJudge(s, e); break;
    case Leg::Handoff: HandoffJudge(s, e); break;
    case Leg::Cap: CapJudge(s, e); break;
    case Leg::Share: ShareEvent(e); break;
    case Leg::PaperDraw: case Leg::PaperHost: case Leg::PaperJoin: case Leg::PaperJoinOpen: case Leg::PaperForced: case Leg::PaperStale: case Leg::PaperNew: PaperJudge(s, e); break;
    default: break;
    }
}

// The cap leg's one stimulus: a holder whose cap never asked it to end is asked to put the pen up and ink, once twice the cap's
// seconds have passed since the grant. It decides nothing: the verdict is the host's apply of that picture with no request before it.
void LegsTick(coop::net::Session& s) {
    if (CurrentLeg() == Leg::Share) return ShareTick(s);
    if (CurrentLeg() == Leg::Hostile) return HostileTick(s);
    if (PaperLeg()) return PaperTick(s);
    if (CurrentLeg() != Leg::Cap) return;
    CapState& c = g_cp;
    if (c.grants == 0 || c.capSeen || c.stimulus || Now() < c.stimulusAt) return;
    c.stimulus = true;
    SendCmd(s, kA, CmdUp, 0, 1);
}

void LegsReset() {
    g_bd = BoardState{};
    g_cl = ClaimState{};
    g_cr = CrossState{};
    g_jn = JoinState{};
    g_hd = HandoffState{};
    g_cp = CapState{};
    g_blank = Blank{};
    ShareReset();
    PaperReset();
}

}  // namespace coop::dev::content_proof::detail
