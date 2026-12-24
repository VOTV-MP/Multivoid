// coop/printer_model/model_refusal.h -- why the bytes of a printer model were refused. A file is refused whole, never
// repaired: every reader of coop/printer_model answers with the first rule broken. Pure: no engine object, any thread.

#pragma once

#include <cstdint>

namespace coop::printer_model {

enum class Refusal : uint8_t {
    None,
    // any part
    TooLarge,           // over its bound in bytes
    BadName,
    BadNumber,          // not a number, or not one a float holds
    // the obj
    LineTooLong,
    BadLine,            // a line the reader takes whose values are missing or of no known form
    OutOfRange,         // a coordinate past 1000 cm
    BadIndex,
    ShortFace,          // under 3 corners
    TooManyCorners,     // of one face
    TooManyVertices,    // v, vt or vn
    TooManyTriangles,
    TooManySections,
    TooManyGroupLines,  // o, g and usemtl lines
    TooManyObjects,     // o and g lines with faces after them, UCX_ ones apart
    TooManyHulls,       // UCX_ objects
    HullVertices,       // of one UCX_ object
    HullTriangles,      // of one UCX_ object
    NoVisibleFace,      // no face outside the UCX_ objects
    // the mtl and the cfg
    TooManyMaterials,
    TooManyFilters,
    // the model file
    BadMagic,
    BadVersion,
    Truncated,          // a length past the bytes that are left
    TooManyEntries,
    BadRole,
    BadOrder,           // an entry out of order or repeated
    NoObj,
    Trailing,           // bytes after the last entry
    Bomb,               // a stream inflates past the length announced
    Short,              // a stream ends before the length announced
    BadStream,          // a corrupt stream, a wrong check sum, or input left over
    NotCanonical,       // a text entry is not the text its reader writes
    MtlMismatch,        // the obj's mtllib line and the mtl entry do not go together
    // pictures
    NotPng,
    BadChunk,
    BadCrc,
    BadHeader,          // a layout the reader does not take
    BadPalette,
    BadFilter,
    ImageSize,          // a side of 0 or over its bound
    TooManyPixels,      // of all the textures of one model
    Memory,             // an allocation failed
};

// A short phrase for each value, for a log line.
const char* RefusalName(Refusal why);

}  // namespace coop::printer_model
