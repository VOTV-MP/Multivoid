// coop/content_fetch/own_ends.h -- the streams this peer ended itself (refused at the Begin, gone with a world, or broken),
// whose "could not send" denial from the host is still to come. A fixed ring, nothing allocated: the net thread notes one
// too. A denial that meets one is expected: it ends no ask as a fault. Private to coop/content_fetch; the table's mutex guards it.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstddef>

namespace coop::content_fetch {

class OwnEnds {
public:
    // The oldest note makes room.
    void Note(const FileKey& key) {
        ends_[at_] = {key, true};
        at_ = (at_ + 1) % kKept;
    }
    // True when a stream of the file was ended here and its denial has not come: it has now.
    bool Take(const FileKey& key) {
        for (End& end : ends_) {
            if (!end.open || !(end.file == key)) continue;
            end.open = false;
            return true;
        }
        return false;
    }
    void Clear() {
        for (End& end : ends_) end.open = false;
    }

private:
    static constexpr size_t kKept = 16;
    struct End {
        FileKey file;
        bool    open = false;
    };
    End    ends_[kKept];
    size_t at_ = 0;
};

}  // namespace coop::content_fetch
