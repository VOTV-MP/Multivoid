#include "ue_wrap/core/safe_read.h"

#include <windows.h>

#include <cstring>

namespace ue_wrap {

// An SEH-only frame: no C++ object with a destructor is in scope, so the __try is legal.
bool SafeReadBytes(const void* from, void* to, size_t n) {
    __try {
        std::memcpy(to, from, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace ue_wrap
