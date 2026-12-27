// coop/mod_data/data_place_selftest.cpp -- the boot selftest of where a player's files lie: the count, the
// scratch folder in the mod's folder, and the run of the case files (selftest_checks.h).

#include "coop/mod_data/data_place.h"

#include "selftest_checks.h"

#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <mutex>
#include <string>
#include <system_error>

namespace coop::data_place {
namespace selftest {

void Checks::operator()(bool ok, const char* what) {
    ++total;
    if (ok) { ++pass; return; }
    ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "data_place selftest FAIL: %s", what);
}

}  // namespace selftest

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] {
        namespace fs = std::filesystem;
        selftest::Checks check;
        const std::wstring dataDir = ue_wrap::paths::ModDataDir();
        if (dataDir.empty()) {
            UE_LOGI("data_place selftest: skipped -- the mod has no data folder to make scratch folders in");
            verdict = true;
            return;
        }
        std::error_code ec;
        const ue_wrap::log::Capture held;  // the refusals the cases provoke are no finding of the run
        const fs::path scratch = coop::atomic_file::scratch::Make(dataDir, L"multivoid.selftest-place.");
        fs::create_directories(scratch, ec);
        check(!ec, "the scratch folder is made");
        if (!ec) {
            selftest::RunRuleCases(check, scratch);
            selftest::RunRecordCases(check, scratch);
            selftest::RunMarkCases(check, scratch);
        }
        fs::remove_all(scratch, ec);
        verdict = check.pass == check.total;
        if (verdict) {
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Info, "data_place selftest: %d/%d PASS", check.pass,
                                          check.total);
        } else {
            held.PrintHeld("data_place selftest: the last lines it held");
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "data_place selftest: %d/%d checks passed",
                                          check.pass, check.total);
        }
    });
    return verdict;
}

}  // namespace coop::data_place
