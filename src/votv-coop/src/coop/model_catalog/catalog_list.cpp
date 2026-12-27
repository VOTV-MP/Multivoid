// coop/model_catalog/catalog_list.cpp -- see catalog_list.h.

#include "catalog_list.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace coop::model_catalog::lists {
namespace {

using Json = nlohmann::json;

constexpr int kDepthMax = 32;

// The value's destructor walks one frame per level, so a body nested past the bound is refused before it is built.
bool TooDeep(std::string_view text) {
    int depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
        } else if (c == '"') {
            quoted = true;
        } else if (c == '{' || c == '[') {
            if (++depth > kDepthMax) return true;
        } else if (c == '}' || c == ']') {
            --depth;
        }
    }
    return false;
}

// A list's body as JSON; a discarded value when it is over its size, too deep or not JSON.
Json Read(const std::string& body, size_t bytesMax) {
    if (body.size() > bytesMax || TooDeep(body)) return Json(Json::value_t::discarded);
    return Json::parse(body, nullptr, /*allow_exceptions=*/false);
}

bool Number(const Json& object, const char* key, uint64_t most, uint64_t& out) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_unsigned()) return false;
    out = it->get<uint64_t>();
    return out <= most;
}

bool ReadAdult(const Json& tags, std::unordered_set<std::string>& out) {
    if (!tags.is_object()) return false;
    const auto it = tags.find("nsfw");
    if (it == tags.end() || !it->is_array() || it->empty()) return false;
    for (const Json& name : *it) {
        if (!name.is_string()) return false;
        out.insert(name.get<std::string>());
    }
    return true;
}

// Every name of a group but its first is an older one of it: left out when the first is listed.
bool ReadOlder(const Json& versions, const Json& models, std::unordered_set<std::string>& out) {
    if (!versions.is_array()) return false;
    for (const Json& group : versions) {
        if (!group.is_array()) return false;
        if (group.empty() || !group.front().is_string() || !models.contains(group.front().get<std::string>())) continue;
        for (size_t i = 1; i < group.size(); ++i)
            if (group[i].is_string()) out.insert(group[i].get<std::string>());
    }
    return true;
}

}  // namespace

bool NameOk(std::string_view name) {
    if (name.empty() || name.size() > kNameMax || name == "." || name == "..") return false;
    for (const char c : name)
        if (c < 0x20 || c > 0x7E || c == '/' || c == '\\' || c == '%' || c == '?' || c == '#' || c == '"') return false;
    return true;
}

Parsed Parse(const Bodies& bodies, size_t entriesMax) {
    Parsed out;
    const Json models = Read(bodies[0], kBytesMax[0]);
    const Json tags = Read(bodies[1], kBytesMax[1]);
    const Json versions = Read(bodies[2], kBytesMax[2]);
    std::unordered_set<std::string> adult, older;
    if (!models.is_object()) out.why = "the models list is no object of its size";
    else if (models.size() > entriesMax) out.why = "the models list has too many entries";
    else if (!ReadAdult(tags, adult)) out.why = "the tags have no list of adult models";
    else if (!ReadOlder(versions, models, older)) out.why = "the versions are no array of groups";
    if (*out.why) return out;

    auto list = std::make_shared<List>();
    list->reserve(models.size());
    for (const auto& item : models.items()) {
        const std::string& name = item.key();
        const Json& value = item.value();
        uint64_t polys = 0, size = 0, date = 0;
        if (!NameOk(name) || !value.is_object() || !Number(value, "polys", UINT32_MAX, polys) ||
            !Number(value, "size", kModelSizeMax, size) || size == 0 || !Number(value, "date", UINT64_MAX, date)) {
            ++out.leftOut;
            continue;
        }
        if (older.count(name)) continue;
        list->push_back(Entry{name, static_cast<uint32_t>(polys), static_cast<uint32_t>(size), date, adult.count(name) != 0});
    }
    std::sort(list->begin(), list->end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    out.list = std::move(list);
    return out;
}

bool Take(const std::array<fetch::Reply, kSets>& replies, const Bodies* kept, Bodies& taken, Parsed& out) {
    out = Parsed{};
    for (size_t i = 0; i < kSets; ++i) {
        if (replies[i].got == fetch::Got::Ok) {
            taken[i] = replies[i].body;
        } else if (replies[i].got == fetch::Got::NotModified && kept) {
            taken[i] = (*kept)[i];
        } else {
            out.why = "not all three were brought";
            return false;
        }
    }
    out = Parse(taken);
    return out.list != nullptr;
}

}  // namespace coop::model_catalog::lists
