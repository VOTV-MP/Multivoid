// coop/printer_model/model_cfg.cpp -- see coop/printer_model/model_cfg.h.
//
// The game reads a cfg line by line (ui_printer's gatherConfigInfo): a line that begins "filter_" sets the filter of the
// texture <type>_<name> to whether its value is not 0; any other line is split at its first '=', the key matched without
// case, and a value converted as a number, a colour (R= G= B= A=) or a vector (X= Y= Z=). Its physical material byte picks
// one of 16 surfaces (printedObject's switch).

#include "coop/printer_model/model_cfg.h"

#include "model_lines.h"

#include "coop/printer_model/model_names.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <new>
#include <utility>

namespace coop::printer_model {
namespace {

using lines::NextWord;
using lines::Trim;

// ---- the mtl ----------------------------------------------------------------------------------------------------------

struct Material {
    std::string_view name;
    bool hasKd = false;
    float kd[3] = {};
};

void Emit(const Material& m, std::string& text) {
    text += "newmtl ";
    text += m.name;
    text += '\n';
    if (!m.hasKd) return;
    text += "Kd";
    for (const float v : m.kd) {
        text += ' ';
        lines::AppendFloat(text, v);
    }
    text += '\n';
}

Refusal Mtl(std::string_view raw, std::string& text) {
    if (raw.size() > kMtlMaxBytes) return Refusal::TooLarge;
    lines::SkipBom(raw);
    Material current;
    uint32_t materials = 0;
    std::string_view line;
    while (lines::NextLine(raw, line)) {
        std::string_view rest = line;
        const std::string_view word = NextWord(rest);
        if (word == "newmtl") {
            const std::string_view name = Trim(rest);
            if (CheckName(name) != Refusal::None) return Refusal::BadName;
            if (materials) Emit(current, text);
            if (++materials > kMtlMaxMaterials) return Refusal::TooManyMaterials;
            current = Material{name, false, {}};
        } else if (word == "Kd" && materials) {
            for (float& v : current.kd)
                if (!lines::ParseFloat(NextWord(rest), v)) return Refusal::BadNumber;
            current.hasKd = true;
        }
    }
    if (materials) Emit(current, text);
    return Refusal::None;
}

// ---- the cfg ----------------------------------------------------------------------------------------------------------

enum class Kind : uint8_t { Flag, Surface, Number, Colour, Offset };

struct Key {
    const char* name;
    Kind kind;
    float low, high;
};

// The keys ui_printer's prepareCfg writes, in its order.
constexpr Key kKeys[] = {
    {"physical_material", Kind::Surface, 0.f, 15.f},
    {"emissive_strength", Kind::Number, 0.f, 100.f},
    {"is_lamp", Kind::Flag, 0.f, 1.f},
    {"lamp_color", Kind::Colour, 0.f, 1.f},
    {"lamp_offset", Kind::Offset, -1000.f, 1000.f},
    {"lamp_intensity", Kind::Number, 0.f, 100000.f},
    {"lamp_attenuation", Kind::Number, 0.f, 20000.f},
    {"lamp_shadows", Kind::Flag, 0.f, 1.f},
    {"health", Kind::Number, 0.f, 100000.f},
    {"impact_resistance", Kind::Number, 0.f, 100000.f},
    {"damage_resistance", Kind::Number, 0.f, 100000.f},
    {"light_toggle", Kind::Flag, 0.f, 1.f},
};
constexpr size_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);
constexpr const char* kTypes[] = {"diffuse", "pbr", "normal", "emissive"};

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool SameWord(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return Lower(x) == Lower(y); });
}

// One number clamped into the key's range.
bool Clamped(std::string_view value, const Key& key, float& out) {
    if (!lines::ParseFloat(Trim(value), out)) return false;
    out = std::min(std::max(out, key.low), key.high);
    return true;
}

// The number after `label` ("R=") in a colour or a vector, up to the next ',', ')' or blank.
bool Component(std::string_view value, std::string_view label, const Key& key, float& out, bool* missing) {
    *missing = false;
    for (size_t at = 0; at + label.size() <= value.size(); ++at) {
        if (!SameWord(value.substr(at, label.size()), label)) continue;
        std::string_view tail = value.substr(at + label.size());
        while (!tail.empty() && lines::IsBlank(tail.front())) tail.remove_prefix(1);
        return Clamped(tail.substr(0, tail.find_first_of(",) \t")), key, out);
    }
    *missing = true;
    return false;
}

// The canonical value of `key` from the text after its '='.
Refusal Value(const Key& key, std::string_view value, std::string& out) {
    out.clear();
    float n = 0.f;
    if (key.kind == Kind::Colour || key.kind == Kind::Offset) {
        const bool colour = key.kind == Kind::Colour;
        const char* const labels[] = {colour ? "R=" : "X=", colour ? "G=" : "Y=", colour ? "B=" : "Z="};
        out += '(';
        for (const char* const label : labels) {
            bool missing = false;
            if (!Component(value, label, key, n, &missing)) return missing ? Refusal::BadLine : Refusal::BadNumber;
            if (out.size() > 1) out += ',';
            out += label;
            lines::AppendFloat(out, n);
        }
        if (colour) {
            bool missing = false;
            if (Component(value, "A=", key, n, &missing)) {
                out += ",A=";
                lines::AppendFloat(out, n);
            } else if (!missing) {
                return Refusal::BadNumber;
            }
        }
        out += ')';
        return Refusal::None;
    }
    if (!lines::ParseFloat(Trim(value), n)) return Refusal::BadNumber;
    if (key.kind == Kind::Number) {
        lines::AppendFloat(out, std::min(std::max(n, key.low), key.high));
        return Refusal::None;
    }
    // A flag and the surface are the integer the game's conversion takes: toward zero.
    const float whole = std::trunc(n);
    if (key.kind == Kind::Flag) out += whole != 0.f ? '1' : '0';
    else lines::AppendUint(out, static_cast<uint32_t>(std::min(std::max(whole, key.low), key.high)));
    return Refusal::None;
}

struct Filter {
    std::string_view name;
    bool on = false;
};

class Table {
public:
    Refusal Line(std::string_view line) {
        if (line.substr(0, 7) == "filter_") return FilterLine(line.substr(7));
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) return Refusal::None;
        const std::string_view name = line.substr(0, eq);
        for (size_t i = 0; i < kKeyCount; ++i)
            if (SameWord(name, kKeys[i].name)) return Value(kKeys[i], line.substr(eq + 1), values_[i]);
        return Refusal::None;
    }

    void Write(std::string& text) const {
        for (size_t i = 0; i < kKeyCount; ++i) {
            if (values_[i].empty()) continue;
            text += kKeys[i].name;
            text += '=';
            text += values_[i];
            text += '\n';
        }
        for (const auto& [key, filter] : filters_) {
            text += "filter_";
            text += kTypes[key.first];
            text += '_';
            text += filter.name;
            text += filter.on ? "=1\n" : "=0\n";
        }
    }

private:
    // "<type>_<name>=<value>". A line of another type, without exactly one '=', or whose name no texture can have, is an
    // unknown line.
    Refusal FilterLine(std::string_view rest) {
        const size_t eq = rest.find('=');
        // The game cuts at the first =, so a line with a second one reaches no texture there: unknown here too.
        if (eq == std::string_view::npos || rest.find('=', eq + 1) != std::string_view::npos) return Refusal::None;
        const std::string_view full = rest.substr(0, eq);
        const size_t cut = full.find('_');
        if (cut == std::string_view::npos) return Refusal::None;
        size_t type = 0;
        while (type < 4 && !SameWord(full.substr(0, cut), kTypes[type])) ++type;
        const std::string_view name = full.substr(cut + 1);
        if (type == 4 || CheckTextureName(name) != Refusal::None) return Refusal::None;
        float value = 0.f;
        if (!lines::ParseFloat(Trim(rest.substr(eq + 1)), value)) return Refusal::BadNumber;
        filters_[{type, FoldName(name)}] = Filter{name, std::trunc(value) != 0.f};
        return filters_.size() > kCfgMaxFilters ? Refusal::TooManyFilters : Refusal::None;
    }

    std::string values_[kKeyCount];                                  // empty: the file has no such line
    std::map<std::pair<size_t, std::u32string>, Filter> filters_;    // the game finds a texture without case
};

Refusal Cfg(std::string_view raw, std::string& text) {
    if (raw.size() > kCfgMaxBytes) return Refusal::TooLarge;
    // The game saves a text that is not plain ASCII as UTF-16.
    std::string narrow;
    if (raw.size() >= 2 && raw.compare(0, 2, "\xFF\xFE") == 0) {
        if (raw.size() % 2) return Refusal::BadLine;
        std::wstring wide((raw.size() - 2) / 2, L'\0');
        for (size_t i = 0; i < wide.size(); ++i)
            wide[i] = static_cast<wchar_t>(static_cast<uint8_t>(raw[2 + 2 * i]) |
                                           (static_cast<uint8_t>(raw[3 + 2 * i]) << 8));
        narrow = coop::text::ToUtf8Exact(wide);
        raw = narrow;
    }
    lines::SkipBom(raw);
    Table table;
    std::string_view line;
    while (lines::NextLine(raw, line)) {
        const Refusal why = table.Line(line);
        if (why != Refusal::None) return why;
    }
    table.Write(text);
    // A clamped or converted value can print longer than it was written.
    return text.size() > kCfgMaxBytes ? Refusal::TooLarge : Refusal::None;
}

template <typename Read>
Refusal Guarded(Read read, std::string_view raw, std::string& text) {
    text.clear();
    Refusal why = Refusal::Memory;
    try {
        why = read(raw, text);
    } catch (const std::bad_alloc&) {
        why = Refusal::Memory;
    }
    if (why != Refusal::None) text.clear();
    return why;
}

}  // namespace

Refusal ReadMtl(std::string_view raw, std::string& text) { return Guarded(&Mtl, raw, text); }

Refusal ReadCfg(std::string_view raw, std::string& text) { return Guarded(&Cfg, raw, text); }

}  // namespace coop::printer_model
