#pragma once

#include "PresetFiles.h"
#include <memory>

namespace softlotus::presets
{
// Keep the access grant alive for the whole file operation, including exceptions.
struct UserFolder
{
    fs::path directory;
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
    std::shared_ptr<class MacPresetAccess> access {};
#endif

    bool selected() const { return !directory.empty(); }

    void requireSameDirectory (const fs::path& listed) const
    {
        if (!selected())
            throw std::runtime_error ("Choose a user preset folder from the preset menu first.");
        if (directory != listed)
            throw std::runtime_error ("The user preset folder changed. Reopen the preset menu.");
    }
};

#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
UserFolder macUserFolder (const fs::path& root);
void promptForUserFolder (void* editor);
void chooseUserFolder (const fs::path& root, const fs::path& selected);
void forgetUserFolder (const fs::path& root);
#endif
}
