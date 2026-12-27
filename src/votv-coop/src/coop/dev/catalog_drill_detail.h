// coop/dev/catalog_drill_detail.h -- what the arms of catalog_drill share: the server's folder, the presses of the tab
// and the waits on what it shows (catalog_drill.cpp). The presses, the waits and the staging of the player's files are the
// Skins screen's drills' (skins_screen_drill_detail.h). A step that cannot go on says the verdict and answers false.
// Called on the drill's own thread.

#pragma once

#include "coop/model_catalog/model_catalog.h"

#include <functional>
#include <string>

namespace coop::dev::catalog_drill::detail {

inline constexpr const char* kModel = "mvdrill_model_00";   // of serve.py's list
inline constexpr const char* kOdd = "mvdrill_$@[!=] x";     // characters the address has to encode; first in the list
inline constexpr const char* kTwoWords = "mvdrill_two words";
inline constexpr const char* kAdult = "mvdrill_adult_0";
inline constexpr const char* kSplit = "mvdrill_split_0";    // its pictures lie in a second file
inline constexpr const char* kCancel = "mvdrill_model_01";
inline constexpr const char* kAway = "mvdrill_model_02";
inline constexpr const char* kFar = "zz_mvdrill_far";       // five models at the list's end

bool SetMode(const char* mode);                                   // the server's, from its next request on
int Requests(const std::string& mode, const std::string& part);    // its log's lines of this run; an empty mode: any
bool Check(const std::function<std::string()>& fault);            // a game-thread check; a non-empty answer is a FAIL

bool OpenTab();                                  // the Skins line, then the tab "Model catalog"
bool ListUp();                                   // the list has come from the server and stands on the page
bool PicturesSettled();                          // no tile of the window waits for its picture
bool Search(const std::string& words, size_t expected);
bool Pick(const std::string& name);              // the model's tile pressed, and the pane says it

bool HostileSteps();
bool PictureSteps();
bool SiteSteps();

}  // namespace coop::dev::catalog_drill::detail
