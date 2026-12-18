// ue_wrap/desk/console_desk_detail.h -- PRIVATE seam between the translation units of the console desk wrapper: console_desk.cpp
// (the class resolve, the instance, the scalars and the coordinate log), desk_signal_io.cpp (the signal-catch and sim-output
// surface) and desk_effects.cpp (the desk-input apply surface). The offsets and verbs the desk class gave, which all three read.
// Not public API.

#pragma once

#include <cstddef>
#include <cstdint>

namespace ue_wrap::console_desk::detail {

// A typed field dereference with no validity check: every call site is behind its function's resolved gate or an explicit
// offset check.
template <class T>
T* OffPtr(void* obj, int32_t off) {
    return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

// The parameterless screen-refresh verbs WriteScalars runs after the raw writes. ORDER IS THE CONTRACT: slot i is Painter bit i
// (console_desk.h).
struct RefreshSlot { const wchar_t* name; void* fn; };
constexpr size_t kRefreshCount = 10;
constexpr size_t kRefreshCoordCoords = 8;  // kPaintCoordCoords' slot, dispatched alone
constexpr size_t kRefreshRemap = 9;        // kPaintRemap's slot, dispatched alone by RepaintRemap
extern RefreshSlot g_refresh[kRefreshCount];

// Whether the desk class is ready (class_ready): the offsets below are the listing's own, and are dropped when it is unlisted.
bool CoreResolved();

// Game thread only, all of it.
extern int32_t g_offDlPoFilterOffset;   // float
extern int32_t g_offDlFrFilterOffset;   // float
extern int32_t g_offDlDownloading;      // float
extern int32_t g_offDlResDetecPercent;  // float

extern int32_t g_offCoordSignalData;    // desk.coord_signalData (the signal-spawn struct)
extern int32_t g_offDLRow;              // desk.DL_signalDownloadData (struct_signal_data row)
extern int32_t g_offDLData;             // desk.DL_SignalDownloadDLData (Fstruct_signalDataDynamic)
extern int32_t g_offDLFrData;           // desk.DL_frData (needle)
extern int32_t g_offDLPoData;           // desk.DL_poData (needle)
// The signal-data row's member offsets, GUID-mangled and prefix-resolved on the live user-defined struct.
extern int32_t g_offRowSignalName;      // FName
extern int32_t g_offRowMesh;            // UStaticMesh*
extern int32_t g_offRowDisplayName;     // FText
extern int32_t g_offRowRing;            // object pointer
extern int32_t g_offRowAsActor;         // class pointer
extern int32_t g_offRowRot[4];          // FRotator x4
extern int32_t g_offRowType;            // enum byte
extern int32_t g_offRowFreq;            // enum byte
extern int32_t g_offRowQual;            // enum byte
extern void*   g_formDownloadFn;        // formDownload(decoded, polarity)

// The desk-input apply surface.
extern int32_t g_offMaxCooldown;        // coord_maxCooldown (the scan-charge target)
extern int32_t g_offPrecMult;           // DL_precMult (the dishes' average precision, setPrec's)
extern int32_t g_offSignalSound;        // signalSound (UAudioComponent* -- playback volume)
extern void*   g_stopSoundFn;           // desk stopSound()
extern void*   g_playSignalFn;          // desk playSignal (the deck-playback mirror replay)
extern void*   g_spawnDirsFn;           // desk spawnDirs() (the scan arrows)
extern void*   g_setCanvasFn;           // desk setCanvas(visualizerMode), the signal view's draw
extern void*   g_endCanvasFn;           // desk endCanvas(), which closes it

}  // namespace ue_wrap::console_desk::detail
