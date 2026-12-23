// coop/dev/model_import_fixtures.h (the src tree, private) -- the files the model import probe writes, all under
// <mod data>\dev\import_probe, and their removal by the names written. Nothing outside coop/dev includes it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::model_import_probe::fixtures {

// The probe's own folder, back slashes, none at the end. Empty when the mod has no data folder.
std::wstring Root();

// Writes `bytes` at `path` (under Root), making the folders it lacks; a path past the Win32 limit is written too. The
// file and each folder made are remembered. False when a step failed (GetLastError in `error`).
bool Put(const std::wstring& path, const std::string& bytes, unsigned long* error);

// Removes the files Put wrote and then the folders it made that are empty. The count of files gone; `left` receives the
// count that would not go.
size_t RemoveAll(size_t* left);

// A cube of half extent `half` cm standing on z=0, 12 triangles with normals and UVs. `head` goes before the vertices,
// `first` before the first six faces and `second` before the last six (each may be empty).
std::string CubeObj(float half, const std::string& head, const std::string& first, const std::string& second);
// A grid of `n` x `n` quads (2 n n triangles) 100 cm a side with a bump (a flat one has no convex hull).
std::string GridObj(int n, const std::string& head);
// A `side` x `side` RGB picture of noise over a gradient as PNG bytes. Empty when the encoder fails.
std::string Png(int side, uint32_t seed);

}  // namespace coop::dev::model_import_probe::fixtures
