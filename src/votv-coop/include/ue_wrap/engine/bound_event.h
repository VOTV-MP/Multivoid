// ue_wrap/engine/bound_event.h -- run a Blueprint event stub the way its widget's delegate would.
//
// A button the game binds in its Blueprint (ComponentBoundEvent) has a stub function on the owning widget class,
// `BndEvt__<widget>_K2Node_ComponentBoundEvent_<n>_OnButtonClickedEvent__DelegateSignature`, with no parameters, whose body
// enters the ubergraph at the handler's label. Slate raises the click through ProcessEvent on that stub, so calling the stub
// by name through ProcessEvent runs the same handler as a press. Engine-wrapper layer (principle 7): no gameplay, no coop
// state. Game thread only.

#pragma once

#include <string>

namespace ue_wrap::engine {

// Calls `fname` on `obj` through ProcessEvent with no arguments, the function `obj`'s class dispatches (its own or an
// ancestor's), found by name and memoised per class. False when `obj` is null or not live, the class has no function of
// that name, the function takes parameters (a zeroed frame is no argument list, so it is refused rather than run), or the
// dispatch was refused. Game thread.
bool CallBoundEvent(void* obj, const wchar_t* fname);

// The bound-event stubs `owner`'s own class declares (functions named `BndEvt__...` outered to the class), and among them the
// ones whose name starts with `prefix` and holds `needle`; `name` is the last match. A stub's name carries the designer's
// K2Node number, so a caller that must call one without knowing it asks here, demands exactly one match, and keeps the name it
// got. A walk of the object array, made once per class and selection and kept (a failed answer too: a class's stubs do not
// change), never per frame. Game thread.
struct BoundEventStub {
    std::wstring name;
    int          declared = 0;   // every BndEvt__ stub the class declares
    int          matches = 0;    // those the prefix and the needle select
};
BoundEventStub FindBoundEventStub(void* owner, const wchar_t* prefix, const wchar_t* needle);

}  // namespace ue_wrap::engine
