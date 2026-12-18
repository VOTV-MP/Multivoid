// ue_wrap/desk/desk_signal_io.cpp -- the console desk's signal-catch consume surface and its simulation outputs: the coordinate
// signal, the catch reset, the download row and progress, the parameter slots the script gate hands over, and the sim vector.
// Split from console_desk.cpp; the offsets and verbs are the desk class's own (console_desk_detail.h). See
// ue_wrap/desk/console_desk.h.

#include "ue_wrap/desk/console_desk.h"

#include "console_desk_detail.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <string>

namespace ue_wrap::console_desk {

using namespace detail;

namespace R = ue_wrap::reflection;

// The signal-catch consume surface. The signal-spawn struct's member offsets come from the
// struct dump (GUID-mangled member names, so the dump offsets are authoritative); the desk's
// coordinate signal is the same struct.
constexpr int32_t kSig_coordinates = 0x00;  // FVector
constexpr int32_t kSig_type        = 0x0C;  // int32
constexpr int32_t kSig_strength    = 0x10;  // float
constexpr int32_t kSig_frequency   = 0x14;  // float
constexpr int32_t kSig_freqSpread  = 0x18;  // float
constexpr int32_t kSig_polarity    = 0x1C;  // float
constexpr int32_t kSig_polSpread   = 0x20;  // float
constexpr int32_t kSig_objectName  = 0x24;  // FName (8)

// The signal-catch consume surface.

namespace {

uint8_t* CoordSignalPtr() {
    void* d = Instance();
    if (!d || g_offCoordSignalData < 0) return nullptr;
    return reinterpret_cast<uint8_t*>(d) + g_offCoordSignalData;
}

template <class T>
T SigRead(const uint8_t* base, int32_t off) {
    T v; std::memcpy(&v, base + off, sizeof(T)); return v;
}
template <class T>
void SigWrite(uint8_t* base, int32_t off, const T& v) {
    std::memcpy(base + off, &v, sizeof(T));
}

}  // namespace

bool ReadCoordSignal(CoordSignal& out) { return ReadSignalAt(CoordSignalPtr(), out); }

bool ReadSignalAt(const void* data, CoordSignal& out) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    if (!p) return false;
    out.x = SigRead<float>(p, kSig_coordinates + 0);
    out.y = SigRead<float>(p, kSig_coordinates + 4);
    out.z = SigRead<float>(p, kSig_coordinates + 8);
    out.type = SigRead<int32_t>(p, kSig_type);
    out.strength = SigRead<float>(p, kSig_strength);
    out.frequency = SigRead<float>(p, kSig_frequency);
    out.frequencySpread = SigRead<float>(p, kSig_freqSpread);
    out.polarity = SigRead<float>(p, kSig_polarity);
    out.polaritySpread = SigRead<float>(p, kSig_polSpread);
    out.objectName = R::ToString(SigRead<R::FName>(p, kSig_objectName));
    return true;
}

bool WriteCoordSignal(const CoordSignal& in) {
    uint8_t* p = CoordSignalPtr();
    if (!p) return false;
    SigWrite<float>(p, kSig_coordinates + 0, in.x);
    SigWrite<float>(p, kSig_coordinates + 4, in.y);
    SigWrite<float>(p, kSig_coordinates + 8, in.z);
    SigWrite<int32_t>(p, kSig_type, in.type);
    SigWrite<float>(p, kSig_strength, in.strength);
    SigWrite<float>(p, kSig_frequency, in.frequency);
    SigWrite<float>(p, kSig_freqSpread, in.frequencySpread);
    SigWrite<float>(p, kSig_polarity, in.polarity);
    SigWrite<float>(p, kSig_polSpread, in.polaritySpread);
    SigWrite<R::FName>(p, kSig_objectName,
                       ue_wrap::fname_utils::StringToFName(in.objectName));
    return true;
}

bool WriteCatchReset() {
    void* d = Instance();
    if (!d || g_offDLRow < 0 || g_offDLData < 0 || g_offRowSignalName < 0 || g_offRowMesh < 0 ||
        g_offRowDisplayName < 0 || g_offRowRing < 0 || g_offRowAsActor < 0 || g_offRowType < 0 ||
        g_offRowFreq < 0 || g_offRowQual < 0)
        return false;
    for (int32_t off : g_offRowRot)
        if (off < 0) return false;
    auto* row = reinterpret_cast<uint8_t*>(d) + g_offDLRow;
    // The text first: the one member a failure can leave unwritten, before any other changes. A raw overwrite: the
    // reference the old text held is never released (the objects table's own keeps that text alive), and the minted
    // text's leaks as MintFText says -- one of each per catch.
    if (!ue_wrap::ftext_utils::MintFText(L"none", row + g_offRowDisplayName)) return false;
    SigWrite<R::FName>(row, g_offRowSignalName, R::FName{0, 0});
    SigWrite<void*>(row, g_offRowMesh, nullptr);
    SigWrite<void*>(row, g_offRowRing, nullptr);
    SigWrite<void*>(row, g_offRowAsActor, nullptr);
    // The literal's rotators (pitch, yaw, roll): the second one is (0, 10, 0).
    for (int i = 0; i < 4; ++i) {
        SigWrite<float>(row, g_offRowRot[i] + 0, 0.f);
        SigWrite<float>(row, g_offRowRot[i] + 4, i == 1 ? 10.f : 0.f);
        SigWrite<float>(row, g_offRowRot[i] + 8, 0.f);
    }
    SigWrite<uint8_t>(row, g_offRowType, 0);
    SigWrite<uint8_t>(row, g_offRowFreq, 0);
    SigWrite<uint8_t>(row, g_offRowQual, 0);
    return ue_wrap::signal_dynamic::WriteStructLive(reinterpret_cast<uint8_t*>(d) + g_offDLData,
                                                    ue_wrap::signal_dynamic::Row{});
}

bool ArmDownloadFromSignal(float decoded, int32_t polarity) {
    void* d = Instance();
    if (!d || !g_formDownloadFn) return false;
    ue_wrap::ParamFrame f(g_formDownloadFn);
    if (!f.valid()) return false;
    f.Set<float>(L"decoded", decoded);
    f.Set<int32_t>(L"polarity", polarity);
    return ue_wrap::Call(d, f);
}

bool ReadDownloadProgress(float& decoded, int32_t& polarity) {
    void* d = Instance();
    if (!d || g_offDLData < 0) return false;
    auto* dld = reinterpret_cast<uint8_t*>(d) + g_offDLData;
    // The dynamic signal-data member offsets (ue_wrap/desk/signal_dynamic.h).
    decoded = SigRead<float>(dld, ue_wrap::signal_dynamic::kOff_decoded);
    polarity = SigRead<int32_t>(dld, ue_wrap::signal_dynamic::kOff_polarity);
    return true;
}

bool ReadDLSignalKey(uint64_t& out) {
    void* d = Instance();
    if (!d || g_offDLData < 0) return false;
    auto* dld = reinterpret_cast<uint8_t*>(d) + g_offDLData;
    out = SigRead<uint64_t>(dld, ue_wrap::signal_dynamic::kOff_signal);
    return true;
}

namespace {

// One function's parameter offsets, looked up once per function pointer the gate hands over.
struct ParamSlots {
    void*   fn = nullptr;
    int32_t a = -1, b = -1;
};

bool WriteAt(uint8_t* locals, int32_t off, const void* v) {
    if (!locals || off < 0) return false;
    std::memcpy(locals + off, v, 4);
    return true;
}

}  // namespace

bool WriteFormDownloadArgs(void* function, uint8_t* locals, float decoded, int32_t polarity) {
    static ParamSlots s;
    if (function != s.fn) {
        s.fn = function;
        s.a = function ? R::FindParamOffset(function, L"decoded") : -1;
        s.b = function ? R::FindParamOffset(function, L"polarity") : -1;
    }
    if (!locals || s.a < 0 || s.b < 0) return false;
    return WriteAt(locals, s.a, &decoded) && WriteAt(locals, s.b, &polarity);
}

bool WriteInitDownloadPolarity(void* function, uint8_t* locals, int32_t polarity) {
    static ParamSlots s;
    if (function != s.fn) {
        s.fn = function;
        s.a = function ? R::FindParamOffset(function, L"polarity") : -1;
    }
    return WriteAt(locals, s.a, &polarity);
}

std::wstring ReadCoordLogWrite(void* function, const uint8_t* locals) {
    static ParamSlots s;
    if (function != s.fn) {
        s.fn = function;
        s.a = function ? R::FindParamOffset(function, L"B") : -1;
    }
    if (!locals || s.a < 0) return std::wstring();
    return ue_wrap::field_io::ReadFStringAt(locals, s.a);
}

bool ReadDownloadRow(ue_wrap::signal_dynamic::Row& out) {
    void* d = Instance();
    if (!d || g_offDLData < 0) return false;
    return ue_wrap::signal_dynamic::ReadStruct(reinterpret_cast<uint8_t*>(d) + g_offDLData, out);
}

bool CallDeleteActiveSignal() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), L"deleteActiveSignal") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(gm, f);
}

bool DownloadMeshValid() {
    void* d = Instance();
    if (!d || g_offDLRow < 0 || g_offRowMesh < 0) return false;
    void* mesh = SigRead<void*>(reinterpret_cast<uint8_t*>(d) + g_offDLRow, g_offRowMesh);
    return mesh != nullptr && R::IsLive(mesh);
}

bool ReadSimOutputs(SimOutputs& out) {
    void* d = Instance();
    if (!d || !g_coreResolved || g_offDLFrData < 0 || g_offDLPoData < 0 || g_offDLData < 0)
        return false;
    out.poOffset  = *OffPtr<float>(d, g_offDlPoFilterOffset);
    out.frOffset  = *OffPtr<float>(d, g_offDlFrFilterOffset);
    out.rate      = *OffPtr<float>(d, g_offDlDownloading);
    out.resDetec  = *OffPtr<float>(d, g_offDlResDetecPercent);
    // The coordinate cooldown is not part of the sim vector; the desk input sync owns it.
    out.frData = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLFrData);
    out.poData = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLPoData);
    auto* dld = reinterpret_cast<uint8_t*>(d) + g_offDLData;
    out.decoded = SigRead<float>(dld, ue_wrap::signal_dynamic::kOff_decoded);
    return true;
}

bool WriteSimOutputs(const SimOutputs& in) {
    void* d = Instance();
    if (!d || !g_coreResolved || g_offDLFrData < 0 || g_offDLPoData < 0 || g_offDLData < 0)
        return false;
    *OffPtr<float>(d, g_offDlPoFilterOffset) = in.poOffset;
    *OffPtr<float>(d, g_offDlFrFilterOffset) = in.frOffset;
    *OffPtr<float>(d, g_offDlDownloading) = in.rate;
    *OffPtr<float>(d, g_offDlResDetecPercent) = in.resDetec;
    // The coordinate cooldown is not written here: a 10 Hz overwrite erased a client presser's
    // charge. The desk input sync owns it.
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLFrData) = in.frData;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLPoData) = in.poData;
    auto* dld = reinterpret_cast<uint8_t*>(d) + g_offDLData;
    *reinterpret_cast<float*>(dld + ue_wrap::signal_dynamic::kOff_decoded) = in.decoded;
    // The widget's own tick paints every field above, and the refresh chain paints none of them.
    // The pulse that used to run that chain here is deleted, not conditioned -- see the chain's
    // comment for what it was doing to the player instead. The write is not a crossing's apply:
    // the needle's crossing and canDL run their painters from the host's edges (desk_sim_sync).
    return true;
}

}  // namespace ue_wrap::console_desk
