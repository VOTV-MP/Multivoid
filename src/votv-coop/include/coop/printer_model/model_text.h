// coop/printer_model/model_text.h -- the obj of a printer model: its reader and its canonical writer, one pass.
//
// The canonical text keeps, in their order, the lines v, vt, vn, f, o, g, usemtl, s and the first mtllib (as
// "mtllib m.mtl", or dropped), written again from the values read: numbers as floats, face indices positive, extra values
// of v, vt and vn and every other line gone. The text its reader writes reads back as itself. Bounded in bytes before it
// allocates, linear in the input, never throws. Pure: no engine object, any thread.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::printer_model {

inline constexpr size_t   kObjMaxBytes = 32u << 20;  // the input and the canonical text
inline constexpr size_t   kObjMaxLineBytes = 64u << 10;
inline constexpr float    kObjMaxCoordinateCm = 1000.f;
inline constexpr uint32_t kObjMaxTriangles = 200000;
inline constexpr uint32_t kObjMaxAttributes = 400000;  // of v, of vt and of vn, each
inline constexpr uint32_t kObjMaxSections = 32;        // distinct usemtl names with faces, UCX_ ones too
inline constexpr uint32_t kObjMaxFaceCorners = 1024;
inline constexpr uint32_t kObjMaxObjects = 32;         // o and g lines with faces after them, each counted, UCX_ apart
inline constexpr uint32_t kObjMaxGroupLines = 4096;    // o, g and usemtl lines
inline constexpr uint32_t kObjMaxHulls = 16;           // UCX_: distinct names, and o and g lines with faces after them
inline constexpr uint32_t kObjMaxHullVertices = 256;
inline constexpr uint32_t kObjMaxHullTriangles = 512;

struct ObjText {
    std::string text;            // canonical; empty unless the read answered None
    bool sawMtllib = false;      // the input had a mtllib line
    uint32_t triangles = 0;
    uint32_t sections = 0;       // the distinct usemtl names with faces
    uint32_t hulls = 0;
};

// What the first mtllib line names, trimmed; empty when there is none. A view into `raw`.
std::string_view FirstMtllib(std::string_view raw);

// `keepMtllib`: the file the first mtllib line names is in the model's folder, so that line stays as "mtllib m.mtl".
Refusal ReadObj(std::string_view raw, bool keepMtllib, ObjText& out);

}  // namespace coop::printer_model
