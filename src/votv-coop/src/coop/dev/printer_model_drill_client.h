// coop/dev/printer_model_drill_client.h (the src tree, private) -- what the guest's half of the printer model drill shares:
// printer_model_drill_client (its steps' state, the offer window and what it reads of the host's objects),
// printer_model_drill_client_print (the print arm: the job and its mirror, the held and the flying box, the rejoin) and
// printer_model_drill_client_arms (join, off, bad) and printer_model_drill_client_late (late). Nothing outside coop/dev includes it.

#pragma once

#include "printer_model_drill_detail.h"

#include "coop/content_policy/offer_prompt.h"
#include "coop/content_policy/policy.h"

#include <cstdint>

namespace coop::dev::printer_model_drill::detail::guest {

enum class C {
    Start,
    Job, Box, Answer, Listed, Mirror, Product,              // print
    HeldFind, Walk, Grab, HeldListed, Swap, Keep,           // print: a box held and one flying
    Kept,                                                   // print: after the rejoin
    Window, Applied, JoinMirror, Models, Reopened, Nothing, // join
    OffA, OffBox, OffBack, OffB,                            // off
    Six, Refused,                                           // bad
    Quiet, First, Pair, PairYes, Shown, Later, LaterNo, Denied, Hands   // late
};

constexpr size_t kPictures = static_cast<size_t>(coop::content_policy::Kind::Pictures);
constexpr size_t kModels = static_cast<size_t>(coop::content_policy::Kind::Models);

// The next step; its tick count and its bound start again.
void CGo(C c);
// Ticks counted by the current step since its cause; each call counts one.
int Ticks();
void* Me();
// The host's object `tag`: its line, its element here and its shape. False until all three are in; a guest that holds the
// model under its name has no business with this drill (INVALID).
bool Here(char tag, Object& obj, Shape& shape);
// The copy of `tag` holds what the host holds: false while it does not yet, FAIL said when it differs.
bool Same(char tag, const Shape& shape);
bool IsBox(const Shape& s);
// The dialog up now lists the models, and the pictures too when `pictures`.
bool ListsUp(coop::content_policy::offer_prompt::Snapshot& snap, bool pictures);
// Download, as the dialog's click posts it: a tick per kind, "moved" where it ends elsewhere than it started.
void Download(const coop::content_policy::offer_prompt::Snapshot& snap, bool pictures, bool models);
bool StartsTicked(const coop::content_policy::offer_prompt::Snapshot& snap, size_t kind);
uint32_t Landed(coop::content_policy::Kind kind);

// The running job's mirror on this guest's printer. JobSaid takes the host's two lines of the job, MirrorShows judges the
// mesh against them once the model has landed. Each is false while it may still come, and with a verdict said.
bool JobSaid();
bool MirrorShows();
// Printed objects here that hold a section but no loaded model: a box.
int Boxes();

// Each runs its own steps; false for a step that is not its.
bool PrintStep(C c);
void PrintCleanup();
void PrintReset();
bool ArmsStep(C c);
void ArmsCleanup();
void ArmsReset();
bool LateStep(C c);
void LateReset();

}  // namespace coop::dev::printer_model_drill::detail::guest
