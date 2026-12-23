// coop/dev/host_tools_drill_window.cpp -- see coop/dev/host_tools_drill_shared.h. The window's own checks: the list and its
// picture, the Count box, Spawn, the tabs and the key catch.

#include "host_tools_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/host_tools_drill_input.h"
#include "ui/cheat_event_binds.h"
#include "ui/host_tools/host_tools_items.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/native_row_list.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cctype>
#include <cstring>
#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace CH = coop::cheats;
namespace CP = ui::cheat_panes;
namespace DC = coop::dev::drill_chat;
namespace Hands = coop::dev::host_tools_drill::input;
namespace IT = ui::host_tools::items;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;
namespace W  = ui::host_tools::window;

constexpr const wchar_t* kItemClass = L"prop_crowbar_C";
constexpr int kHostMax = 50, kGuestMax = 10;

void Drawn(const char* tab) {
    UE_LOGI("host_tools_drill: DRAWN %s (%s)", tab, RoleName());
    Hands::Shot(tab, IsHost());
}

void* TabButton(const char* name) {
    for (int i = 0; W::DevStripName(i); ++i)
        if (std::strcmp(W::DevStripName(i), name) == 0) return W::DevStrip().Button(i);
    return nullptr;
}

bool SearchKeeps() {
    for (int i = 0; i < IT::DevCount(); ++i) {
        std::string name = IT::DevNameAt(i);
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (name.find(kItem) == std::string::npos) return false;
    }
    return IT::DevRankOf(kItem) >= 0;
}

bool PictureLive() {
    void* const texture = IT::DevPictureShown() ? U::ImageBrushTexture(IT::DevPicture()) : nullptr;
    return texture && R::IsLive(texture);
}

// ---- the list and the picture ------------------------------------------------------------------------------------------

void Listed() {
    if (!IT::DevListed() || IT::DevCount() == 0) return;   // the game fills its list a little after the world is up
    g.allRows = IT::DevCount();
    if (!IT::DevSelected().empty() || IT::DevPictureShown()) {
        Finish(RV::Outcome::Fail, "a list nobody picked from shows a pick '%s' and picture %d", IT::DevSelected().c_str(),
               IT::DevPictureShown() ? 1 : 0);
        return;
    }
    Next();
}

void Narrowed() {
    if (Hands::Pending()) return;   // judged once every posted character is read
    if (!Await(IT::DevCount() < g.allRows && SearchKeeps(), "'%s' typed in the search leaves %d of %d rows", kItem,
               IT::DevCount(), g.allRows))
        return;
    if (IsHost()) Posted(Hands::Erase(static_cast<int>(std::strlen(kItem))));
    Next();
}

void Restored() {
    if (!Await(IT::DevCount() == g.allRows, "the search was emptied and %d of %d rows show", IT::DevCount(), g.allRows)) return;
    Posted(Hands::Type(kItem));
    Next();
}

void PickRow() {
    if (Hands::Pending()) return;
    if (!Await(IT::DevCount() < g.allRows && IT::DevRankOf(kItem) >= 0, "'%s' typed finds no '%s'", kItem, kItem)) return;
    auto* const list = IT::DevList();
    const int rank = IT::DevRankOf(kItem);
    if (!list) return;
    list->ScrollToRank(rank);
    if (Press(list->ButtonOfRank(rank), "the item's row")) Next();
}

// The picture can follow the names by seconds (the game publishes its textures after them), so it is given more ticks.
void Picked() {
    if (!Await(IT::DevSelected() == kItem, "the click on the row picked '%s', not '%s'", IT::DevSelected().c_str(), kItem))
        return;
    if (!PictureLive()) {
        if (++g.ticks > kFollowTicks * 20) Finish(RV::Outcome::Fail, "the picked row shows no live picture");
        return;
    }
    if (++g.drawn < kDrawnTicks) return;
    Drawn("Items");
    Next();
}

// ---- the Count box ------------------------------------------------------------------------------------------------------

// A letter does not stand, a number does, a number past the bound is held to it, and the box left shows the bound.
void CountSteps(Step step) {
    const int max = IsHost() ? kHostMax : kGuestMax;
    switch (step) {
    case Step::CountFocus:
        if (!Press(IT::DevCountBox(), "the Count box")) return;
        Posted(Hands::EraseAll() && Hands::Type("x"));
        Next();
        return;
    case Step::CountLetter:
        if (Hands::Pending()) return;   // a letter is judged once it has been read
        if (!Await(IT::DevCountText().empty(), "a letter typed in the Count box stands: '%s'", IT::DevCountText().c_str()))
            return;
        Posted(Hands::Type("7"));
        Next();
        return;
    case Step::CountDigit:
        if (!Await(IT::DevCountText() == "7" && IT::DevCountValue() == 7, "7 typed reads '%s' and %d",
                   IT::DevCountText().c_str(), IT::DevCountValue()))
            return;
        Posted(Hands::Type("99"));
        Next();
        return;
    case Step::CountOver:
        if (Hands::Pending()) return;
        if (!Await(IT::DevCountValue() == max, "'%s' typed reads %d, not held to %d", IT::DevCountText().c_str(),
                   IT::DevCountValue(), max))
            return;
        Next();
        return;
    case Step::CountLeave:
        if (Press(IT::DevSearchBox(), "the search box")) Next();
        return;
    case Step::CountHeld:
        if (!Await(IT::DevCountText() == std::to_string(max), "the Count box left shows '%s', not %d",
                   IT::DevCountText().c_str(), max))
            return;
        Next();
        return;
    case Step::CountOne:
        if (!Press(IT::DevCountBox(), "the Count box")) return;
        Posted(Hands::EraseAll() && Hands::Type("1"));
        Next();
        return;
    default:
        return;
    }
}

// ---- Spawn ----------------------------------------------------------------------------------------------------------------

void SpawnSteps(Step step) {
    switch (step) {
    case Step::SpawnReady: {
        const auto enabled = U::WidgetIsEnabled(IT::DevSpawnButton());
        if (IT::DevCountValue() != 1 || !enabled || !*enabled) return;   // the request mirror refills with time
        g.world = Standing();
        g.statusBase = g.statusEvents;
        Next();
        return;
    }
    case Step::Spawn:
        if (Press(IT::DevSpawnButton(), "the Spawn button")) Next();
        return;
    case Step::Spawned: {
        const CH::Status s = CH::LastStatus();
        if (!Await(g.statusEvents != g.statusBase, "Spawn was pressed and no request was made")) return;
        if (!s.valid || s.pending) return;   // the host's answer to a guest
        if (s.op != coop::net::CheatOp::SpawnItem || s.reason != coop::net::CheatReason::Ok || s.done != 1) {
            Finish(RV::Outcome::Fail, "the spawn came to '%s' (%d done)", CH::StatusLine(s).c_str(), s.done);
            return;
        }
        if (!Await(W::DevStatus() == CH::StatusLine(s), "the status line reads '%s', not '%s'", W::DevStatus().c_str(),
                   CH::StatusLine(s).c_str()))
            return;
        if (IsHost() && !Await(Standing() == g.world + 1, "the spawn was answered and %d of the item stand, not %d",
                               Standing(), g.world + 1))
            return;
        UE_LOGI("host_tools_drill: %s: one %s spawned, the status reads '%s'", RoleName(), kItem, W::DevStatus().c_str());
        if (!IsHost()) DC::Say(kSpawned);
        Next();
        return;
    }
    default:
        return;
    }
}

// ---- the key catch --------------------------------------------------------------------------------------------------------

// A catch begun for the window: Escape ends it and the window stays; the next catch takes F8, once.
void CatchSteps(Step step) {
    switch (step) {
    case Step::CatchBegin:
        if (::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_SHIFT) < 0 || ::GetKeyState(VK_MENU) < 0) return;
        CP::BeginEventBindCapture(kEvent, CP::CaptureOwner::Window);
        if (CP::ReadBindView().capturing != kEvent) {
            Finish(RV::Outcome::Invalid, "no key catch began for %s", kEvent);
            return;
        }
        Posted(Hands::Key(VK_ESCAPE));
        Next();
        return;
    case Step::CatchEscape:
        if (!Await(CP::ReadBindView().capturing.empty(), "Escape was posted and the key catch goes on")) return;
        Next();
        return;
    case Step::CatchKept:
        if (++g.ticks < kFollowTicks) return;   // a window that also read the Escape would have closed by now
        if (!W::IsOpen()) {
            Finish(RV::Outcome::Fail, "Escape ended the key catch and closed the window too");
            return;
        }
        Next();
        return;
    case Step::CatchAgain:
        g.acceptedBase = CP::ReadEventBindStats().accepted;
        CP::BeginEventBindCapture(kEvent, CP::CaptureOwner::Window);
        g.bound = true;
        Posted(Hands::Key(VK_F8));
        Next();
        return;
    case Step::Bound: {
        const CP::EventBindStats s = CP::ReadEventBindStats();
        if (!Await(s.accepted == g.acceptedBase + 1 && CP::EventBindText(kEvent) == "F8",
                   "F8 posted into a catch bound '%s' %u times", CP::EventBindText(kEvent).c_str(),
                   s.accepted - g.acceptedBase))
            return;
        if (++g.ticks < kFollowTicks) return;   // a second bind of the same press would have come by now
        if (CP::ReadEventBindStats().accepted != g.acceptedBase + 1 || !W::IsOpen()) {
            Finish(RV::Outcome::Fail, "one F8 bound %u times, or closed the window",
                   CP::ReadEventBindStats().accepted - g.acceptedBase);
            return;
        }
        CP::ClearEventBind(kEvent);
        g.bound = false;
        UE_LOGI("host_tools_drill: host: Escape ended the catch, F8 bound once, the window stood");
        Next();
        return;
    }
    default:
        return;
    }
}

}  // namespace

std::string Strip() {
    std::string out;
    for (int i = 0; W::DevStripName(i); ++i) {
        if (i) out += ' ';
        out += W::DevStripName(i);
    }
    return out;
}

std::string CurrentTab() { return W::DevCurrent() ? W::DevCurrent() : "none"; }

int Standing() {
    int n = 0;
    for (void* o : R::FindObjectsByClass(kItemClass))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

void WindowStep(Step step) {
    switch (step) {
    case Step::DrawnMyself:
        if (++g.ticks < kDrawnTicks) return;
        Drawn("Myself");
        Next();
        return;
    case Step::PressItems:
        if (Press(TabButton("Items"), "the Items tab")) Next();
        return;
    case Step::Listed: Listed(); return;
    case Step::SearchFocus:
        if (!Press(IT::DevSearchBox(), "the search box")) return;
        Posted(Hands::Type(kItem));
        Next();
        return;
    case Step::Narrowed: Narrowed(); return;
    case Step::Restored: Restored(); return;
    case Step::PickRow: PickRow(); return;
    case Step::Picked: Picked(); return;
    case Step::CountFocus:
    case Step::CountLetter:
    case Step::CountDigit:
    case Step::CountOver:
    case Step::CountLeave:
    case Step::CountHeld:
    case Step::CountOne: CountSteps(step); return;
    case Step::SpawnReady:
    case Step::Spawn:
    case Step::Spawned: SpawnSteps(step); return;
    case Step::PressMyself:
        if (Press(TabButton("Myself"), "the Myself tab")) Next();
        return;
    case Step::DrawnMyselfTab:
        if (!Await(CurrentTab() == "Myself", "the Myself tab was pressed and '%s' is open", CurrentTab().c_str())) return;
        if (++g.drawn < kDrawnTicks) return;
        Drawn("Myself");
        Next();
        return;
    case Step::CatchBegin:
    case Step::CatchEscape:
    case Step::CatchKept:
    case Step::CatchAgain:
    case Step::Bound: CatchSteps(step); return;
    default: return;
    }
}

}  // namespace coop::dev::host_tools_drill
