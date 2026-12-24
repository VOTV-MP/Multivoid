// coop/printer_model/model_selftest.h -- the boot selftest of the printer model's readers and writers, its row tables and
// its work area (on a scratch folder under the mod data): a row a rule. Once per process; the log gets one verdict line.
// No engine object, any thread.

#pragma once

namespace coop::printer_model {

bool RunSelftest();

}  // namespace coop::printer_model
