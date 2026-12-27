// coop/mod_data/selftest_checks.h -- what the files of `data_place selftest` share. Private to coop/mod_data.
// Every disk case stays inside the scratch folder it is handed: none touches a folder of the player's, the
// real record or the real record's lock.

#pragma once

#include <filesystem>

namespace coop::data_place::selftest {

// The count of one run; a failing check is logged by its name as it happens.
struct Checks {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what);
};

void RunRuleCases(Checks& check, const std::filesystem::path& scratch);    // place_rules_selftest.cpp
void RunRecordCases(Checks& check, const std::filesystem::path& scratch);  // place_record_selftest.cpp
void RunMarkCases(Checks& check, const std::filesystem::path& scratch);    // place_mark_selftest.cpp

}  // namespace coop::data_place::selftest
