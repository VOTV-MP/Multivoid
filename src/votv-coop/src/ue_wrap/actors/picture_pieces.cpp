// ue_wrap/actors/picture_pieces.cpp -- see ue_wrap/actors/picture_pieces.h.

#include "ue_wrap/actors/picture_pieces.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstring>

namespace ue_wrap::picture_pieces {
namespace {

namespace R  = reflection;
namespace OI = object_index;
using main_gamemode_pictures::List;

// The paint functions' rows: the fingerprint table's, and what a script_gate watch on the piece registers.
UE_FACT_FN(kRowPoster, "custom_picture", L"poster_C", L"setPoster", Declared);
UE_FACT_FN(kRowHeldPoster, "custom_picture", L"prop_poster_C", L"settex", Declared);
UE_FACT_FN(kRowRug, "custom_picture", L"rug_C", L"setSkin", Declared);
UE_FACT_FN(kRowHeldRug, "custom_picture", L"prop_rug_c_C", L"setSkin", Declared);
UE_FACT_FN(kRowFlag, "custom_picture", L"prop_flag_C", L"setTex", Declared);
UE_FACT_FN(kRowFrame, "custom_picture", L"prop_picture_h_C", L"upd", Declared);

struct Def {
    const wchar_t* cls;
    const wchar_t* paint;
    const facts::Function* row;
    List list;                 // the kind's list; a frame's is chosen by `dim`
    bool hasCustom;            // the kind has a per-instance flag
    R::InstanceOffset filename;
    R::BoolOffset custom;
    void* base;                // the class object, found by name
};

Def g_defs[kPieceCount] = {
    {L"poster_C", L"setPoster", &kRowPoster, List::Posters, true, R::InstanceOffset(L"filename"),
     R::BoolOffset(L"Custom"), nullptr},
    {L"prop_poster_C", L"settex", &kRowHeldPoster, List::Posters, true, R::InstanceOffset(L"filename"),
     R::BoolOffset(L"custom"), nullptr},
    {L"rug_C", L"setSkin", &kRowRug, List::Rugs, true, R::InstanceOffset(L"filename"), R::BoolOffset(L"custom"),
     nullptr},
    {L"prop_rug_c_C", L"setSkin", &kRowHeldRug, List::Rugs, true, R::InstanceOffset(L"filename"),
     R::BoolOffset(L"custom"), nullptr},
    {L"prop_flag_C", L"setTex", &kRowFlag, List::Flags, false, R::InstanceOffset(L"filename"), R::BoolOffset(L"custom"),
     nullptr},
    {L"prop_picture_h_C", L"upd", &kRowFrame, List::PicsH, false, R::InstanceOffset(L"filename"),
     R::BoolOffset(L"custom"), nullptr},
};

R::InstanceOffset g_dim(L"dim");

Def* DefOf(Piece piece) {
    const size_t i = static_cast<size_t>(piece);
    return i < kPieceCount ? &g_defs[i] : nullptr;
}

// The class objects, looked up again when the index's class set or its unlisting moves (a class a world change replaced).
void RefreshBases() {
    static uint64_t s_set = ~0ull, s_unlist = ~0ull;
    const uint64_t set = OI::ClassSetVersion(), unlist = OI::ClassUnlistVersion();
    if (set == s_set && unlist == s_unlist) return;
    s_set = set;
    s_unlist = unlist;
    for (Def& d : g_defs) d.base = OI::ClassByName(d.cls);
}

}  // namespace

const facts::Function& PaintRow(Piece piece) {
    const Def* const d = DefOf(piece);
    return d ? *d->row : kRowPoster;
}

bool PieceOf(void* obj, Piece& out) {
    if (!obj || !R::IsLive(obj)) return false;
    return PieceOfClass(R::ClassOf(obj), out);
}

bool PieceOfClass(void* cls, Piece& out) {
    if (!cls) return false;
    RefreshBases();
    for (size_t i = 0; i < kPieceCount; ++i) {
        if (g_defs[i].base && R::IsDescendantOfAny(cls, &g_defs[i].base, 1)) {
            out = static_cast<Piece>(i);
            return true;
        }
    }
    return false;
}

bool ReadFilename(void* obj, R::FName& out) {
    Piece piece = Piece::Poster;
    if (!PieceOf(obj, piece)) return false;
    const int32_t off = g_defs[static_cast<size_t>(piece)].filename.Of(obj);
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

bool WriteFilename(void* obj, R::FName name) {
    Piece piece = Piece::Poster;
    if (!PieceOf(obj, piece)) return false;
    const int32_t off = g_defs[static_cast<size_t>(piece)].filename.Of(obj);
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &name, sizeof(name));
    return true;
}

bool ListOf(void* obj, Piece piece, List& out) {
    Def* const d = DefOf(piece);
    if (!d || !obj || !R::IsLive(obj)) return false;
    if (piece != Piece::Frame) {
        out = d->list;
        return true;
    }
    const int32_t off = g_dim.Of(obj);
    if (off < 0) return false;
    int32_t dim = -1;
    std::memcpy(&dim, static_cast<const uint8_t*>(obj) + off, sizeof(dim));
    if (dim < 0 || dim > 3) return false;
    out = static_cast<List>(static_cast<uint8_t>(List::PicsH) + dim);
    return true;
}

bool TakesCustom(void* obj, Piece piece) {
    Def* const d = DefOf(piece);
    if (!d || !obj || !R::IsLive(obj)) return false;
    if (!d->hasCustom) return true;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!d->custom.Of(obj, off, mask)) return false;
    return (*(static_cast<const uint8_t*>(obj) + off) & mask) != 0;
}

bool Paint(void* obj, Piece piece) {
    const Def* const d = DefOf(piece);
    if (!d || !obj || !R::IsLive(obj)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), d->paint);
    ParamFrame f(fn);
    return fn && f.valid() && Call(obj, f);
}

namespace {

// A live object held in a property of `obj`, or null.
void* ObjectField(void* obj, const wchar_t* name) {
    if (!obj) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    void* p = nullptr;
    if (off < 0) return nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(obj) + off, sizeof(p));
    return p && R::IsLive(p) ? p : nullptr;
}

// The piece's dynamic material (the field's offset is looked up once per class), or null.
void* DynMatOf(void* obj) {
    static R::InstanceOffset s_dynmat(L"dynmat");
    const int32_t off = s_dynmat.Of(obj);
    void* mat = nullptr;
    if (off >= 0) std::memcpy(&mat, static_cast<const uint8_t*>(obj) + off, sizeof(mat));
    return mat && R::IsLive(mat) ? mat : nullptr;
}

// The material's texture parameter's name: an FName is process-stable, so it is kept once a conversion has made one. A zero
// result (the conversion failed) is not kept and is asked again on the next call; the callers refuse a zero name.
R::FName TexName() {
    static R::FName s_tex{};
    if (s_tex.ComparisonIndex == 0 && fname_utils::Resolved()) s_tex = fname_utils::StringToFName(L"tex");
    return s_tex;
}

}  // namespace

bool WriteTexture(void* obj, void* texture) {
    Piece piece = Piece::Poster;
    if (!PieceOf(obj, piece)) return false;
    void* const mat = DynMatOf(obj);
    void* const fn = mat ? R::FindDispatchFunctionCached(R::ClassOf(mat), L"SetTextureParameterValue") : nullptr;
    if (!fn || !fname_utils::Resolved()) return false;
    ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"ParameterName") < 0 || f.ParamOffset(L"Value") < 0) return false;
    const R::FName name = TexName();
    if (name.ComparisonIndex == 0) return false;
    f.Set<R::FName>(L"ParameterName", name);
    f.Set<void*>(L"Value", texture);
    return Call(mat, f);
}

bool ReadTexture(void* obj, void*& texture) {
    texture = nullptr;
    Piece piece = Piece::Poster;
    if (!PieceOf(obj, piece)) return false;
    // The offset and the function are looked up once per class, as the paint's are (R::InstanceOffset, FindDispatchFunctionCached).
    void* const mat = DynMatOf(obj);
    if (!mat) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(mat), L"K2_GetTextureParameterValue");
    if (!fn || !fname_utils::Resolved()) return false;
    ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"ParameterName") < 0 || f.ParamOffset(L"ReturnValue") < 0) return false;
    const R::FName name = TexName();
    if (name.ComparisonIndex == 0) return false;
    f.Set<R::FName>(L"ParameterName", name);
    if (!Call(mat, f)) return false;
    texture = f.Get<void*>(L"ReturnValue");
    return true;
}

bool DefaultTexture(void* obj, void*& texture) {
    texture = nullptr;
    Piece piece = Piece::Poster;
    if (!PieceOf(obj, piece)) return false;
    void* const parent = ObjectField(ObjectField(obj, L"dynmat"), L"Parent");
    void* const library = R::FindClassDefaultObject(L"KismetMaterialLibrary");
    void* const libraryClass = R::FindClass(L"KismetMaterialLibrary");
    void* const create = libraryClass ? R::FindFunction(libraryClass, L"CreateDynamicMaterialInstance") : nullptr;
    void* const midClass = R::FindClass(L"MaterialInstanceDynamic");
    void* const read = midClass ? R::FindFunction(midClass, L"K2_GetTextureParameterValue") : nullptr;
    if (!parent || !library || !create || !read || !fname_utils::Resolved()) return false;
    ParamFrame make(create);
    if (!make.valid() || make.ParamOffset(L"Parent") < 0 || make.ParamOffset(L"ReturnValue") < 0) return false;
    if (make.ParamOffset(L"WorldContextObject") >= 0) make.Set<void*>(L"WorldContextObject", obj);
    make.Set<void*>(L"Parent", parent);
    if (!Call(library, make)) return false;
    void* const fresh = make.Get<void*>(L"ReturnValue");
    if (!fresh) return false;
    ParamFrame get(read);
    if (!get.valid() || get.ParamOffset(L"ParameterName") < 0 || get.ParamOffset(L"ReturnValue") < 0) return false;
    get.Set<R::FName>(L"ParameterName", fname_utils::StringToFName(L"tex"));
    if (!Call(fresh, get)) return false;
    texture = get.Get<void*>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::picture_pieces
