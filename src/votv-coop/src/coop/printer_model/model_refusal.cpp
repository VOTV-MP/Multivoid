// coop/printer_model/model_refusal.cpp -- see coop/printer_model/model_refusal.h.

#include "coop/printer_model/model_refusal.h"

namespace coop::printer_model {

const char* RefusalName(Refusal why) {
    switch (why) {
    case Refusal::None: return "none";
    case Refusal::TooLarge: return "over its bound in bytes";
    case Refusal::BadName: return "a name that cannot be a file name";
    case Refusal::BadNumber: return "not a finite number";
    case Refusal::LineTooLong: return "a line over 64 KiB";
    case Refusal::BadLine: return "a line that does not read";
    case Refusal::OutOfRange: return "a coordinate past 1000 cm";
    case Refusal::BadIndex: return "a face index out of range";
    case Refusal::ShortFace: return "a face of under 3 corners";
    case Refusal::TooManyCorners: return "a face of too many corners";
    case Refusal::TooManyVertices: return "too many vertices";
    case Refusal::TooManyTriangles: return "too many triangles";
    case Refusal::TooManySections: return "too many sections";
    case Refusal::TooManyGroupLines: return "too many o, g and usemtl lines";
    case Refusal::TooManyObjects: return "too many o and g parts";
    case Refusal::TooManyHulls: return "too many UCX_ objects";
    case Refusal::HullVertices: return "too many vertices in a UCX_ object";
    case Refusal::HullTriangles: return "too many triangles in a UCX_ object";
    case Refusal::NoVisibleFace: return "no face outside the UCX_ objects";
    case Refusal::TooManyMaterials: return "too many materials";
    case Refusal::TooManyFilters: return "too many texture filters";
    case Refusal::BadMagic: return "not a model file";
    case Refusal::BadVersion: return "a model file of another version";
    case Refusal::Truncated: return "a length past the bytes that are left";
    case Refusal::TooManyEntries: return "too many entries, or none";
    case Refusal::BadRole: return "an entry of no known role";
    case Refusal::BadOrder: return "an entry out of order or repeated";
    case Refusal::NoObj: return "no obj";
    case Refusal::Trailing: return "bytes after the last entry";
    case Refusal::Bomb: return "a stream inflates past its announced length";
    case Refusal::Short: return "a stream ends before its announced length";
    case Refusal::BadStream: return "a corrupt stream";
    case Refusal::NotCanonical: return "a text that is not as its reader writes it";
    case Refusal::MtlMismatch: return "the mtllib line and the mtl do not go together";
    case Refusal::NotPng: return "not a PNG";
    case Refusal::BadChunk: return "a PNG chunk that does not read";
    case Refusal::BadCrc: return "a PNG chunk with a wrong CRC";
    case Refusal::BadHeader: return "a PNG layout that is not taken";
    case Refusal::BadPalette: return "a PNG palette that does not read";
    case Refusal::BadFilter: return "a scanline filter over 4";
    case Refusal::ImageSize: return "a picture side of 0 or over its bound";
    case Refusal::TooManyPixels: return "too many pixels";
    case Refusal::Memory: return "an allocation failed";
    }
    return "?";
}

}  // namespace coop::printer_model
