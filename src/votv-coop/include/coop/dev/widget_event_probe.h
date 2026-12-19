// coop/dev/widget_event_probe.h -- [dev] DO A SLIDER'S VALUE AND A SCROLL BOX'S SCROLL ARRIVE AS CALLS, AND DO OUR OWN CALLS
// BROADCAST THEM?
//
// Ini widget_event_probe=on (VOTVCOOP_DEV_WIDGET_EVENT_PROBE), solo at the main menu, with drill_cursor on. The probe adds a page of
// its own to the menu's switcher, holding one USlider and one UScrollBox of 30 rows, binds the slider's OnValueChanged and the scroll
// box's OnUserScrolled through ue_wrap/widget_click, and measures, logging each count:
//   1. a posted drag on the slider: OnValueChanged arrives at least once, every value inside the slider's range;
//   2. USlider::SetValue called by our code: whether it broadcasts OnValueChanged (a measure, yes or no);
//   3. three posted mouse-wheel steps over the box: OnUserScrolled arrives for each, with the new offset;
//   4. UScrollBox::SetScrollOffset called by our code: whether it broadcasts OnUserScrolled (a measure, yes or no).
// Each verdict is decided by its event: FAIL when a bind was refused, or when an input moved its widget and the handler had not
// been called; INVALID when an input had no effect, or a wait passed its bound. Ends on `rig: VERDICT widget-event PASS|FAIL|
// INVALID`. widget_event_probe=red makes the slider's expected signature layout wrong (widget_click::DevExpectLastSize), so its
// bind must be refused and the run must end FAIL.

#pragma once

namespace coop::dev::widget_event_probe {

// Once per pump frame tail. A latched read when the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::widget_event_probe
