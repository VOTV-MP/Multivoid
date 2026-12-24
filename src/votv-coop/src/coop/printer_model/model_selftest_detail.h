// coop/printer_model/model_selftest_detail.h (the src tree, private) -- what the selftest's files share: the count of
// rows and the rows of each file.

#pragma once

#include "coop/printer_model/model_refusal.h"
#include "ue_wrap/core/log.h"

namespace coop::printer_model::selftest {

struct Checker {
    int total = 0, pass = 0;

    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "printer_model selftest FAIL: %s", what);
    }
    // A row that expects one refusal, or None; a failure says which came.
    void Is(Refusal got, Refusal want, const char* what) {
        ++total;
        if (got == want) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "printer_model selftest FAIL: %s (answered '%s')", what,
                                      RefusalName(got));
    }
};

// model_selftest_file.cpp: the picture reader and writer, and the model file.
void PictureRows(Checker& check);
void FileRows(Checker& check);
// model_selftest_rows.cpp: the receive boundary, both tables and the work area.
void CrossingRows(Checker& check);

}  // namespace coop::printer_model::selftest
