// coop/object_content/kinds/custom_picture_dev.cpp -- see coop/object_content/kinds/custom_picture_dev.h. Reads of the kind's own
// tables for the [dev] picture drill; nothing here changes them.

#include "coop/object_content/kinds/custom_picture_dev.h"

#include "custom_picture_detail.h"

#include <algorithm>
#include <tuple>
#include <vector>

namespace coop::object_content::custom_picture::dev {
namespace {

static_assert(std::tuple_size<Id>::value == kIdBytes, "the drill's id is the kind's id");

bool ListOf(uint8_t list, names::List& out) {
    if (list >= ue_wrap::main_gamemode_pictures::kListCount) return false;
    out = static_cast<names::List>(list);
    return true;
}

Id ToDev(const custom_picture::Id& id) {
    Id out{};
    std::copy(id.begin(), id.end(), out.begin());
    return out;
}

custom_picture::Id FromDev(const Id& id) {
    custom_picture::Id out{};
    std::copy(id.begin(), id.end(), out.begin());
    return out;
}

void Fill(const names::Row& r, Row& out) {
    out.list = static_cast<uint8_t>(r.list);
    out.name = r.name;
    out.id = ToDev(r.id);
    out.bytes = r.bytes;
}

}  // namespace

bool RowAt(size_t index, Row& out) {
    const std::vector<names::Row>& rows = names::Rows();
    if (index >= rows.size()) return false;
    Fill(rows[index], out);
    return true;
}

bool Held(const Id& id) { return store::Has(FromDev(id)); }

void* HeldTexture(const Id& id) { return store::TextureOf(FromDev(id)); }

bool MvName(const Id& id, std::wstring& out) {
    ue_wrap::reflection::FName name{};
    if (!store::NameOf(FromDev(id), name)) return false;
    out = ue_wrap::reflection::ToString(name);
    return true;
}

size_t RepaintsQueued() { return gate::RepaintsQueued(); }

bool Announced(uint8_t list, const std::wstring& name) {
    names::List l = names::List::Posters;
    return ListOf(list, l) && host::IsAnnounced(l, name);
}

}  // namespace coop::object_content::custom_picture::dev
