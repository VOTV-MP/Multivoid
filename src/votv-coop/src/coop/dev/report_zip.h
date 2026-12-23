// coop/dev/report_zip.h -- [dev] the finished report zip read back into its entries, for the drills that judge what a saved
// report holds (bug_report_drill, report_window_drill). Any thread.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace coop::dev::report_zip {

struct Item {
    std::string name, body;
};

// Every entry of the zip at `path`, and the zip's own size. False, `why` set, when the file cannot be read, the zip does not
// open or an entry cannot be extracted.
bool Read(const std::wstring& path, std::vector<Item>& items, size_t& zipBytes, std::string& why);

// The entry named `name`; null when there is none.
const Item* Find(const std::vector<Item>& items, const char* name);

}  // namespace coop::dev::report_zip
