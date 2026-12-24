// coop/props/printer_models.h -- what this machine's copy of a 3D printer model is, for VOTV-MP/Multivoid#49.
//
// The game's printer and a printed object both read a model from the player's own disc: the folder
// <asset folder>\meshes\printer\<name>, its <name>.obj and whatever textures and settings sit beside it, where the asset
// folder is mainGamemode_C's `assetFolder` or, when that is empty, %LOCALAPPDATA%\VotV\Assets (lib_C's
// GetAssetFolder). A printed object shared between players is only the same object if every player's folder is the same,
// so a model is named here by a hash of its whole folder: each file's path inside it and its bytes. Game thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::printer_models {

// The hash of the model folder `name` on this machine, never 0; 0 when the folder or its <name>.obj is missing or the name
// is not a plain folder name. Hashed again only when the listing of the folder (each file's path, size and change time,
// subfolders included, its `icon.png` apart) moved since the last call: a call is one listing and reads no file; the first
// hash reads the model's files on the game thread, bounded by one folder.
uint64_t ModelHash(const std::wstring& name);

// The reads of model folders on this machine since the process began: each listing ModelHash made. A host with no
// guest makes none. Game thread.
uint64_t FoldersRead();

// The folder <asset folder>\meshes\printer\<name> on this machine, "" when the name is not plain or there is no asset
// folder; it need not stand.
std::filesystem::path ModelDir(const std::wstring& name);

// Whether the folder <asset folder>\meshes\printer\<name> holds <name>.obj on this machine: what the game's selectMesh
// needs to load a model. Reads no bytes; unaffected by the dev knob that fakes a hash.
bool HasModel(const std::wstring& name);

// Whether `name` can name a model folder: 1 to 95 UTF-8 bytes, no path separator, no "..", no control character.
bool IsPlainName(const std::wstring& name);

// UTF-8 and back, for the wire's name bytes.
std::string ToUtf8(const std::wstring& w);
std::wstring FromUtf8(const char* s, size_t len);

}  // namespace coop::printer_models
