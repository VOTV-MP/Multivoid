// coop/mod_data/data_place.cpp -- see coop/mod_data/data_place.h.

#include "coop/mod_data/data_place.h"

#include "ue_wrap/core/paths.h"

namespace coop::data_place {

const std::wstring& PersonalDir() {
    static const std::wstring dir = ue_wrap::paths::ModDataDir();
    return dir;
}

const std::wstring& DownloadedDir() {
    static const std::wstring dir = ue_wrap::paths::ModDataDir();
    return dir;
}

}  // namespace coop::data_place
