// coop/model_catalog/catalog_pictures.cpp -- the pictures wished for: taken from the kept files or from the site on the
// picture threads, read whole and written anew by us, and held until the caller has made its texture.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
#include "catalog_fetch.h"
#include "parts.h"

#include "coop/catalog_cache/catalog_cache.h"
#include "coop/printer_model/model_png.h"
#include "ue_wrap/engine/image_header.h"

#include <map>
#include <new>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace coop::model_catalog {
namespace {

namespace cache = coop::catalog_cache;

// What each size may cost: the wait, the bytes and the pixels.
struct Rule {
    int totalMs;
    size_t bytes;
    int32_t width, height;
};
constexpr Rule kSmall{15000, 128u << 10, 256, 320};
constexpr Rule kLarge{30000, 2u << 20, 1024, 1280};
const Rule& RuleOf(Size size) { return size == Size::Small ? kSmall : kLarge; }

enum class State : uint8_t { Waiting, There, Gone, Unanswered };   // Gone: for the process. Unanswered: until the next Open

struct Held {
    State state = State::Waiting;
    std::shared_ptr<const std::string> bytes;   // with There
    fetch::Flag stop;                           // with Waiting
};

using Which = std::pair<std::string, Size>;

struct Table {
    std::mutex mu;
    std::map<Which, Held> held;   // under mu
};

// Never destroyed: a picture thread may still be at work when the process ends.
Table& Shared() {
    static Table* const table = new Table;
    return *table;
}

// Records how the picture `which` asked under `stop` ended; nothing when it is no longer wished for.
void Deliver(const Which& which, const fetch::Flag& stop, State state, std::string bytes) {
    Table& t = Shared();
    {
        std::lock_guard<std::mutex> lk(t.mu);
        const auto it = t.held.find(which);
        if (it == t.held.end() || it->second.stop != stop || stop->load()) return;
        it->second.state = state;
        it->second.stop.reset();
        if (state == State::There) it->second.bytes = std::make_shared<const std::string>(std::move(bytes));
    }
    parts::NotifyChanged();
}

// A picture thread.
void BringWhole(const Which& which, uint64_t date, const fetch::Flag& stop) {
    if (stop->load()) return;
    const Size size = which.second;
    const Rule& rule = RuleOf(size);
    const cache::Key key{which.first, date, size == Size::Small ? cache::Kind::Small : cache::Kind::Large};
    std::string bytes;
    if (cache::Read(key, rule.bytes, bytes)) {
        if (parts::Redraw(bytes, size)) return Deliver(which, stop, State::There, std::move(bytes));
        cache::Drop(key);
    }
    fetch::Reply reply = fetch::Get(address::FileUrl(address::Base(), which.first, key.kind),
                                    {rule.totalMs, rule.bytes, false}, std::string(), stop);
    switch (reply.got) {
    case fetch::Got::Ok:
        bytes = reply.body;
        if (!parts::Redraw(bytes, size)) return Deliver(which, stop, State::Gone, {});
        cache::Keep(key, reply.body);
        return Deliver(which, stop, State::There, std::move(bytes));
    case fetch::Got::NotThere:
    case fetch::Got::TooBig:
        return Deliver(which, stop, State::Gone, {});
    case fetch::Got::Stopped:
        return;
    default:
        return Deliver(which, stop, State::Unanswered, {});
    }
}

// A picture thread. Short of memory a picture is unanswered, to be asked again: it is not the picture that was bad.
void Bring(const Which& which, uint64_t date, const fetch::Flag& stop) {
    try {
        BringWhole(which, date, stop);
    } catch (const std::bad_alloc&) {
        Deliver(which, stop, State::Unanswered, {});
    }
}

}  // namespace

bool parts::Redraw(std::string& bytes, Size size) {
    const auto* const data = reinterpret_cast<const uint8_t*>(bytes.data());
    const Rule& rule = RuleOf(size);
    int32_t width = 0, height = 0;   // asked first, so an outsized picture costs no memory
    if (!ue_wrap::image_header::PixelSize(data, bytes.size(), width, height) || width > rule.width || height > rule.height)
        return false;
    printer_model::Picture picture;
    std::vector<uint8_t> png;
    const printer_model::Refusal why = printer_model::DecodePicture(data, bytes.size(), picture);
    if (why == printer_model::Refusal::Memory) throw std::bad_alloc();
    if (why != printer_model::Refusal::None) return false;
    if (!printer_model::EncodePicture(picture, png)) throw std::bad_alloc();
    bytes.assign(reinterpret_cast<const char*>(png.data()), png.size());
    return true;
}

void parts::ForgetUnansweredPictures() {
    Table& t = Shared();
    std::lock_guard<std::mutex> lk(t.mu);
    for (auto it = t.held.begin(); it != t.held.end();)
        it = it->second.state == State::Unanswered ? t.held.erase(it) : std::next(it);
}

void WantPictures(std::vector<std::string> smalls, std::string large) {
    std::set<Which> wished;
    for (std::string& name : smalls) wished.emplace(std::move(name), Size::Small);
    if (!large.empty()) wished.emplace(std::move(large), Size::Large);
    struct Start {
        Which which;
        uint64_t date;
        fetch::Flag stop;
    };
    std::vector<Start> starts;
    Table& t = Shared();
    {
        std::lock_guard<std::mutex> lk(t.mu);
        // What is no longer wished for goes; what the site is known not to have is remembered.
        for (auto it = t.held.begin(); it != t.held.end();) {
            const Held& held = it->second;
            if (wished.count(it->first) || held.state == State::Gone || held.state == State::Unanswered) {
                ++it;
                continue;
            }
            if (held.stop) held.stop->store(true);
            it = t.held.erase(it);
        }
        for (const Which& which : wished) {
            if (t.held.count(which)) continue;
            const Entry* const entry = parts::FindEntry(which.first);
            Held held;
            if (!entry) {
                held.state = State::Unanswered;
            } else {
                held.stop = std::make_shared<std::atomic<bool>>(false);
                starts.push_back({which, entry->date, held.stop});
            }
            t.held.emplace(which, std::move(held));
        }
    }
    // The large picture goes ahead of the small ones that wait.
    for (Start& start : starts) {
        const bool first = start.which.second == Size::Large;
        fetch::Post(fetch::Line::Pictures, [s = std::move(start)] { Bring(s.which, s.date, s.stop); }, first);
    }
}

Picture PictureOf(const std::string& name, Size size, std::shared_ptr<const std::string>& bytes) {
    Table& t = Shared();
    std::lock_guard<std::mutex> lk(t.mu);
    bytes.reset();
    const auto it = t.held.find(Which{name, size});
    if (it == t.held.end() || it->second.state == State::Waiting) return Picture::Waiting;
    if (it->second.state != State::There) return Picture::Missing;
    bytes = it->second.bytes;
    return Picture::There;
}

void ReleasePicture(const std::string& name, Size size) {
    Table& t = Shared();
    std::lock_guard<std::mutex> lk(t.mu);
    const auto it = t.held.find(Which{name, size});
    if (it != t.held.end() && it->second.state == State::There) t.held.erase(it);
}

}  // namespace coop::model_catalog
