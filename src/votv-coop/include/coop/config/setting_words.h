// coop/config/setting_words.h -- a server setting's value in the words a player reads: what a combo lists for a server row and
// what a printed line says for a value, from one place, so that a chat line reads as the Settings row beside it does. The words
// are UTF-8, in this peer's language (l10n). Any thread; each call allocates, so it is for a screen being built or a line being
// printed, never for a frame.

#pragma once

#include "coop/config/config_registry.h"

#include <string>
#include <vector>

namespace coop::config::setting_words {

// One choice of a row shown as a combo: `token` is what the row is set to, `label` what the player reads. `worded`: the label is
// words of its own (Unlimited, Everyone asleep) and not a number.
struct Choice {
    std::string token;
    std::string label;
    bool worded = false;
};

// The value of a string combo's row as one of its words: no spaces round it, in lower case (the game reads the holidays so),
// and a blank one is "auto", the row's default. A set of several names keeps its names, in lower case.
std::string Word(const std::string& stored);

// The choices of a server row shown as a combo, into `out`, which is emptied first; none for a row that has no choices. `now`
// is the value in force, as a choice's token spells it: a distance or a set of holidays that is none of the fixed choices is
// one more choice. The other rows do not read it.
void Choices(const config_registry::Row* row, const std::string& now, std::vector<Choice>& out);

// The value as a player reads it: a flag "On" or "Off", a row with choices its choice's label, any other value as it stands.
// Never empty for a non-empty value.
std::string Words(const config_registry::Row* row, const std::string& value);

// Whether the value reads as words of its own (a flag's on or off, who sleeps, which holidays, an unlimited distance) rather
// than as a number, so that a sentence does not run it on after "is now".
bool ReadsAsWords(const config_registry::Row* row, const std::string& value);

}  // namespace coop::config::setting_words
