// ui/skins_screen/convert_words.h -- what the Skins screen's "Convert a model" tab says about a row: why it was not
// made, what the conversion changed, and what Add left out. Pure: texts of values, in the chosen language.

#pragma once

#include "coop/skin_import/skin_import.h"
#include "ui/skins_screen/convert_list.h"

#include <string>
#include <vector>

namespace ui::convert_words {

// Why an import made no skin; empty for an outcome that is no refusal. `model` is the model's file name without its
// extension, which names the textures' file beside it.
std::string Refused(const coop::skin_import::Outcome& outcome, const std::string& model);

// The lines under a made skin, only those that are true of it; none under one that was not made.
std::vector<std::string> Notes(const coop::skin_import::Outcome& outcome);

// The line for what the last Add left out, empty for Nothing.
std::string Told(ui::convert_list::Said said);

// The line of a row that Convert does not send, having no name.
const char* NoName();

// The boot selftest (once per process). Logs `convert_words selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace ui::convert_words
