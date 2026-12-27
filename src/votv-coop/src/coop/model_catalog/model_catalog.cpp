// coop/model_catalog/model_catalog.cpp -- what every part shares: the change notice, the folder and the process end.
// The tab's opening is catalog_tab, the list catalog_set, the pictures catalog_pictures, the model jobs catalog_job.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_fetch.h"
#include "parts.h"

#include "coop/mod_data/data_place.h"
#include "ue_wrap/core/game_thread.h"

#include <atomic>

namespace coop::model_catalog {

coop::subscription::SubscriberList<> changed{"model_catalog::changed"};

namespace {
std::atomic<bool> g_noticePosted{false};
}  // namespace

void parts::NotifyChanged() {
    if (fetch::Stopping() || g_noticePosted.exchange(true)) return;
    ue_wrap::game_thread::Post([] {
        g_noticePosted.store(false);
        changed.Call();
    });
}

bool FolderThere() { return !coop::data_place::DownloadedDir().empty(); }

void Stop() { fetch::Stop(); }

}  // namespace coop::model_catalog
