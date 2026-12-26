// coop/skin_convert/mdl_roles.cpp -- see mdl_roles.h. The names are those of the usual biped rigs: "Bip01 L UpperArm",
// "Bip01 Pelvis", "L Arm1" and the like. A name is lowered, loses its rig's prefix, and splits at spaces, `_`, `.` and
// `-`; "l", "left", "r" and "right" give the side, what is left joined is the part's name.

#include "mdl_roles.h"

#include <string>
#include <string_view>

namespace coop::skin_convert {

namespace {

// White space as the names' bytes (latin-1) have it.
bool IsSpace(unsigned char c) { return (c >= 9 && c <= 13) || (c >= 28 && c <= 32) || c == 0x85 || c == 0xA0; }
bool IsSeparator(unsigned char c) { return IsSpace(c) || c == '_' || c == '.' || c == '-'; }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// "bip<spaces><digits>" at `at`: the position after it, or `at` when there is none.
size_t AfterBip(std::string_view n, size_t at) {
    if (n.substr(at, 3) != "bip") return at;
    at += 3;
    while (at < n.size() && IsSpace(n[at])) ++at;
    while (at < n.size() && IsDigit(n[at])) ++at;
    return at;
}

size_t AfterSeparators(std::string_view n, size_t at) {
    while (at < n.size() && IsSeparator(n[at])) ++at;
    return at;
}

struct Spoken {
    std::string base;
    Side side = Side::None;
};

Spoken Speak(const std::string& name) {
    std::string n;
    size_t from = 0, to = name.size();
    while (from < to && IsSpace(name[from])) ++from;
    while (to > from && IsSpace(name[to - 1])) --to;
    for (size_t i = from; i < to; ++i) n.push_back(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);

    size_t at = AfterBip(n, 0);
    if (at == 0 && n.compare(0, 10, "valvebiped") == 0) at = 10;
    if (at != 0) {
        at = AfterSeparators(n, at);
        const size_t again = AfterBip(n, at);
        if (again != at) at = AfterSeparators(n, again);
    }

    Spoken out;
    while (at < n.size()) {
        at = AfterSeparators(n, at);
        size_t end = at;
        while (end < n.size() && !IsSeparator(n[end])) ++end;
        const std::string_view word = std::string_view(n).substr(at, end - at);
        at = end;
        if (word.empty()) continue;
        if (out.side == Side::None && (word == "l" || word == "left")) out.side = Side::Left;
        else if (out.side == Side::None && (word == "r" || word == "right")) out.side = Side::Right;
        else out.base += word;
    }
    return out;
}

// `prefix` followed by digits only, or by nothing.
bool Numbered(std::string_view s, std::string_view prefix) {
    if (s.substr(0, prefix.size()) != prefix) return false;
    for (size_t i = prefix.size(); i < s.size(); ++i) {
        if (!IsDigit(s[i])) return false;
    }
    return true;
}

}  // namespace

std::vector<Role> NameRoles(const std::vector<Bone>& bones) {
    std::vector<Spoken> spoken;
    spoken.reserve(bones.size());
    bool hasArm1 = false, hasLeg1 = false, hasThigh = false;
    for (const Bone& bone : bones) {
        spoken.push_back(Speak(bone.name));
        hasArm1 |= spoken.back().base == "arm1";
        hasLeg1 |= spoken.back().base == "leg1";
        hasThigh |= spoken.back().base == "thigh";
    }
    std::vector<Role> out(bones.size());
    for (size_t i = 0; i < bones.size(); ++i) {
        const std::string& base = spoken[i].base;
        const Side side = spoken[i].side;
        Part part = Part::None;
        if (side != Side::None) {
            // "L Arm" is the clavicle only beside an "Arm1", and "L Leg" the thigh unless a "Thigh" holds that place.
            if (base == "clavicle" || (base == "arm" && hasArm1)) part = Part::Clavicle;
            else if (base == "upperarm" || base == "arm1" || (base == "arm" && !hasArm1)) part = Part::UpperArm;
            else if (base == "forearm" || base == "arm2") part = Part::Forearm;
            else if (base == "hand") part = Part::Hand;
            else if (base == "thigh" || (base == "leg" && (hasLeg1 || !hasThigh))) part = Part::Thigh;
            else if (base == "calf" || base == "leg1") part = Part::Calf;
            else if (base == "foot") part = Part::Foot;
            else if (Numbered(base, "finger")) part = Part::Finger;
            else if (Numbered(base, "toe")) part = Part::Toe;
        } else {
            if (base == "pelvis" || base == "hips") part = Part::Pelvis;
            else if (Numbered(base, "spine")) part = Part::Spine;
            else if (base == "neck") part = Part::Neck;
            else if (base == "head") part = Part::Head;
        }
        if (part != Part::None) out[i] = {part, side};
    }
    return out;
}

}  // namespace coop::skin_convert
