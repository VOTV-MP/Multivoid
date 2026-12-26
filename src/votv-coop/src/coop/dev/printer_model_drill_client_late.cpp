// coop/dev/printer_model_drill_client_late.cpp -- the guest's steps of the late arm: it joined a host with no model, so no
// window opened; the window opens for the first model printed after that and shows it at a yes, opens again for the next and
// is left at Not now without coming back for that one, opens for the third and is answered No, and stays shut for the
// fourth. Then the first object goes from hand to hand (printer_model_drill_hands). See coop/dev/printer_model_drill.h.

#include "printer_model_drill_client.h"

#include "coop/content_policy/offer.h"
#include "coop/content_policy/server_memory.h"
#include "ui/native_dialog.h"

#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::printer_model_drill::detail::guest {

namespace CP = coop::content_policy;
namespace E  = ue_wrap::engine;
namespace ND = ui::native_dialog;
namespace OF = coop::content_policy::offer;
namespace OP = coop::content_policy::offer_prompt;
namespace SM = coop::content_policy::server_memory;

namespace {

uint32_t g_armed = 0;   // the windows opened as the step began
uint32_t g_eid = 0;     // the first object's

// No file was named as this guest joined: the chance passes with no window. It then says where it stands and faces.
void Quiet() {
    const OF::Counts n = OF::ReadCounts();
    if (!n.chanceSpent) {
        Late("the window's chance was never spent on a host with no model", kJoinBoundMs);
        return;
    }
    if (n.armed != 0 || OF::Button().pending != 0) {
        Invalid("the host named a file before the drill stood one");
        return;
    }
    void* const me = Me();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    char line[160];
    std::snprintf(line, sizeof(line), "at %.1f %.1f %.1f %.3f %.3f", at.X, at.Y, at.Z, f.X, f.Y);
    Say(line);
    CGo(C::First);
}

// The object `tag` stands here as a box with its file on offer, and a window lists the models for it. False while that may
// still come; FAIL when the file is on offer and no window opened.
bool WindowFor(char tag, OP::Snapshot& snap) {
    Object obj;
    Shape shape;
    if (!Here(tag, obj, shape) || OF::Button().pending < 1) {
        if (!Ended()) Late("a model printed later was never on offer here");
        return false;
    }
    if (shape.s.loaded) {
        Fail("model %c showed before a yes covered it", tag);
        return false;
    }
    if (!IsBox(shape)) return false;
    if (!ListsUp(snap, false)) {
        if (Ticks() > kFollowTicks)
            Fail("model %c is on offer and no window opened for it (%u window(s), %u hint row(s))", tag, OF::ReadCounts().armed,
                 OF::ReadCounts().lines);
        return false;
    }
    Fact("the window opened by itself for model %c: it lists %u file(s), window %u, %u hint row(s) said", tag,
         snap.entry[kModels].listing.count, OF::ReadCounts().armed, OF::ReadCounts().lines);
    return true;
}

void First() {
    OP::Snapshot snap;
    if (!WindowFor('a', snap)) return;
    Download(snap, false, true);
    CGo(C::Shown);
}

void Shown() {
    Object obj;
    Shape shape;
    if (!Here('a', obj, shape) || !Same('a', shape)) {
        if (!Ended()) Late("the first model never showed after the yes");
        return;
    }
    g_eid = obj.eid;
    Say("late-1");
    CGo(C::Second);
}

void Second() {
    OP::Snapshot snap;
    if (!WindowFor('b', snap)) return;
    // Not now, the tick left as it opened: the yes to the first stands, the second waits.
    CP::answer_rule::Click click;
    click.button = CP::answer_rule::Button::NotNow;
    click.kind[kModels] = {SM::Answer::No, false};
    click.remember = OP::RememberStarts(snap);
    OP::PostAnswer(snap, click);
    ND::Close();
    g_armed = OF::ReadCounts().armed;
    CGo(C::NotNow);
}

void NotNow() {
    Object obj;
    Shape shape;
    if (OP::IsOpen() || OF::ReadCounts().armed != g_armed) {
        Fail("the window came back for a model left at Not now");
        return;
    }
    if (Ticks() < 3 * kSettleTicks || !Here('b', obj, shape)) return;
    if (shape.s.loaded) {
        Fail("a model left at Not now was shown");
        return;
    }
    Fact("Not now: the second stays a box and the window stays shut, %u hint row(s) said", OF::ReadCounts().lines);
    Say("late-2");
    CGo(C::Third);
}

void Third() {
    OP::Snapshot snap;
    if (!WindowFor('c', snap)) return;
    Download(snap, false, false);
    g_armed = OF::ReadCounts().armed;
    Say("late-3");
    CGo(C::Denied);
}

// The fourth stands here after the No: no window, and nothing new is downloaded.
void Denied() {
    Object obj;
    Shape shape;
    if (OP::IsOpen() || OF::ReadCounts().armed != g_armed) {
        Fail("a window opened after the models were answered No");
        return;
    }
    if (!Here('d', obj, shape) || !IsBox(shape)) {
        if (!Ended()) Late("the fourth object never stood as a box");
        return;
    }
    if (Ticks() < 3 * kSettleTicks) return;
    if (Landed(CP::Kind::Models) != 1) {
        Fail("%u model file(s) were downloaded, and one was agreed to", Landed(CP::Kind::Models));
        return;
    }
    Fact("No: the fourth is a box, no window, one file downloaded in all");
    Say("late-ok");
    CGo(C::Hands);
}

}  // namespace

bool LateStep(C c) {
    switch (c) {
    case C::Quiet: Quiet(); return true;
    case C::First: First(); return true;
    case C::Shown: Shown(); return true;
    case C::Second: Second(); return true;
    case C::NotNow: NotNow(); return true;
    case C::Third: Third(); return true;
    case C::Denied: Denied(); return true;
    case C::Hands:
        if (!HandsStep(g_eid)) return true;
        Say("done late");
        Finish();
        return true;
    default: return false;
    }
}

void LateReset() {
    g_armed = 0;
    g_eid = 0;
}

}  // namespace coop::dev::printer_model_drill::detail::guest
