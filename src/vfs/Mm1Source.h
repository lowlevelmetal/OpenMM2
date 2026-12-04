#pragma once

// Midtown Madness 1 data, read from the player's own MM1 disc or
// installation for OpenMM2's MM1 cities (Chicago). Not in MM2.

#include "vfs/Vfs.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace mm2::vfs {

// Where MM1's files appear in the VFS: "mm1/city/chicago.cells" and so on.
inline constexpr std::string_view kMm1Prefix = "mm1/";

// Mounts MM1's CORE.AR (an AngelRes archive, see AresArchive) under
// kMm1Prefix, below every other mount, and UI.AR (menu pictures, city info)
// and AUDIO.AR (sounds) beside it when present. `path` is an MM1 disc image,
// a folder holding CORE.AR (a disc copy or an installation), or CORE.AR
// itself, in which case UI.AR and AUDIO.AR are looked up in its folder.
bool mountMm1Source(Vfs& vfs, const std::filesystem::path& path, std::string* error = nullptr);

} // namespace mm2::vfs
