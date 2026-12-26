// coop/dev/printer_model_drill_client_late.cpp -- the guest's steps of the late arm: it joined a host with no model, so no
// window opened. The first model printed after that gets a hint row, no window, and stays a box; the next two, printed together,
// get one row that tells both. In the window the guest then opens itself it says yes, and all three show. The fourth gets a row
// and is answered No; the fifth gets none. Then the first object goes from hand to hand (printer_model_drill_hands). See
// coop/dev/printer_model_drill.h.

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

OF::Counts g_was;         // the windows and rows as the step began
uint32_t g_eid = 0;     // the first object's
int g_settled = 0;       // ticks since the host named all five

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
    g_was = n;
    CGo(C::First);
}

// The object `tag` stands here as a box, with its file waiting for a yes. FAIL when it showed without one.
bool BoxFor(char tag) {
    Object obj;
    Shape shape;
    if (!Here(tag, obj, shape)) return false;
    if (shape.s.loaded) {
        Fail("model %c showed before a yes covered it", tag);
        return false;
    }
    return IsBox(shape);
}

// `models` more models stand here as boxes and one hint row has told of them all, with no window. False while that may still
// come; FAIL for a window, for a row that tells another number, and when the models wait untold.
bool RowFor(const char* tags, uint32_t models) {
    for (const char* t = tags; *t; ++t)
        if (!BoxFor(*t)) {
            if (!Ended()) Late("a model printed later never stood here as a box");
            return false;
        }
    const OF::Counts n = OF::ReadCounts();
    if (OP::IsOpen() || n.armed != g_was.armed) {
        Fail("a window opened by itself for a model printed in play");
        return false;
    }
    if (n.lines == g_was.lines) {
        // Nothing gathers and the files wait: no row is coming.
        if (n.gathered == 0 && OF::Button().pending >= models && Ticks() > kSettleTicks)
            Fail("model(s) %s wait for a yes and no row told of them (%u row(s) before)", tags, n.lines);
        else Late("the row for a model printed later never came");
        return false;
    }
    if (n.lines != g_was.lines + 1 || (models > 1 && n.modelsTold != g_was.modelsTold + models)) {
        Fail("model(s) %s: %u row(s) told %u model(s), and one row should tell %u", tags, n.lines - g_was.lines,
             n.modelsTold - g_was.modelsTold, models);
        return false;
    }
    Fact("model(s) %s: one hint row, no window, a box each", tags);
    return true;
}

// The Players page's button, and the step that answers its window.
void Open(C next) {
    if (!OF::Reopen()) {
        Fail("the Players page's button opens no window");
        return;
    }
    CGo(next);
}

void First() {
    if (!RowFor("a", 1)) return;
    g_was = OF::ReadCounts();
    Say("late-1");
    CGo(C::Pair);
}

void Pair() {
    if (RowFor("bc", 2)) Open(C::PairYes);
}

void PairYes() {
    OP::Snapshot snap;
    if (!ListsUp(snap, false)) {
        Late("the window the guest opened never stood");
        return;
    }
    if (snap.entry[kModels].listing.count != 3) {
        Fail("the window lists %u model(s) of the three on offer", snap.entry[kModels].listing.count);
        return;
    }
    Download(snap, false, true);
    CGo(C::Shown);
}

void Shown() {
    for (const char tag : {'a', 'b', 'c'}) {
        Object obj;
        Shape shape;
        std::string diff;
        const bool here = Here(tag, obj, shape) && shape.s.loaded;
        if (here && DiffShape(tag, shape, &diff) && !diff.empty()) {
            Same(tag, shape);   // its FAIL, whatever the others do
            return;
        }
        if (!here) {   // all three first: Same says its line each time
            if (!Ended()) Late("a model never showed after the yes");
            return;
        }
    }
    for (const char tag : {'a', 'b', 'c'}) {
        Object obj;
        Shape shape;
        if (!Here(tag, obj, shape) || !Same(tag, shape)) {
            if (!Ended()) Late("a model never showed as the host's after the yes");
            return;
        }
        if (tag == 'a') g_eid = obj.eid;
    }
    Fact("a yes in the window the guest opened: all three show");
    g_was = OF::ReadCounts();
    Say("late-2");
    CGo(C::Later);
}

void Later() {
    if (RowFor("d", 1)) Open(C::LaterNo);
}

void LaterNo() {
    OP::Snapshot snap;
    if (!ListsUp(snap, false)) {
        Late("the window the guest opened never stood");
        return;
    }
    Download(snap, false, false);
    g_was = OF::ReadCounts();
    Say("late-3");
    CGo(C::Denied);
}

// The fifth stands here after the No: no window, no row said or on its way, and nothing new is downloaded.
void Denied() {
    const OF::Counts n = OF::ReadCounts();
    if (OP::IsOpen() || n.armed != g_was.armed || n.lines != g_was.lines || n.gathered != 0) {
        Fail("a window or a row came after the models were answered No");
        return;
    }
    if (!BoxFor('e')) {
        if (!Ended()) Late("the fifth object never stood as a box");
        return;
    }
    if (n.modelsNamed < 5) {   // the host names a model some time after its object stands
        Late("the fifth model was never named here");
        return;
    }
    if (++g_settled < kSettleTicks) return;
    if (Landed(CP::Kind::Models) != 3) {
        Fail("%u model file(s) were downloaded, and three were agreed to", Landed(CP::Kind::Models));
        return;
    }
    Fact("No: the fifth is a box, no window, no row, three files downloaded in all");
    Say("late-ok");
    CGo(C::Hands);
}

}  // namespace

bool LateStep(C c) {
    switch (c) {
    case C::Quiet: Quiet(); return true;
    case C::First: First(); return true;
    case C::Pair: Pair(); return true;
    case C::PairYes: PairYes(); return true;
    case C::Shown: Shown(); return true;
    case C::Later: Later(); return true;
    case C::LaterNo: LaterNo(); return true;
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
    g_was = {};
    g_eid = 0;
    g_settled = 0;
}

}  // namespace coop::dev::printer_model_drill::detail::guest
