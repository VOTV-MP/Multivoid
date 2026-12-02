// coop/dev/printer_drill_client.cpp -- the client's steps of the printer drill: it compares its mirror's samples with the host's
// at the same sample number, walks to the printer and presses on the client-print arms, and reads its product's collision on
// the stand-in arms. See coop/dev/printer_drill.h. The log, chat and verdict are printer_drill.cpp.

#include "printer_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/printer_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::printer_drill::detail {

namespace PS = coop::printer_sync::dev;
namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

namespace {

enum class CS { WaitReady, WaitGo, Walk, WaitPress, WaitReply, Follow, WaitProduct, WaitJoin };
CS g_c = CS::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_printerEid = 0;
uint64_t g_asksBefore = 0, g_repliesBefore = 0;
size_t g_samplesJudged = 0;     // the host's sample lines read so far
int g_productsBefore = 0;
unsigned g_endProduct = 0;

void CGo(CS s) {
    g_c = s;
    Go();
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

const char* ReasonName(uint8_t r) {
    switch (r) {
    case N::kPrintReplyPrinting:       return "printing";
    case N::kPrintReplyNodeRefused:    return "node-refused";
    case N::kPrintReplyHostLacksModel: return "host-lacks-model";
    case N::kPrintReplyBusy:           return "busy";
    case N::kPrintReplyOutOfReach:     return "out-of-reach";
    case N::kPrintReplyPrinterActive:  return "printer-active";
    case N::kPrintReplyNoModel:        return "no-model";
    case N::kPrintReplyNoPrinter:      return "no-printer";
    }
    return "unknown";
}

// This copy's sample against the host's line: the sample it took at that number (or within two of it when that one was lost)
// must read the host's within kTolCm, and (a real model's mirror) the reveal drawn into the printer's section material must read the
// last sample's. 1 it does, 0 not yet (a bound may have said INVALID), -1 FAIL or INVALID said. `needMirror`: the mirror must
// stand now and be of the kind this arm builds (the first sample); without it a mirror of the job that stands is still judged
// for its reveal, and none standing is no verdict. `final`: the job's last sample, which the
// stream may not have carried, so a sample within three of it stands for it.
int JudgeSample(const char* what, unsigned job, unsigned seq, float hostS, bool needMirror, bool final) {
    PS::MirrorView mv;
    const bool has = PS::Mirror(mv);
    if (needMirror) {
        if (!has) {
            Fail("%s: the client holds no mirror of the host's job %u at the host's sample %u (no PrinterJob built one)", what, job, seq);
            return -1;
        }
        if (mv.job != job) {
            Fail("%s: the client's mirror is of job %u, the host's is %u", what, static_cast<unsigned>(mv.job), job);
            return -1;
        }
        if (mv.real == StandIn(ArmOf())) {
            Fail("%s: the client's mirror is %s, this arm wants %s", what, mv.real ? "built from its own file" : "a box",
                 mv.real ? "a box" : "its own file");
            return -1;
        }
    }
    const uint16_t j = static_cast<uint16_t>(job), q = static_cast<uint16_t>(seq);
    uint16_t nj = 0, nq = 0, got = 0;
    float s = 0.f;
    const bool newest = PS::NewestSample(nj, nq);
    bool found = false;
    if (final) {
        found = PS::SampleNear(j, q, 3, got, s);
        if (!found) {
            Invalid("no sample within three of the host's last one was taken");
            return -1;
        }
    } else {
        if (!newest || nj != j || static_cast<int16_t>(nq - q) < 0) {
            Late("no sample as new as the host's reached the client");
            return 0;
        }
        found = PS::SampleNear(j, q, 0, got, s);
        if (!found && static_cast<int16_t>(nq - q) < 2) {
            Late("the sample at the host's number never reached the client");
            return 0;
        }
        if (!found && !PS::SampleNear(j, q, 2, got, s)) {
            Invalid("no sample within two of the host's number was taken");
            return -1;
        }
    }
    const float diff = std::fabs(s - hostS);
    if (diff > kTolCm) {
        Fail("%s: the client's sample %u reads %.2f against the host's %.2f at sample %u (%.2f apart, more than %.0f)", what,
             static_cast<unsigned>(got), s, hostS, seq, diff, kTolCm);
        return -1;
    }
    if ((needMirror || (has && mv.job == job)) && !StandIn(ArmOf())) {
        if (!mv.drawnRead) {
            Fail("%s: no section material of the client's mirror holds the reveal", what);
            return -1;
        }
        if (std::fabs(mv.drawn - mv.s) > kTolCm) {
            Fail("%s: the reveal drawn is %.2f, the last sample's %.2f", what, mv.drawn, mv.s);
            return -1;
        }
        Fact("%s: sample %u reads %.2f (host %.2f at %u), drawn %.2f", what, static_cast<unsigned>(got), s, hostS, seq, mv.drawn);
        return 1;
    }
    Fact("%s: sample %u reads %.2f (host %.2f at %u)", what, static_cast<unsigned>(got), s, hostS, seq);
    return 1;
}

// A line `sample <job> <seq> <s>`.
bool ParseSample(const std::string& rest, unsigned& job, unsigned& seq, float& s) {
    double v[3];
    if (!Numbers(rest, v, 3)) return false;
    job = static_cast<unsigned>(v[0]);
    seq = static_cast<unsigned>(v[1]);
    s = static_cast<float>(v[2]);
    return true;
}

enum class Trace { Unreadable, Met, PassedThrough, MetOther };

// Whether a vertical line down into the product's colliding bounds meets the product's own mesh: the stand-in's collision,
// which a player's walk into it would meet. The printer it was born in and every other printed object are ignored (the list
// has no cap), and the player is (the trace ignores its own context); a line that still meets anything else proves nothing
// about the product and is MetOther, never a verdict of no collision. `printer` may be null.
Trace TraceProduct(void* product, void* printer, char* why, size_t whySize) {
    constexpr float kAboveCm = 10.f, kEndAbovePivotCm = 2.f;
    void* const me = coop::players::Registry::Get().Local();
    const int32_t meshOff = R::FindPropertyOffset(R::ClassOf(product), L"ProceduralMesh");
    void* const mesh = meshOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(product) + meshOff) : nullptr;
    ue_wrap::FVector origin{}, extent{};
    if (!me || !mesh || !E::GetActorBounds(product, true, origin, extent)) return Trace::Unreadable;
    struct Ignored {
        std::vector<void*> actors;
        void* product = nullptr;
    } ignored;
    ignored.product = product;
    if (printer) ignored.actors.push_back(printer);
    if (void* const cls = OI::ClassByName(L"printedObject_C"))
        OI::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
            Ignored* const x = static_cast<Ignored*>(c);
            if (obj && obj != x->product && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                x->actors.push_back(obj);
        }, &ignored);
    const uint8_t types[3] = {0, 1, 3};   // WorldStatic, WorldDynamic, PhysicsBody
    // The line runs from above the bounds' top down into the box: to its middle height when there is a box (its half height
    // is at least 1 cm), else, with no colliding part to bound (the red arm builds none and the bounds are the pivot), to a
    // point just above the pivot, so a surface the pivot rests on is not the line's end.
    const float endAboveCm = extent.Z >= 1.f ? extent.Z * 0.5f : kEndAbovePivotCm;
    const ue_wrap::FVector start{origin.X, origin.Y, origin.Z + extent.Z + kAboveCm};
    const ue_wrap::FVector end{origin.X, origin.Y, origin.Z + endAboveCm};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(me, start, end, types, 3, ignored.actors.data(),
                                           static_cast<int>(ignored.actors.size()), &hit))
        return Trace::Unreadable;
    const Trace out = !hit.blocked ? Trace::PassedThrough : (hit.component == mesh ? Trace::Met : Trace::MetOther);
    std::snprintf(why, whySize, "the trace from %.0f cm above the product's colliding bounds (half height %.0f cm) %s", kAboveCm,
                  extent.Z,
                  out == Trace::PassedThrough ? "passed through where it stands"
                                              : (out == Trace::Met ? "met its mesh" : "met something else first"));
    return out;
}

// The follow step: each sample line the host said, then its end.
void ClientFollow() {
    std::vector<std::string> lines;
    Rests("sample ", &lines);
    if (g_samplesJudged < lines.size()) {
        unsigned job = 0, seq = 0;
        float s = 0.f;
        if (!ParseSample(lines[g_samplesJudged], job, seq, s)) return Invalid("the host's sample line could not be read");
        if (g_samplesJudged == 0) {
            g_productsBefore = CountLive(L"printedObject_C");
            PS::MirrorView first;
            if (PS::Mirror(first)) g_printerEid = first.printerEid;  // the stand-in arms learn their printer here
        }
        // The first sample needs the mirror (no PrinterJob building one is the red's verdict). A later sample never does: the
        // client's mirror ends at the job's end message, which can come a tick before the host's end line is read here, so a
        // later sample's reveal is judged against the mirror only while one of this job stands, and by the ring of samples taken.
        const int j = JudgeSample(g_samplesJudged == 0 ? "the first sample" : "a later sample", job, seq, s,
                                  g_samplesJudged == 0, false);
        if (j <= 0) return;
        ++g_samplesJudged;
        Go();
        return;
    }
    std::string rest;
    if (g_samplesJudged > 0 && Rest("end ", &rest)) {
        double v[5];
        if (!Numbers(rest, v, 5)) return Invalid("the host's end line could not be read");
        g_endProduct = static_cast<unsigned>(v[4]);
        const int j = JudgeSample("the job's last sample", static_cast<unsigned>(v[0]), static_cast<unsigned>(v[1]),
                                  static_cast<float>(v[2]), false, true);
        if (j <= 0) return;
        CGo(CS::WaitProduct);
        return;
    }
    Late("the host's job never ended", kPrintBoundMs);
}

void ClientWaitProduct() {
    PS::MirrorView mv;
    void* const product = g_endProduct ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_endProduct)) : nullptr;
    if (!product || PS::Mirror(mv)) {
        Late(product ? "the client's mirror of the job never ended after its object was here" : "the host's printed object never reached the client");
        return;
    }
    const int products = CountLive(L"printedObject_C") - g_productsBefore;
    if (StandIn(ArmOf())) {
        char why[200] = {};
        void* const printer = g_printerEid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_printerEid)) : nullptr;
        const Trace trace = TraceProduct(product, printer, why, sizeof(why));
        if (trace == Trace::Unreadable) return Invalid("the product's bounds or the trace could not be read");
        if (trace == Trace::MetOther) return Invalid(why);
        if (trace == Trace::PassedThrough) return Fail("the stand-in has no collision: %s", why);
        Fact("%s", why);
    }
    Say("done " + std::to_string(products));
    Fact("the job's object is here (%d new printed object(s)), the mirror ended", products);
    Finish();
}

void ClientStartWalk() {
    std::string rest;
    if (!Rest("go ", &rest)) {
        Late("the host never named the printer");
        return;
    }
    g_printerEid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
    void* const printer = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_printerEid));
    ue_wrap::FVector at{};
    if (!printer || !E::TryGetActorLocation(printer, at)) {
        Late("the host's printer never reached the client");
        return;
    }
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
    if (!g_walk) return Invalid("the walk to the printer did not start");
    Fact("walking to the printer eid=%u by the director", g_printerEid);
    CGo(CS::Walk);
}

void ClientPress() {
    void* const printer = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_printerEid));
    if (!printer) return Invalid("the printer left the client's world");
    const PS::ReplyView before = PS::Replies();
    g_asksBefore = before.asks;
    g_repliesBefore = before.replies;
    if (!Press(printer, kModel)) return Invalid("the client's select and print did not run");
    if (PS::Replies().asks == g_asksBefore)
        return Invalid("the client's press was not cancelled into an ask: the lane's gate is not live on this copy");
    Fact("pressed: selectMesh and print cancelled, an ask sent");
    CGo(CS::WaitReply);
}

void ClientWaitReply() {
    const PS::ReplyView r = PS::Replies();
    if (r.replies <= g_repliesBefore) {
        Late("the host never answered the client's ask");
        return;
    }
    if (r.reason != N::kPrintReplyPrinting) {
        if (ArmOf() != Arm::ClientPrintRevoked) {
            Fail("the host answered the client's ask '%s' (hint shown %d): no job runs for it", ReasonName(r.reason), r.hintShown ? 1 : 0);
        } else if (r.reason == N::kPrintReplyNodeRefused && r.hintShown) {
            // The red's one expected ending: the node refused and the player was told.
            Fail("the host refused the client's ask by the node and its hint was shown: no job runs for it");
        } else {
            // Another reason refused the ask: the node was never the cause, so the red proves nothing.
            char why[160];
            std::snprintf(why, sizeof(why), "the revoked arm wanted 'node-refused' with its hint, and the host answered '%s' (hint shown %d)",
                          ReasonName(r.reason), r.hintShown ? 1 : 0);
            Invalid(why);
        }
        return;
    }
    Fact("the host answered: printing (hint shown %d)", r.hintShown ? 1 : 0);
    CGo(CS::Follow);
}

// The join arm: the first life says it saw the job and leaves; the rejoined life judges the sample the host says five on.
void ClientJoin() {
    std::vector<std::string> lines;
    Rests("sample ", &lines);
    if (lines.empty()) {
        if (Seen("running")) {
            // The first life: nothing is read; the rig ends this process on this line and starts the next.
            UE_LOGI("printer-drill: CLIENT leaving");
            Finish();
            return;
        }
        Late("the host never said its job was running");
        return;
    }
    unsigned job = 0, seq = 0;
    float s = 0.f;
    if (!ParseSample(lines.back(), job, seq, s)) return Invalid("the host's sample line could not be read");
    const int j = JudgeSample("the rejoined mirror", job, seq, s, true, false);
    if (j <= 0) return;
    Say("done 0");
    Finish();
}

}  // namespace

void ClientStep() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (g_c != CS::WaitReady && PeerFailed()) return;
    const Arm arm = ArmOf();
    switch (g_c) {
    case CS::WaitReady:
        if (!ClientMayStart()) {
            Late("the client's world never became ready", kJoinBoundMs);
            return;
        }
        if (!AllowCustomContent()) return Invalid("the Custom Content rule could not be set on");
        if (arm == Arm::StandIn || arm == Arm::StandInDiffers) {
            const std::string fake = coop::config::ResolveEnum(::coop::config_registry::rows::printer_model_fake);
            if (fake != (arm == Arm::StandIn ? "missing" : "differs"))
                return Invalid("the stand-in arm needs this peer's printer_model_fake set to its own value");
        }
        Fact("in the host's world");
        CGo(arm == Arm::JoinMid ? CS::WaitJoin : (ClientPrints(arm) ? CS::WaitGo : CS::Follow));
        return;
    case CS::WaitGo:
        ClientStartWalk();
        return;
    case CS::Walk: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) {
            Late("the walk to the printer never ended", kWalkBoundMs);
            return;
        }
        if (st == 2) return Invalid("the walk to the printer did not arrive");
        Say("near");
        CGo(CS::WaitPress);
        return;
    }
    case CS::WaitPress:
        if (!Seen("press")) {
            Late("the host never said the client's puppet was in reach");
            return;
        }
        ClientPress();
        return;
    case CS::WaitReply:
        ClientWaitReply();
        return;
    case CS::Follow:
        ClientFollow();
        return;
    case CS::WaitProduct:
        ClientWaitProduct();
        return;
    case CS::WaitJoin:
        ClientJoin();
        return;
    }
}

void ResetClient() {
    g_c = CS::WaitReady;
    g_walk.reset();
    g_printerEid = 0;
    g_asksBefore = g_repliesBefore = 0;
    g_samplesJudged = 0;
    g_productsBefore = 0;
    g_endProduct = 0;
}

}  // namespace coop::dev::printer_drill::detail
