// coop/printer_model/model_selftest.h -- the boot selftest of the printer model's readers and writers: a row a rule, each
// naming the refusal it expects. Once per process; the log gets one verdict line. Pure: no engine object, any thread.

#pragma once

namespace coop::printer_model {

bool RunSelftest();

}  // namespace coop::printer_model
