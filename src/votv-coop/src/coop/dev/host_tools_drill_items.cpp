// coop/dev/host_tools_drill_items.cpp -- see coop/dev/host_tools_drill_shared.h. The Items tab: the list and its picture,
// Escape out of a focused box, the Count box, Spawn, the Sandbox row, and a double click that spawns at another player.

#include "host_tools_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_keys.h"
#include "ui/host_tools/host_tools_items.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/native_row_list.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace CH = coop::cheats;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace Hands = coop::dev::host_tools_drill::input;
namespace IT = ui::host_tools::items;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SMT = ui::host_tools::spawn_menu_tools;
namespace U  = ue_wrap::umg;
namespace VK = coop::voice_keys;
namespace W  = ui::host_tools::window;

constexpr int kHostMax = 50, kGuestMax = 10;
constexpr int kGuestSlot = 1;            // the other player of a two-player session, seen by the host
constexpr float kAtPlayerCm = 250.f;     // a spawn at a player lands this close to its puppet, flat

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
    const int talk = coop::voice_chat::PttKey();
    if (talk < 'A' || talk > 'Z') {
        Finish(RV::Outcome::Invalid, "the talk key is 0x%X, not a letter: it types nothing in a box", talk);
        return;
    }
    const VK::Seen seen = VK::SeenOf(VK::Key::Talk);
    g.talkTaken = seen.taken;
    g.talkRefused = seen.refused;
    Posted(Hands::Hold(static_cast<unsigned>(talk)));
    Next();
}

// The talk key typed in the search box is a letter of the search and opens no microphone; the letter goes, and the
// item's name is typed. The key stays down until the mod has counted it (g.sub is 1 once its release is posted), since the
// voice judges a press on a later tick and counts nothing for one already released.
void TalkSteps(Step step) {
    if (Hands::Pending()) return;
    if (step == Step::TalkTyped) {
        const VK::Seen seen = VK::SeenOf(VK::Key::Talk);
        if (seen.taken != g.talkTaken) {
            Finish(RV::Outcome::Fail, "the talk key typed in the search box opened the microphone");
            return;
        }
        if (g.sub == 0) {
            if (seen.refused != g.talkRefused) {
                Posted(Hands::LetGo());
                g.sub = 1;
                g.ticks = 0;
            } else if (++g.ticks > kFollowTicks) {
                Finish(RV::Outcome::Invalid, "the talk key held down in the search box was not judged in %d ticks",
                       kFollowTicks);
            }
            return;
        }
        if (!Await(IT::DevCount() < g.allRows,
                   "the talk key typed in the search box: %u presses left to the box, %d of %d rows show",
                   seen.refused - g.talkRefused, IT::DevCount(), g.allRows))
            return;
        Posted(Hands::Erase(1));
        Next();
        return;
    }
    if (!Await(IT::DevCount() == g.allRows, "the letter was erased and %d of %d rows show", IT::DevCount(), g.allRows)) return;
    Posted(Hands::Type(kItem));
    Next();
}

// ---- Escape out of a box -----------------------------------------------------------------------------------------------

// The first Escape leaves the box and nothing else: the box lets go, the window stays, the text stays.
void Left(bool focused, bool textKept, const char* box) {
    if (!W::IsOpen()) {
        Finish(RV::Outcome::Fail, "Escape in the focused %s box closed the window", box);
        return;
    }
    if (!Await(!focused, "Escape in the focused %s box left it holding the keyboard", box)) return;
    if (++g.drawn < kFollowTicks) return;   // a window that also read the press would have closed by now
    if (!textKept) {
        Finish(RV::Outcome::Fail, "Escape in the focused %s box changed its text", box);
        return;
    }
    UE_LOGI("host_tools_drill: %s: Escape left the %s box, the window stood", RoleName(), box);
    Next();
}

void EscapeSteps(Step step) {
    switch (step) {
    case Step::SearchEscape:
        if (Hands::Pending()) return;
        if (!Await(IT::DevSearchFocused() && SearchKeeps(), "the search box typed into is not focused")) return;
        Posted(Hands::Key(VK_ESCAPE));
        Next();
        return;
    case Step::SearchLeft: Left(IT::DevSearchFocused(), IT::DevCount() < g.allRows, "search"); return;
    case Step::CountEscape:
        if (Hands::Pending()) return;
        if (!Await(IT::DevCountText() == "1" && IT::DevCountFocused(), "the Count box holds '%s', focused %d",
                   IT::DevCountText().c_str(), IT::DevCountFocused() ? 1 : 0))
            return;
        Posted(Hands::Key(VK_ESCAPE));
        Next();
        return;
    case Step::CountLeft: Left(IT::DevCountFocused(), IT::DevCountText() == "1", "Count"); return;
    default: return;
    }
}

// ---- the picked row ------------------------------------------------------------------------------------------------------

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
        if (++g.ticks > kSlowTicks) Finish(RV::Outcome::Fail, "the picked row shows no live picture");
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
        if (Retype(IT::DevCountBox(), IT::DevCountText(), "x", "the Count box")) Next();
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
        if (Retype(IT::DevCountBox(), IT::DevCountText(), "1", "the Count box")) Next();
        return;
    default:
        return;
    }
}

// ---- Spawn ----------------------------------------------------------------------------------------------------------------

bool CanSpawn() {
    const auto enabled = U::WidgetIsEnabled(IT::DevSpawnButton());
    return IT::DevCountValue() == 1 && enabled && *enabled;   // the request mirror refills with time
}

// True once the request a press made was answered Ok with one done; a FAIL on any other answer.
bool SpawnedOne() {
    const CH::Status s = CH::LastStatus();
    if (!s.valid || s.pending) return false;   // the host's answer to a guest
    if (s.op != coop::net::CheatOp::SpawnItem || s.reason != coop::net::CheatReason::Ok || s.done != 1) {
        Finish(RV::Outcome::Fail, "the spawn came to '%s' (%d done)", CH::StatusLine(s).c_str(), s.done);
        return false;
    }
    return true;
}

void SpawnSteps(Step step) {
    switch (step) {
    case Step::SpawnReady:
        if (!CanSpawn()) return;
        g.world = Count(kItemClass);
        g.statusBase = g.statusEvents;
        Next();
        return;
    case Step::Spawn:
        if (Press(IT::DevSpawnButton(), "the Spawn button")) Next();
        return;
    case Step::Spawned: {
        if (!Await(g.statusEvents != g.statusBase, "Spawn was pressed and no request was made")) return;
        if (!SpawnedOne()) return;
        const CH::Status s = CH::LastStatus();
        if (!Await(W::DevStatus() == CH::StatusLine(s), "the status line reads '%s', not '%s'", W::DevStatus().c_str(),
                   CH::StatusLine(s).c_str()))
            return;
        if (IsHost() && !AwaitSlow(Count(kItemClass) == g.world + 1, "the spawn was answered and %d of the item stand, not %d",
                                   Count(kItemClass), g.world + 1))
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

// ---- the Sandbox row ------------------------------------------------------------------------------------------------------

// The square follows the click, and a second click puts the switch back.
void MenuSteps(Step step) {
    const int was = g.menuWas ? 1 : 0;
    switch (step) {
    case Step::MenuOffered:
        if (IT::DevMenuPainted() < 0) {
            if (++g.ticks > kSlowTicks)
                Finish(RV::Outcome::Invalid, "the Sandbox row is not offered: the world is Sandbox or its mode is unread");
            return;
        }
        g.menuWas = IT::DevMenuPainted() == 1;
        Next();
        return;
    case Step::MenuClick:
        if (!Press(IT::DevMenuCheck(), "the Sandbox square")) return;
        g.menuFlipped = true;
        Next();
        return;
    case Step::MenuFollowed:
        if (!AwaitSlow(SMT::Read().on != g.menuWas && IT::DevMenuPainted() == 1 - was,
                       "the Sandbox square was clicked: the switch is %d and the square %d", SMT::Read().on ? 1 : 0,
                       IT::DevMenuPainted()))
            return;
        Next();
        return;
    case Step::MenuBack:
        if (Press(IT::DevMenuCheck(), "the Sandbox square")) Next();
        return;
    case Step::MenuRestored:
        if (!AwaitSlow(SMT::Read().on == g.menuWas && IT::DevMenuPainted() == was,
                       "the Sandbox square was clicked back: the switch is %d and the square %d", SMT::Read().on ? 1 : 0,
                       IT::DevMenuPainted()))
            return;
        g.menuFlipped = false;
        UE_LOGI("host_tools_drill: host: the Sandbox switch followed the square and was put back");
        Next();
        return;
    default:
        return;
    }
}

// ---- a double click at another player -----------------------------------------------------------------------------------

float FlatCm(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y));
}

void DoubleClick() {
    auto* const list = IT::DevList();
    const int rank = IT::DevRankOf(kItem);
    if (!list || rank < 0) return;
    if (g.sub == 0) {
        if (g.ticks == 0) {
            if (!CanSpawn()) return;
            g.before = Actors(kItemClass);
            g.statusBase = g.statusEvents;
            list->ScrollToRank(rank);
            g.ticks = 1;
        }
        if (!Press(list->ButtonOfRank(rank), "the item's row")) return;
        g.clickMs = ::GetTickCount64();
        g.sub = 1;
        Hands::Forget();
        return;
    }
    if (!Press(list->ButtonOfRank(rank), "the item's row")) return;
    g.gapMs = ::GetTickCount64() - g.clickMs;
    Next();
}

void DoubleSpawned() {
    if (g.statusEvents == g.statusBase) {
        if (Hands::Pending() || ++g.ticks <= kFollowTicks) return;
        if (g.gapMs > ::GetDoubleClickTime())
            Finish(RV::Outcome::Invalid, "the two posted clicks came %llu ms apart, over the system's double click",
                   static_cast<unsigned long long>(g.gapMs));
        else
            Finish(RV::Outcome::Fail, "a double click on the row made no request");
        return;
    }
    if (!SpawnedOne()) return;
    const int wanted = static_cast<int>(g.before.size()) + 1;
    if (!AwaitSlow(Count(kItemClass) == wanted, "a double click was answered and %d of the item stand, not %d",
                   Count(kItemClass), wanted))
        return;
    if (++g.drawn < kDrawnTicks) return;
    void* fresh = nullptr;
    for (void* o : Actors(kItemClass))
        if (std::find(g.before.begin(), g.before.end(), o) == g.before.end()) fresh = o;
    auto& players = coop::players::Registry::Get();
    coop::RemotePlayer* const guest = players.Puppet(kGuestSlot);
    ue_wrap::FVector at{}, there{}, here{};
    if (!fresh || !guest || !E::TryGetActorLocation(fresh, at) || !E::TryGetActorLocation(guest->GetActor(), there) ||
        !E::TryGetActorLocation(players.Local(), here)) {
        Finish(RV::Outcome::Invalid, "the new item, the guest or this player has no place");
        return;
    }
    if (FlatCm(at, there) > kAtPlayerCm || FlatCm(at, there) >= FlatCm(at, here)) {
        Finish(RV::Outcome::Fail, "the double click's %s landed %.0f cm from the guest and %.0f cm from the host", kItem,
               FlatCm(at, there), FlatCm(at, here));
        return;
    }
    UE_LOGI("host_tools_drill: host: a double click spawned one %s %.0f cm from the guest", kItem, FlatCm(at, there));
    Next();
}

}  // namespace

bool ItemsStep(Step step) {
    switch (step) {
    case Step::PressItems:
        if (Press(TabButton("Items"), "the Items tab")) Next();
        return true;
    case Step::Listed: Listed(); return true;
    case Step::SearchFocus:
        if (!Press(IT::DevSearchBox(), "the search box")) return true;
        Posted(Hands::Type(kItem));
        Next();
        return true;
    case Step::Narrowed: Narrowed(); return true;
    case Step::Restored: Restored(); return true;
    case Step::TalkTyped:
    case Step::TalkErased: TalkSteps(step); return true;
    case Step::SearchEscape:
    case Step::SearchLeft:
    case Step::CountEscape:
    case Step::CountLeft: EscapeSteps(step); return true;
    case Step::PickRow: PickRow(); return true;
    case Step::Picked: Picked(); return true;
    case Step::CountFocus:
    case Step::CountLetter:
    case Step::CountDigit:
    case Step::CountOver:
    case Step::CountLeave:
    case Step::CountHeld:
    case Step::CountOne: CountSteps(step); return true;
    case Step::SpawnReady:
    case Step::Spawn:
    case Step::Spawned: SpawnSteps(step); return true;
    case Step::MenuOffered:
    case Step::MenuClick:
    case Step::MenuFollowed:
    case Step::MenuBack:
    case Step::MenuRestored: MenuSteps(step); return true;
    case Step::TargetStep:
        if (Press(IT::DevTargetButton(), "the Spawn at button")) Next();
        return true;
    case Step::TargetSet:
        if (!Await(IT::DevTargetSlot() == kGuestSlot, "'Spawn at' stepped to slot %d, not the guest's %d",
                   IT::DevTargetSlot(), kGuestSlot))
            return true;
        Next();
        return true;
    case Step::DoubleClick: DoubleClick(); return true;
    case Step::DoubleSpawned: DoubleSpawned(); return true;
    default: return false;
    }
}

}  // namespace coop::dev::host_tools_drill
