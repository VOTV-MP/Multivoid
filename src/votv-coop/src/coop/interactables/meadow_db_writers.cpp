// coop/interactables/meadow_db_writers.cpp -- see coop/interactables/meadow_db_writers.h.

#include "coop/interactables/meadow_db_writers.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/facts/function_row.h"

#include <iterator>

namespace coop::meadow_db_writers {
namespace {

namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAddSignal, "meadow_db_writers", L"ui_laptop_C", L"addSignal", Declared);
UE_FACT_FN(kRowRemoveSignal, "meadow_db_writers", L"ui_laptop_C", L"removeSignal", Declared);
UE_FACT_FN(kRowSortSignal, "meadow_db_writers", L"ui_laptop_C", L"sortSignal", Declared);
UE_FACT_FN(kRowUbergraphSignalName, "meadow_db_writers", L"ui_signalName_C", L"ExecuteUbergraph_ui_signalName",
           Declared);

struct Writer { const ue_wrap::facts::Function* row; };
const Writer kWriters[] = {
    {&kRowAddSignal},
    {&kRowRemoveSignal},
    {&kRowSortSignal},
    {&kRowUbergraphSignalName},
};
constexpr int kTagWriter = 0x4D445742;  // 'MDWB'
bool g_watchTried = false;  // one attempt a process: a refusal is final

}  // namespace

void Watch(sg::PreFn pre, sg::PostFn post) {
    if (g_watchTried) return;
    g_watchTried = true;
    size_t taken = 0;
    for (const Writer& w : kWriters) {
        if (sg::WatchName(*w.row, kTagWriter, pre, post)) {
            ++taken;
            continue;
        }
        UE_LOGE("meadow_db: the watch on the writer %ls::%ls was refused -- a change it makes goes out only with the "
                "next watched writer's", w.row->Class(), w.row->Name());
    }
    if (taken == std::size(kWriters))
        UE_LOGI("meadow_db: the database's %zu writers are registered at the script-body gate", taken);
}

}  // namespace coop::meadow_db_writers
