// ue_wrap/engine/sound_device_ids.h -- the ids of this machine's sound devices, kept for the game's sound library.
//
// As a world begins, the game asks for the microphones, and its sound library lists the devices through DirectSound. The
// system calls the library once per device and lends it a pointer to the device's id for the length of that call. The
// library keeps the pointer and reads the id once the listing is over, when the system may have given the memory back:
// nearly always it still reads, and now and then the game dies on its audio thread as a world loads.
//
// So the two listing functions of the system's library are detoured, and the callback is handed a copy of the id that
// lives as long as the process: one per distinct id, so listing again takes no more memory. Nothing else of the listing
// changes: the names, the caller's own context, its answer and the null id of the default device pass as they came.
//
// Our own voice code lists devices through miniaudio, which copies the id inside the call.

#pragma once

namespace ue_wrap::sound_device_ids {

// What a drill makes of the listing (coop/dev/sound_device_drill); Off everywhere else. Freed lends each id in a page of
// its own that is given back when the listing returns, which the system is free to do; FreedNoCopy does so without
// handing out our copy, so the game must die on it.
enum class Drill : unsigned char { Off, Freed, FreedNoCopy };

// Detours the listings of the playback and of the recording devices. Once, as early in the boot as the mod may change
// the game. False, with one error line, when a function was not found or not detoured: that listing stays as the system
// ships it. Any thread.
bool Install(Drill drill = Drill::Off);

// The ids kept, and the pages a drill lent for the recording devices and gave back. Any thread.
int Kept();
int RecordingPagesFreed();

}  // namespace ue_wrap::sound_device_ids
