// coop/photo/album_header.cpp -- see album_header.h.

#include "album_header.h"

#include "coop/object_content/formats/jpeg.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace coop::album_header {
namespace {

using Header = std::shared_ptr<const std::vector<uint8_t>>;

std::atomic<State> g_state{State::NotMade};
std::mutex         g_mu;
Header             g_header;  // under g_mu; never changes once published

Header Published() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_header;
}

}  // namespace

void Make() {
    if (g_state.load(std::memory_order_acquire) != State::NotMade) return;
    std::vector<uint8_t> bytes;
    if (!ue_wrap::photo_album::EncoderHeader(bytes)) {
        g_state.store(State::Failed, std::memory_order_release);
        UE_LOGE("photo_album: the game's encoder gave no header -- every guest's picture will be refused");
        return;
    }
    const size_t size = bytes.size();
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_header = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    }
    g_state.store(State::Ready, std::memory_order_release);
    UE_LOGI("photo_album: the encoder's header is %zu bytes", size);
}

State Now() { return g_state.load(std::memory_order_acquire); }

bool Matches(const uint8_t* jpeg, size_t len) {
    const Header h = Published();
    return h && jpeg && len >= h->size() && std::memcmp(jpeg, h->data(), h->size()) == 0;
}

bool Walks(const uint8_t* jpeg, size_t len, uint32_t bound) {
    const coop::object_content::ObjectFacts facts{ue_wrap::photo_album::kPhotoWidth, ue_wrap::photo_album::kPhotoHeight,
                                                  bound};
    return coop::object_content::formats::WalkJpeg(jpeg, len, facts) == coop::object_content::FormatResult::Ok;
}

}  // namespace coop::album_header
