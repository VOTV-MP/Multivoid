// coop/model_catalog/parts.h -- what the catalog's parts ask of one another: the change notice, the list, the pictures.
// Private to coop/model_catalog.

#pragma once

#include "coop/model_catalog/model_catalog.h"

#include <cstddef>
#include <string>

namespace coop::model_catalog::parts {

// `changed` is called on the game thread soon after; many notices become one. Any thread.
void NotifyChanged();

// Game thread.
void AskList(bool stale);                       // a set not today's, or a `stale` one: kept files are read, the site is asked
void CancelJobs();                              // [dev] what the red arm LostJob does as the tab is left
const Entry* FindEntry(const std::string& name);   // in the shown set; null when not there
void ForgetUnansweredPictures();                // a picture the net did not bring may be asked again

// The site's PNG read whole by our own reader and written anew: the engine's decoder ends the process on a bad picture, so
// it is only ever given a file we made. False, for no whole picture or one larger than the site makes it, leaves `bytes`
// as they were. Throws std::bad_alloc when memory is short. A catalog thread.
bool Redraw(std::string& bytes, Size size);

}  // namespace coop::model_catalog::parts
