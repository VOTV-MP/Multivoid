// coop/printer_model/model_text.cpp -- see coop/printer_model/model_text.h.

#include "coop/printer_model/model_text.h"

#include "model_lines.h"

#include "coop/printer_model/model_names.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <new>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::printer_model {
namespace {

using lines::NextWord;
using lines::Trim;

struct Corner {
    uint32_t v = 0, vt = 0, vn = 0;  // 1-based; 0 is none
};

// One UCX_ object: the game builds a hull from its vertices, walking its face corners and searching the ones taken.
struct Hull {
    std::string_view name;
    std::vector<uint32_t> vertices;
    uint32_t triangles = 0;
};

bool IsCollisionName(std::string_view name) { return name.substr(0, 4) == "UCX_"; }

// A face index as written: positive, or negative from the end. Within 1..count, so only what is read can be named.
bool ParseIndex(std::string_view word, uint32_t count, uint32_t& out) {
    const char* const end = word.data() + word.size();
    int64_t value = 0;
    const std::from_chars_result r = std::from_chars(word.data(), end, value);
    if (word.empty() || r.ec != std::errc() || r.ptr != end) return false;
    if (value < 0) value += static_cast<int64_t>(count) + 1;
    if (value < 1 || value > static_cast<int64_t>(count)) return false;
    out = static_cast<uint32_t>(value);
    return true;
}

class Reader {
public:
    Reader(bool keepMtllib, ObjText& out) : keepMtllib_(keepMtllib), out_(out) {}

    // After the last line: a model with no visible face builds nothing in the game.
    Refusal End() const { return visible_ ? Refusal::None : Refusal::NoVisibleFace; }

    Refusal Line(std::string_view line) {
        std::string_view rest = line;
        const std::string_view word = NextWord(rest);
        if (word == "v") return Vector(rest, "v", 3, v_, true);
        if (word == "vt") return Vector(rest, "vt", 2, vt_, false);
        if (word == "vn") return Vector(rest, "vn", 3, vn_, false);
        if (word == "f") return Face(rest);
        if (word == "o" || word == "g" || word == "usemtl") return Group(word, Trim(rest));
        if (word == "s") return Smoothing(rest);
        if (word == "mtllib") Mtllib();
        return Refusal::None;
    }

private:
    Refusal Vector(std::string_view rest, const char* word, int count, uint32_t& total, bool position) {
        if (total >= kObjMaxAttributes) return Refusal::TooManyVertices;
        out_.text += word;
        for (int i = 0; i < count; ++i) {
            const std::string_view value = NextWord(rest);
            if (value.empty()) return Refusal::BadLine;
            float f = 0.f;
            if (!lines::ParseFloat(value, f)) return Refusal::BadNumber;
            if (position && std::fabs(f) > kObjMaxCoordinateCm) return Refusal::OutOfRange;
            out_.text += ' ';
            lines::AppendFloat(out_.text, f);
        }
        out_.text += '\n';
        ++total;
        return Refusal::None;
    }

    // The forms a, a/b, a//c and a/b/c.
    Refusal ParseCorner(std::string_view word, Corner& c) const {
        const size_t first = word.find('/');
        if (!ParseIndex(word.substr(0, first), v_, c.v)) return Refusal::BadIndex;
        if (first == std::string_view::npos) return Refusal::None;
        std::string_view tail = word.substr(first + 1);
        const size_t second = tail.find('/');
        const std::string_view vt = tail.substr(0, second);
        if (second == std::string_view::npos) return ParseIndex(vt, vt_, c.vt) ? Refusal::None : Refusal::BadIndex;
        if (!vt.empty() && !ParseIndex(vt, vt_, c.vt)) return Refusal::BadIndex;
        return ParseIndex(tail.substr(second + 1), vn_, c.vn) ? Refusal::None : Refusal::BadIndex;
    }

    // The UCX_ object the next face belongs to, or null. A model's name is its o line's; with no o line it is the first
    // g line's.
    Hull* CurrentHull() {
        std::string_view name;
        if (sawO_ && IsCollisionName(object_)) name = object_;
        else if (IsCollisionName(group_)) name = group_;
        else if (!sawO_ && IsCollisionName(firstGroup_)) name = firstGroup_;
        else return nullptr;
        for (Hull& h : hulls_)
            if (h.name == name) return &h;
        return nullptr;
    }

    Refusal Face(std::string_view rest) {
        corners_.clear();
        for (std::string_view word = NextWord(rest); !word.empty(); word = NextWord(rest)) {
            // Negative indices grow when written: a face this long still fits a line its reader takes.
            if (corners_.size() >= kObjMaxFaceCorners) return Refusal::TooManyCorners;
            Corner c;
            const Refusal why = ParseCorner(word, c);
            if (why != Refusal::None) return why;
            corners_.push_back(c);
        }
        if (corners_.size() < 3) return Refusal::ShortFace;
        const size_t triangles = corners_.size() - 2;
        if (triangles > kObjMaxTriangles - out_.triangles) return Refusal::TooManyTriangles;
        out_.triangles += static_cast<uint32_t>(triangles);
        Hull* const h = CurrentHull();
        // The importer makes a mesh of each o and g line with faces, a repeated name too: counted at its first face.
        if (partOpen_) {
            if (h && ++hullParts_ > kObjMaxHulls) return Refusal::TooManyHulls;
            if (!h && ++objects_ > kObjMaxObjects) return Refusal::TooManyObjects;
            partOpen_ = false;
        }
        // A usemtl name counts at its first face, a UCX_ one too: that prefix means a hull on a model's name alone.
        if (materialOpen_) {
            materialOpen_ = false;
            if (sections_.insert(material_).second) {
                if (sections_.size() > kObjMaxSections) return Refusal::TooManySections;
                out_.sections = static_cast<uint32_t>(sections_.size());
            }
        }
        if (!h) visible_ = true;
        if (h) {
            if (triangles > kObjMaxHullTriangles - h->triangles) return Refusal::HullTriangles;
            h->triangles += static_cast<uint32_t>(triangles);
            for (const Corner& c : corners_) {
                if (std::find(h->vertices.begin(), h->vertices.end(), c.v) != h->vertices.end()) continue;
                if (h->vertices.size() >= kObjMaxHullVertices) return Refusal::HullVertices;
                h->vertices.push_back(c.v);
            }
        }
        out_.text += 'f';
        for (const Corner& c : corners_) {
            out_.text += ' ';
            lines::AppendUint(out_.text, c.v);
            if (!c.vt && !c.vn) continue;
            out_.text += '/';
            if (c.vt) lines::AppendUint(out_.text, c.vt);
            if (!c.vn) continue;
            out_.text += '/';
            lines::AppendUint(out_.text, c.vn);
        }
        out_.text += '\n';
        return Refusal::None;
    }

    Refusal Group(std::string_view word, std::string_view name) {
        if (!name.empty() && CheckName(name) != Refusal::None) return Refusal::BadName;
        if (++groupLines_ > kObjMaxGroupLines) return Refusal::TooManyGroupLines;
        const bool object = word == "o", group = word == "g";
        if (object || group) partOpen_ = true;
        if (object) {
            sawO_ = true;
            object_ = name;
            group_ = {};  // the importer's: an o line ends the g name before it
        } else if (group) {
            if (!sawG_) firstGroup_ = name;
            sawG_ = true;
            group_ = name;
        } else {
            material_ = name;
            materialOpen_ = true;
        }
        if ((object || group) && IsCollisionName(name) &&
            std::none_of(hulls_.begin(), hulls_.end(), [name](const Hull& h) { return h.name == name; })) {
            if (hulls_.size() >= kObjMaxHulls) return Refusal::TooManyHulls;
            hulls_.push_back(Hull{name, {}, 0});
            out_.hulls = static_cast<uint32_t>(hulls_.size());
        }
        out_.text += word;
        if (!name.empty()) {
            out_.text += ' ';
            out_.text += name;
        }
        out_.text += '\n';
        return Refusal::None;
    }

    Refusal Smoothing(std::string_view rest) {
        const std::string_view value = NextWord(rest);
        if (!Trim(rest).empty()) return Refusal::BadLine;
        if (value == "off") {
            out_.text += "s off\n";
            return Refusal::None;
        }
        uint32_t group = 0;
        const char* const end = value.data() + value.size();
        const std::from_chars_result r = std::from_chars(value.data(), end, group);
        if (value.empty() || r.ec != std::errc() || r.ptr != end) return Refusal::BadLine;
        out_.text += "s ";
        lines::AppendUint(out_.text, group);
        out_.text += '\n';
        return Refusal::None;
    }

    void Mtllib() {
        if (out_.sawMtllib) return;
        out_.sawMtllib = true;
        if (keepMtllib_) out_.text += "mtllib m.mtl\n";
    }

    const bool keepMtllib_;
    ObjText& out_;
    uint32_t v_ = 0, vt_ = 0, vn_ = 0, groupLines_ = 0;
    uint32_t objects_ = 0, hullParts_ = 0;  // o and g lines with faces: the visible ones, the UCX_ ones
    bool partOpen_ = false;  // an o or g line with no face after it yet
    bool sawO_ = false, sawG_ = false;
    std::string_view object_, group_, firstGroup_;  // views into the input
    std::string_view material_;              // the last usemtl line's name
    bool materialOpen_ = false;              // with no face after it yet
    std::unordered_set<std::string_view> sections_;
    std::vector<Hull> hulls_;
    std::vector<Corner> corners_;
    bool visible_ = false;                   // a face outside the UCX_ objects
};

Refusal Read(std::string_view raw, bool keepMtllib, ObjText& out) {
    if (raw.size() > kObjMaxBytes) return Refusal::TooLarge;
    lines::SkipBom(raw);
    out.text.reserve(std::min(raw.size() + 64, kObjMaxBytes));
    Reader reader(keepMtllib, out);
    std::string_view line;
    while (lines::NextLine(raw, line)) {
        if (line.size() > kObjMaxLineBytes) return Refusal::LineTooLong;
        const Refusal why = reader.Line(line);
        if (why != Refusal::None) return why;
        if (out.text.size() > kObjMaxBytes) return Refusal::TooLarge;
    }
    return reader.End();
}

}  // namespace

std::string_view FirstMtllib(std::string_view raw) {
    lines::SkipBom(raw);
    std::string_view line;
    while (lines::NextLine(raw, line)) {
        std::string_view rest = line;
        if (NextWord(rest) == "mtllib") return Trim(rest);
    }
    return {};
}

Refusal ReadObj(std::string_view raw, bool keepMtllib, ObjText& out) {
    out = ObjText{};
    Refusal why = Refusal::Memory;
    try {
        why = Read(raw, keepMtllib, out);
    } catch (const std::bad_alloc&) {
        why = Refusal::Memory;
    }
    if (why != Refusal::None) out = ObjText{};
    return why;
}

}  // namespace coop::printer_model
