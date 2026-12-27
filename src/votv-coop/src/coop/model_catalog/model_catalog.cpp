// coop/model_catalog/model_catalog.cpp -- the tab's opening and closing, the change notice and the process end. The list
// is catalog_set, the pictures catalog_pictures, the model jobs catalog_job.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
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

void Open() {
    address::ReadBase();
    fetch::LiftHolds();
    parts::ForgetUnansweredPictures();
    parts::AskList();
    parts::NotifyChanged();
}

void Close() { WantPictures({}, std::string()); }

bool FolderThere() { return !coop::data_place::DownloadedDir().empty(); }

void Stop() { fetch::Stop(); }

}  // namespace coop::model_catalog
