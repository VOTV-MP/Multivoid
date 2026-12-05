// coop/dev/content_proof_hostile.cpp -- the hostile_wb arms of the content drill (see coop/dev/content_proof.h): what the client
// sends the host, and what the host's lane must do about it. Each arm is its own life (its own run); the client holds a claim in
// the arms where the picture must get past the writer rule to reach the walk or the decoder, so a red that lets it through is
// seen by the host's apply of it.

#include "content_proof_detail.h"

#include "coop/interactables/device_occupancy.h"
#include "coop/net/bulk/bulk_wire.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/whiteboard.h"

#include <functional>
#include <vector>

namespace coop::dev::content_proof::detail {
namespace {

namespace OCD = coop::object_content::dev;
namespace WBK = coop::object_content::whiteboard;
namespace DO = coop::device_occupancy;

constexpr int kClient = 1;

struct State {
    int st = 0;
    int strikes = 0, decodeRefused = 0;
    bool refused = false, freed = false;
    bool moved = false, claimRefused = false;   // reach: the client stands at the bed; its claim was refused by the validator
};
State g_h;

// The strike code each structure arm must earn.
uint32_t StrikeFor(Arm arm) {
    switch (arm) {
    case Arm::Ihdr: return OCD::kStrikeDimensions;
    case Arm::Interlace: return OCD::kStrikeAllowList;
    case Arm::Trailing: return OCD::kStrikeGrammar;
    case Arm::Ancillary: return OCD::kStrikeAllowList;
    default: return 0;
    }
}

const char* NameOf(Arm arm) {
    switch (arm) {
    case Arm::NonHolder: return "nonholder";
    case Arm::Ihdr: return "ihdr";
    case Arm::Interlace: return "interlace";
    case Arm::Trailing: return "trailing";
    case Arm::Ancillary: return "ancillary";
    case Arm::Grammar: return "grammar";
    case Arm::SecondBoard: return "secondboard";
    case Arm::Decode: return "decode";
    case Arm::Revoked: return "revoked";
    case Arm::Reach: return "reach";
    default: return "?";
    }
}

// ---- the client's forged sends ----

std::vector<std::vector<uint8_t>> g_queue;
size_t g_next = 0;
int g_board = 0;
bool g_inFlight = false, g_ended = false;
uint32_t g_endedOk = 0, g_endedReason = 0;

}  // namespace

void HostileBegin(coop::net::Session& s) {
    Fact("hostile arm '%s'", NameOf(CurrentArm()));
    if (CurrentArm() == Arm::NonHolder) SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(Arm::NonHolder));
    else if (CurrentArm() == Arm::Reach) SendCmd(s, kClient, CmdFar, 0);
    else SendCmd(s, kClient, CmdDown, 0);
}

// The reach arm: the client is far (it says so) and the lane's own view has it far (the claim validator and the picture's admit
// judge by that view, refreshed every 250 ms and announced by nothing, so it is read each tick); only then is the claim tried,
// and a claim judged against a stale near view is never what the leg measures.
void HostileTick(coop::net::Session& s) {
    State& h = g_h;
    if (CurrentArm() != Arm::Reach || !h.moved || h.st != 0) return;
    if (WBK::drill::InView(kClient, KeyOfBoard(0))) return;
    h.st = 1;
    Fact("reach: the lane's view has the client more than 8 m from the board; its claim is tried");
    SendCmd(s, kClient, CmdDown, 0);
}

void HostileJudge(coop::net::Session& s, const Ev& e) {
    State& h = g_h;
    const Arm arm = CurrentArm();
    if (e.code == HLanded && e.slot == kClient) {
        if (arm == Arm::Revoked && !h.freed) return;   // the picture the holder owed when the host asked it to end
        return Fail("%s: a picture of the client's was applied (revision %u) that the host must have refused or never read", NameOf(arm), e.rev);
    }
    const bool granted = e.code == CGranted && e.slot == kClient && e.k == 0;
    switch (arm) {
    case Arm::NonHolder:
        if (e.code == HRefused && e.slot == kClient && e.aux == OCD::kRefuseNotWriter) h.refused = true;
        else if (e.code == HStream && e.slot == kClient && h.refused)
            Pass("nonholder: a valid picture from a peer holding no claim was refused as not the writer and the host's board was sent back");
        return;
    case Arm::Ihdr:
    case Arm::Interlace:
    case Arm::Trailing:
    case Arm::Ancillary:
        if (granted) SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(arm));
        else if (e.code == HStruck && e.slot == kClient) {
            if (e.aux == StrikeFor(arm)) Pass("%s: the structure walk struck the picture (code %u) and nothing was applied", NameOf(arm), e.aux);
            else Fail("%s: the strike was code %u, not %u", NameOf(arm), e.aux, StrikeFor(arm));
        }
        return;
    case Arm::Grammar:
        if (granted) SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(arm));
        else if (e.code == HStruck && e.slot == kClient) {
            if (e.aux != OCD::kStrikeGrammar) return Fail("grammar: strike %u was code %u, not the grammar's", e.rev, e.aux);
            h.strikes = static_cast<int>(e.rev);
        } else if (e.code == HKicked && e.slot == kClient) {
            Pass("grammar: the third strike ended the client (MV-H39) before its next picture");
        }
        return;
    case Arm::Decode:
        if (granted) SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(arm));
        else if (e.code == HRefused && e.slot == kClient && e.aux == OCD::kRefuseDecode) ++h.decodeRefused;
        else if (e.code == HStruck && e.slot == kClient) {
            if (e.aux != OCD::kStrikeDecodeFailures) return Fail("decode: a strike of code %u came for a picture that passed the walk", e.aux);
            if (h.decodeRefused != 5) return Fail("decode: the strike came at the %dth failure, not the 5th", h.decodeRefused);
            Pass("decode: four pictures that passed the walk and failed to decode were free and the fifth was a strike");
        }
        return;
    case Arm::SecondBoard:
        if (granted && h.st == 0) {
            h.st = 1;
            SendCmd(s, kClient, CmdDown, 1);
        } else if (e.code == CGranted && e.slot == kClient && e.k == 1) {
            Fail("secondboard: the claim of a second board was granted to a peer that holds one");
        } else if (e.code == CRefused && e.slot == kClient && e.k == 1) {
            if (e.aux == coop::net::claim_refusal::kClassCap)
                Pass("secondboard: the claim of a second board was refused by the class's cap on rows a peer holds");
            else
                Fail("secondboard: the second claim was refused for the reason %u, not the class cap", e.aux);
        }
        return;
    case Arm::Reach:
        if (e.code == PMoved && e.who == kClient) {
            h.moved = true;
        } else if (granted) {
            Fail("reach: the claim of a board more than 8 m from its player was granted");
        } else if (e.code == CRefused && e.slot == kClient && e.k == 0) {
            if (e.aux != coop::net::claim_refusal::kUnknownClass)
                return Fail("reach: the far claim was refused for the reason %u, not the class validator's (unknown class)", e.aux);
            h.claimRefused = true;
            SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(arm));
        } else if (e.code == HRefused && e.slot == kClient) {
            // A refusal at the apply (the writer rule, the object) is a picture the admit let through.
            Fail("reach: the far client's picture passed the admit and was refused at the apply (code %u)", e.aux);
        } else if (e.code == HStruck && e.slot == kClient) {
            Fail("reach: the far client's picture earned a strike (code %u): a refusal by reach is no strike", e.aux);
        } else if (e.code == PForgeEnd && e.who == kClient) {
            if (!h.claimRefused) return Fail("reach: the picture was sent before the claim was refused");
            if (e.rev == 1) return Fail("reach: the host applied the far client's picture");
            if (e.aux != static_cast<uint32_t>(coop::net::bulk::Reason::SinkRefused))
                return Fail("reach: the far picture ended for the bulk reason %u, not the sink's refusal", e.aux);
            Pass("reach: a client more than 8 m from the board had its claim refused by the class validator (unknown class) and its "
                 "picture refused at the admit, and nothing was applied");
        }
        return;
    case Arm::Revoked:
        if (granted && h.st == 0) {
            h.st = 1;
            wchar_t claimKey[24];
            if (!WBK::drill::ClaimKeyOf(KeyOfBoard(0), claimKey, 24)) return Invalid("the board's claim key did not form");
            DO::RequestEnd(claimKey);
        } else if (e.code == CFreed && e.slot == kClient && e.k == 0 && h.st == 1) {
            h.st = 2;
            h.freed = true;
            SendCmd(s, kClient, CmdForge, 0, static_cast<uint32_t>(arm));
        } else if (e.code == HRefused && e.slot == kClient && h.st == 2 && e.aux == OCD::kRefuseNotWriter) {
            Pass("revoked: a picture from a holder whose claim the host had ended was refused as not the writer");
        }
        return;
    default:
        return;
    }
}

void HostileReset() { g_h = State{}; }

// ---- the client ----

void ClientForge(coop::net::Session&, int k, Arm arm) {
    std::vector<uint8_t> base;
    if (!Readback(k, base)) return Invalid("board %d did not read back for the forged picture", k);
    g_queue.clear();
    g_next = 0;
    g_board = k;
    g_inFlight = g_ended = false;
    g_endedOk = g_endedReason = 0;
    if (arm == Arm::Grammar) {
        // Three that are not a PNG, then a valid one: the host's third strike must end this client before that one applies.
        for (int i = 0; i < 3; ++i) g_queue.push_back(Forged(arm, base));
        g_queue.push_back(base);
    } else if (arm == Arm::Decode) {
        for (int i = 0; i < 5; ++i) g_queue.push_back(Forged(arm, base));
    } else {
        g_queue.push_back(Forged(arm, base));
    }
    Fact("forging %zu picture(s) for arm %u on board %d", g_queue.size(), static_cast<unsigned>(arm), k);
}

// One send at a time, the next on the previous one's end: a stream of the same object queued behind another is coalesced into it.
void ForgeTick(coop::net::Session& s) {
    if (g_inFlight && g_ended) {
        g_inFlight = false;
        Ev done;
        done.code = PForgeEnd;
        done.aux = g_endedReason;
        done.rev = g_endedOk;
        Report(s, done);
    }
    if (g_inFlight || g_next >= g_queue.size()) return;
    g_ended = false;
    g_inFlight = true;
    const size_t at = g_next++;
    if (!OCD::SendRaw(0, WBK::kKind, KeyOfBoard(g_board), 0, g_queue[at], [](bool ok, uint8_t reason) {
            g_endedOk = ok ? 1u : 0u;
            g_endedReason = reason;
            g_ended = true;
        }))
        Invalid("the sender is not up for the forged picture");
}

}  // namespace coop::dev::content_proof::detail
