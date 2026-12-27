// coop/model_catalog/model_catalog.h -- the player models a site lists, for the player to pick from: the list, the
// pictures, and a model downloaded and made into a skin of their own folder (coop/skin_import). Own machine only:
// nothing on the wire, no session touched. The files are kept by coop/catalog_cache.
//
// Two hosts, asked over TLS with redirects refused, and nothing but a 200 (a 304 for a list) is a body. Everything
// they serve is hostile input: bounded, parsed off the game thread, a picture judged by its own header, a model
// taken only through the importer. They learn the address, the mod's name and version, the kept ETags and which
// pictures and models were asked for.

#pragma once

#include "coop/skin_import/skin_import.h"
#include "coop/subscription/subscriber_list.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::model_catalog {

struct Entry { std::string name; uint32_t polys, size; uint64_t date; bool adult; };
using List = std::vector<Entry>;                       // sorted by name; names are lower-case ASCII or as given
enum class ListState : uint8_t { None, Loading, Ready, Kept, Failed };   // Kept: an older set, GitHub did not answer
struct Status { ListState state; std::string day; bool refused; };       // day of the shown set, year-month-day; refused: 403/429 holds
enum class Stage : uint8_t { None, Downloading, Converting, Done, Cancelled, Failed };
enum class Trouble : uint8_t { None, Net, Refused, NotThere, Disk, NoFolder };
struct Job { Stage stage; Trouble trouble; coop::skin_import::Outcome outcome; bool wear; };  // outcome with Done
enum class Size : uint8_t { Small, Large };

// All game thread.
void Open();                                           // the tab is shown: the list is asked when its day is not today; a refusal's hold is looked at again
void Close();                                          // no picture is asked any more; a model job goes on
std::shared_ptr<const List> Current();                 // null while there is none
Status Now();

// Whether a developer's address on this PC stands in for the site, as a drill needs. Any thread.
bool OnThisPc();
void WantPictures(std::vector<std::string> smalls, std::string large);   // the whole wish: what is not in it and not begun is dropped, begun ones are stopped
enum class Picture : uint8_t { Waiting, There, Missing };
Picture PictureOf(const std::string& name, Size size, std::shared_ptr<const std::string>& bytes);  // PNG bytes, judged
void ReleasePicture(const std::string& name, Size size);                 // the caller has made its texture: the bytes may go
void Download(const std::string& name, bool wear);     // one job a model; a second press changes only `wear`
void Cancel(const std::string& name);                  // while Downloading
Job JobOf(const std::string& name);                    // stays until the process ends
extern coop::subscription::SubscriberList<> changed;   // list, status, picture or job; at most one post pending
bool FolderThere();                                    // DownloadedDir is not empty
void Stop();                                           // process end, beside shutdown.cpp:144
bool RunSelftest();

}  // namespace coop::model_catalog
