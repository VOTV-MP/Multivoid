// coop/dev/printer_model_forge.h -- [dev] the hostile host of the printer model drill's bad arm (ini prn_forge / env
// VOTVCOOP_PRN_FORGE, the HOST): the made file of a model whose folder name ends bad1..bad6 is replaced by one that breaks one
// rule of the model file (coop/printer_model/model_file), each a different rule, so a guest's refusals can be seen to hold.

#pragma once

namespace coop::dev::printer_model_forge {

// Hands coop/printer_model the forge when the knob is on. Game thread, once per install.
void Install();

// Whether a file the forge should have broken could not be made, so the model's own file goes. Any thread.
bool Failed();

}  // namespace coop::dev::printer_model_forge
