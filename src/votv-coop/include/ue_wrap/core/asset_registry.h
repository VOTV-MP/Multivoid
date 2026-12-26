// ue_wrap/core/asset_registry.h -- the engine's list of assets, reached by reflection.
//
// The asset registry is the engine's index of the assets it holds. Its object comes from the helper library's
// GetAssetRegistry, and its questions are UFunctions of the interface class AssetRegistry. Engine access only. Game thread.

#pragma once

#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <functional>

namespace ue_wrap::asset_registry {

// One asset as the registry lists it. `raw` is the row itself, an FAssetData of RowSize() bytes, valid inside the visit
// only.
struct Row {
    reflection::FName package;
    reflection::FName asset;
    reflection::FName cls;
    const uint8_t* raw = nullptr;
};

// The size of one row; 0 while the row's struct cannot be read.
int32_t RowSize();

// Calls `visit` for every asset on disk under `root`, its subfolders' too when `recursive`. Returns the number of rows, or
// -1 when the registry cannot be reached or read (each cause is said once in the log, naming what is missing, whoever
// asked; a caller says for itself that it was not answered).
int Visit(const wchar_t* root, bool recursive, const std::function<void(const Row&)>& visit);

// Has the registry read the packages under `root` from disk again (ScanPathsSynchronous, rescanning), so that content its
// cooked index does not hold is listed. False when the registry cannot be reached.
bool Scan(const wchar_t* root);

}  // namespace ue_wrap::asset_registry
