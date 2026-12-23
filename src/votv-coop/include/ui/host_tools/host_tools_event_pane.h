// ui/host_tools/host_tools_event_pane.h -- the Events tab's right pane: the picked event's name and what it does, when the
// game runs it, its risk, the state of the level volume it arms (host), the key it is bound to, Run event and Complete now
// (a dangerous event asks first, here), and why a key was refused. The request goes through coop::cheats and the host
// judges it. Game thread only.

#pragma once

#include "coop/dev/event_trigger.h"

namespace ui::host_tools::event_pane {

// The pane into `column`, a VerticalBox; `buttonDonor` is the game's button the small buttons wear.
bool Build(void* column, void* buttonDonor);
// The event the pane shows, null for none picked. Another event drops a pending question and a key being caught.
void Pick(const coop::dev::event_trigger::EventInfo* event);
// The Key row and the refusal as the binds are now (ui/host_tools/event_binds).
void ShowBinds();
// The timed read of what nothing announces: whether a request may go and, for the host, the volume's state. Returns false
// when a request may not go now, which the status line says.
bool Read(bool authority);
// The tab goes away: the question drops and a key being caught by this window is cancelled.
void Leave();
// The widgets are going or gone: drops every pointer and unbinds, touching no widget. Idempotent.
void Forget();

// [dev] For the drill: the picked event's name, the buttons, whether the dangerous question is up, the clicks on it
// ignored as a part of the click that raised it, whether a click made now would be answered, how long after the question
// the click of the last press on Run it began (below 0: before it), and the red that answers an early click.
const char* DevPicked();
void* DevRunButton();
void* DevForceButton();
void* DevRunItButton();
void* DevBackButton();
void* DevBindButton();
void* DevClearButton();
bool DevAsking();
unsigned DevEarlyClicks();
bool DevQuestionTakesClicks();
int DevRunItAgeMs();
void DevAnswerEarly(bool answer);

}  // namespace ui::host_tools::event_pane
