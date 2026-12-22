// harness/screenshot.h -- in-mod screenshot hotkey (dev/testing aid).
//
// Captures the game window to a PNG via Windows GDI (PrintWindow), with NO
// in-game toast and NO focus theft -- unlike the engine's HighResShot, which
// pops a "screenshot saved" notification that distracts a human tester. Saves
// to a coop-screenshots/ folder next to the mod DLL (the game's Win64 dir).
//
// This is tooling, not engine-wrap or coop state (principle 7): it touches only
// Win32/GDI, never the engine.

#pragma once

#include <cstdint>
#include <vector>

namespace harness::screenshot {

// Start a background thread that watches for the F12 key and, on each press while a window of the game is in front,
// saves a screenshot. Idempotent. Runs for the process lifetime.
void StartHotkeyWatcher();

// Capture the game window to coop-screenshots/coop-<timestamp>-<label>.png NOW
// (programmatic; no key press). Pure Win32/GDI -- callable from any thread.
// Returns true on success. This is the API the harness uses for autonomous shots.
bool Capture(const wchar_t* label);

// The same capture into coop-screenshots/<fileName>, a fixed name that a later capture of the same
// name replaces: for a proof that names its picture (a drill's one picture per screen). `fileName`
// is a bare file name, with its extension.
bool CaptureNamed(const wchar_t* fileName);

// The same picture of the client area in memory, top row first, a 0x00RRGGBB word a pixel: for a drill that compares
// two. False without a window or a frame. Any thread.
bool CapturePixels(std::vector<uint32_t>& pixels, int& width, int& height);

}  // namespace harness::screenshot
