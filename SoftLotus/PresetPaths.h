#pragma once

#include "PresetLibrary.h"
#include "UserPresetFolder.h"
#include "IPlugPaths.h"
#include <cstdlib>

namespace softlotus::presets
{
#ifdef SOFTLOTUS_IPAD
fs::path root();
#else
inline std::filesystem::path root()
{
    // Known folders on Windows and macOS need not follow HOME. The host-test
    // launcher supplies a separate, absolute directory for each process.
#if defined(_WIN32)
    const auto* isolated = _wgetenv (L"SOFTLOTUS_TEST_PRESET_ROOT");
#else
    const auto* isolated = std::getenv ("SOFTLOTUS_TEST_PRESET_ROOT");
#endif
    if (isolated && *isolated) return std::filesystem::path (isolated);
    WDL_String path;
    iplug::AppSupportPath (path);
    return utf8Path (path.Get()) / "Soft Lotus" / "Presets";
}
#endif

inline UserFolder userFolder()
{
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
    return macUserFolder (root());
#else
    return { root() / "User" };
#endif
}
}
