// harness/screenshot.h -- pictures of the game's window: the screenshot key's and the drills'.
//
// Captures the game window to a PNG via Windows GDI (PrintWindow), with no focus theft and none of the engine's own
// toast -- unlike HighResShot, which pops a "screenshot saved" notification that distracts a human tester. Saves to a
// coop-screenshots/ folder next to the mod DLL (the game's Win64 dir).
//
// This is tooling, not engine-wrap or coop state (principle 7): it touches only
// Win32/GDI, never the engine.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace harness::screenshot {

// The screenshot key's picture (ui/screenshot_key): coop-screenshots/coop-<timestamp>-key.png, taken on a thread that ends
// with it. `done` runs on that thread with whether the file was written and its path from the game's folder. False while one
// is still being taken, or when its thread did not start. Any thread.
bool CaptureInBackground(void (*done)(bool ok, const std::wstring& file));

// Whether `file`, a path from the game's folder as the capture above gave it, is there: for the drill.
bool Exists(const std::wstring& file);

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
