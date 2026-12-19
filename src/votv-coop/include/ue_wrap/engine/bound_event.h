// ue_wrap/engine/bound_event.h -- run a Blueprint event stub the way its widget's delegate would.
//
// A button the game binds in its Blueprint (ComponentBoundEvent) has a stub function on the owning widget class,
// `BndEvt__<widget>_K2Node_ComponentBoundEvent_<n>_OnButtonClickedEvent__DelegateSignature`, with no parameters, whose body
// enters the ubergraph at the handler's label. Slate raises the click through ProcessEvent on that stub, so calling the stub
// by name through ProcessEvent runs the same handler as a press. Engine-wrapper layer (principle 7): no gameplay, no coop
// state. Game thread only.

#pragma once

namespace ue_wrap::engine {

// Calls `fname` on `obj` through ProcessEvent with no arguments, the function `obj`'s class dispatches (its own or an
// ancestor's), found by name and memoised per class. False when `obj` is null or not live, the class has no function of
// that name, the function takes parameters (a zeroed frame is no argument list, so it is refused rather than run), or the
// dispatch was refused. Game thread.
bool CallBoundEvent(void* obj, const wchar_t* fname);

}  // namespace ue_wrap::engine
