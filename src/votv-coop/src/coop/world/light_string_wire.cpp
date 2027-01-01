// coop/world/light_string_wire.cpp -- what a string of lights on the wire may be: its key, its points, its blob. See
// coop/world/light_string_sync.h.

#include "light_string_internal.h"

#include "coop/items/save_record_wire.h"
#include "coop/net/protocol.h"

#include <algorithm>
#include <cmath>

namespace coop::light_string_sync::detail {

namespace W = coop::save_record_wire;

bool KeyOk(const std::wstring& k) {
    return !k.empty() && k.size() <= kMaxKey && k != L"None" &&
           std::all_of(k.begin(), k.end(), [](wchar_t c) { return c >= 32 && c <= 126; });
}

std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key) {
    std::vector<uint8_t> b;
    W::AppU8(b, op);
    W::AppWStr(b, key);
    return b;
}

std::vector<uint8_t> Blob(uint8_t op, const String& s) {
    std::vector<uint8_t> b = Blob(op, s.key);
    W::AppU8(b, s.noLight ? 1 : 0);
    W::AppU16(b, static_cast<uint16_t>(s.points.size()));
    for (const FVector& p : s.points) {
        W::AppF32(b, p.X);
        W::AppF32(b, p.Y);
        W::AppF32(b, p.Z);
    }
    return b;
}

std::vector<uint8_t> GoneBlob(const std::wstring& key, uint8_t taker) {
    std::vector<uint8_t> b = Blob(kGone, key);
    W::AppU8(b, taker);
    return b;
}

// A place at zero is refused: the game would read it as "take the hit instead".
Body ReadString(const std::vector<uint8_t>& b, size_t& o, size_t most, String& s) {
    uint8_t noLight = 0;
    uint16_t n = 0;
    if (!W::RdU8(b, o, noLight) || !W::RdU16(b, o, n) || noLight > 1 || n < 2) return Body::Bad;
    if (n > most) return Body::TooMany;
    if (b.size() - o != size_t{n} * 12) return Body::Bad;
    s.noLight = noLight != 0;
    s.points.resize(n);
    for (FVector& p : s.points) {
        if (!W::RdF32(b, o, p.X) || !W::RdF32(b, o, p.Y) || !W::RdF32(b, o, p.Z)) return Body::Bad;
        for (const float v : {p.X, p.Y, p.Z})
            if (!std::isfinite(v) || std::fabs(v) > coop::net::kMaxCoord) return Body::Bad;
        if (p.X == 0.f && p.Y == 0.f && p.Z == 0.f) return Body::Bad;
    }
    return Body::Ok;
}

}  // namespace coop::light_string_sync::detail
