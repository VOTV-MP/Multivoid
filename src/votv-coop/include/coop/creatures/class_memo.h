// coop/creatures/class_memo.h -- a yes or no asked of a class once, for a test a hot path makes of an object's class.
//
// Kept per class object with the object index's listing of it (ue_wrap::object_index::ClassListingId), so a class
// unloaded and loaded again, even at the same address, is asked anew. A class the index does not list is asked each
// time and kept for none. Game thread.
#pragma once

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <unordered_map>

namespace coop::creatures {

class ClassMemo {
public:
    // `ask(cls)` answers for a class not kept yet. False for a null or dead object.
    template <class Ask>
    bool Of(void* obj, Ask&& ask) {
        if (!obj || !ue_wrap::reflection::IsLive(obj)) return false;
        void* const cls = ue_wrap::reflection::ClassOf(obj);
        if (!cls) return false;
        const uint64_t listing = ue_wrap::object_index::ClassListingId(cls);
        if (listing == 0) return ask(cls);
        Entry& e = map_[cls];
        if (e.listing != listing) e = Entry{listing, ask(cls)};
        return e.yes;
    }

private:
    struct Entry {
        uint64_t listing = 0;
        bool yes = false;
    };
    std::unordered_map<void*, Entry> map_;
};

}  // namespace coop::creatures
