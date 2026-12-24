// coop/dev/mod_settings_drill_profile.h -- what the profile arm's two files share: its presses and steps, the state its judges read,
// the verdict calls and the judges themselves (mod_settings_drill_profile_judge.cpp). A private header of coop/dev (src tree, not
// include/).

#pragma once

#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::profile {

// What the exact row is typed: a preset's hex (the combo must select Cyan), a text that is no colour (Apply must refuse it), and a
// preset that is staged and never applied (Back must drop it).
constexpr const wchar_t* kGoodHex = L"#3FE0FF";
constexpr const wchar_t* kBadHex = L"#12345G";
constexpr const wchar_t* kStageHex = L"#FF4A4A";
constexpr const char* kGoodPreset = "3FE0FF";
constexpr const char* kStagePreset = "FF4A4A";

enum class Press {
    Settings, Collapse, Expand, BackupOpen, BackupRow, BackupApply, SkinOpen, SkinRow, ColourOpen, ColourRow, Apply, TypeGood,
    ApplyGood, TypeBad, ApplyBad, Reset, SkinOpenAgain, SkinRowAgain, TypeStage, Back
};
enum class Step { WaitReady, WaitBake, Shot, Aim, Down, Up, Effect, Typing, Committed, WaitBackup, WaitSkin, Done };

inline bool IsTyping(Press p) { return p == Press::TypeGood || p == Press::TypeBad || p == Press::TypeStage; }

inline const wchar_t* TypedFor(Press p) { return p == Press::TypeGood ? kGoodHex : p == Press::TypeBad ? kBadHex : kStageHex; }

// The arm's state the judges read and write (game thread only), defined in mod_settings_drill_profile.cpp.
extern Press                    g_press;               // the press under way
extern bool                     g_shotScrolled;        // the Profile section was asked to scroll into view for its picture
extern std::string              g_pick;                // the skin it picks
extern std::string              g_applied;             // the skin Apply was given
extern std::string              g_heldPak;             // the pak held at the start; empty when the skin held is shipped
extern std::string              g_backupPick;          // the backup skin it picks while a pak is held
extern std::string              g_colourSet;           // the name colour row after Apply took the typed preset
extern std::vector<std::string> g_usable;              // the usable skins the bake was judged on
extern ui::mod_settings::Counts g_before;              // the section's event counts when the press began
extern uint32_t                 g_skinWritesAtApply;   // the count of skin writes Apply left

// The step moves on; the verdict is said at once and once, with the install as the drill found it.
void Go(Step s);
void Finish(coop::rig_verdict::Outcome o, const char* what);
void FinishF(coop::rig_verdict::Outcome o, const char* fmt, ...);

// The skins the catalog offers and the engine can wear, in the catalog's order.
std::vector<std::string> UsableSkins();

// The backup skin row's legs. JudgeBackupRow holds the row's widget to the skin row's value: it stands for a pak and is
// collapsed for a shipped skin. Each bool is false while its leg is not over or has decided the verdict.
bool JudgeBackupRow(const char* when);
bool JudgeBackupList();
void JudgeBackupPick();
bool JudgeBackupApply();
bool JudgeBackupWritten();

// What each leg of the arm must have left, said by Finish/FinishF when it did not. JudgeApply is false when it decided the verdict.
void JudgeBake();
void JudgeSkinPick();
void JudgeColourPick();
bool JudgeApply();
void JudgeTyped();
void JudgeColourApply();
void JudgeReset();
void JudgeBack();

}  // namespace coop::dev::mod_settings_drill::detail::profile
