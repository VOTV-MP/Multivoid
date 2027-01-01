// coop/commands/commands_selftest.h -- the commands' un-gated boot selftest, run at every session
// start on both peers: pinned lines through the tokenizer, pinned players through the resolver, a
// test command tree through the registry and the dispatcher, the projected grants table against the
// builtins and the moderation and mute commands, the moderation, mute, settings and `/mv`
// commands over fake ports, the grammar over test trees, the chat bar's completion.

#pragma once

namespace coop::commands {

// Logs `commands selftest: ALL PASS (N checks)`, or one `commands selftest FAIL: <case>` per
// failure and `commands selftest: M/N checks passed`.
bool RunSelftest();

// The run's tally; the case files of this folder take it by reference.
struct Checker {
    int pass = 0, total = 0;
    void operator()(bool ok, const char* what);
};

// The command line's tokenizer over pinned lines (commands_cases_split.cpp), called by RunSelftest;
// `breakIt` (the selftest_break_commands row) makes the first expectation wrong.
void SplitCases(Checker& check, bool breakIt);

// The projected grants table against the registry the host builds (commands_cases_projected.cpp), called by RunSelftest.
void ProjectedCases(Checker& check);

// The moderation commands over fake ports (commands_cases_moderation.cpp), called by RunSelftest.
void ModerationCases(Checker& check);

// /lightning over fake ports (commands_cases_lightning.cpp), called by RunSelftest.
void LightningCases(Checker& check);

// /mute and /unmute over fake ports, the word `forever` and the completion of the muted
// (commands_cases_mute.cpp), called by RunSelftest.
void MuteCases(Checker& check);

// The maker each mute and ban command hands its verb, and the reply for a record the host made
// (commands_cases_makers.cpp), called by RunSelftest.
void MakerCases(Checker& check);

// Nobody but the host acts on a moderator, at the dispatcher, the registry and the crematorium order
// (commands_cases_moderators.cpp), called by RunSelftest.
void ModeratorStepCases(Checker& check);

// `/mv user <who> rights`: the words, who may be named and who may give, and the table's nodes
// (commands_cases_rights.cpp), called by RunSelftest.
void RightsCases(Checker& check);

// The limit on a guest's /tphere and the filter on a command's reason (commands_cases_bring.cpp), called by
// RunSelftest.
void BringCases(Checker& check);

// The settings commands over fake ports (commands_cases_settings.cpp), called by RunSelftest.
void SettingsCases(Checker& check);

// The command grammar over test trees (commands_cases_grammar.cpp): a targeted parent, the
// argument kinds, and the nodes a tree declares (leaves only, the Notify qualifier's own node),
// called by RunSelftest.
void GrammarCases(Checker& check);

// The `/mv` commands over fake ports and an in-memory store (commands_cases_mv.cpp), called by
// RunSelftest.
void MvCases(Checker& check);

// The chat bar's command completion over a test tree (commands_cases_complete.cpp), called by
// RunSelftest; `breakIt` (the selftest_break_commands row) makes one expectation wrong.
void CompleteCases(Checker& check, bool breakIt);

// /save over a registry of its own, and whether the live one holds it as its row says (commands_cases_spots.cpp),
// called by RunSelftest.
void SpotCases(Checker& check);

}  // namespace coop::commands
