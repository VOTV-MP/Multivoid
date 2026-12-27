// coop/model_catalog/catalog_tab.cpp -- the tab shown and left: what opening it asks of the site and of the holds, and
// that leaving it wishes for no picture. A file of its own, so that no part it calls is called back into it.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
#include "catalog_fetch.h"
#include "parts.h"

namespace coop::model_catalog {

void Open() {
    address::ReadBase();
    fetch::LiftHolds();
    parts::ForgetUnansweredPictures();
    parts::AskList();
    parts::NotifyChanged();
}

void Close() { WantPictures({}, std::string()); }

}  // namespace coop::model_catalog
