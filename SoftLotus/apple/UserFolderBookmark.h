#pragma once

#include "../PresetFiles.h"

namespace softlotus::presets
{
inline constexpr auto reselectUserFolder =
    "Cannot access the user presets. Choose the User folder again or use the default folder.";

inline fs::path userDirectory (fs::path path)
{
    if (path.filename().empty()) path = path.parent_path();
    if (!path.is_absolute() || path.filename() != "User" || !fs::is_directory (fs::symlink_status (path)))
        throw std::runtime_error ("Choose the User folder inside Soft Lotus/Presets.");
    return path;
}

inline fs::path selectedUserDirectory (fs::path path)
{
    // Even when the user selects Presets, only bookmark its User directory.
    path = path.lexically_normal();
    if (path.filename().empty()) path = path.parent_path();
    if (path.filename() == "Presets") path /= "User";
    return userDirectory (path);
}

// Store the opaque grant beside the sandbox's Factory and User folders.
// Only an absent bookmark means the user wants local storage.
class UserFolderBookmark
{
public:
    explicit UserFolderBookmark (const fs::path& root) : file (root / "UserFolder.bookmark") {}

    // The app and every AU host share this sandbox. Claim the invitation
    // before presenting it so dismissal and cancellation also count.
    bool claimSharingOffer() const
    {
        const auto marker = file.parent_path() / "UserFolder.offered";
        if (fs::exists (marker)) return false;
        const LibraryWriteLock lock (file.parent_path());
        if (fs::exists (marker)) return false;
        const bool configured = fs::exists (fs::symlink_status (file));
        writeFile (marker, "1", false);
        return !configured;
    }

    std::string read() const
    {
        const auto status = fs::symlink_status (file);
        if (!fs::exists (status)) return {};
        if (!fs::is_regular_file (status)) throw std::runtime_error (reselectUserFolder);
        const auto size = fs::file_size (file);
        if (!size || size > limit) throw std::runtime_error (reselectUserFolder);
        std::ifstream in (file, std::ios::binary);
        std::string bytes (size, '\0');
        if (!in.read (bytes.data(), size) || in.peek() != std::char_traits<char>::eof())
            throw std::runtime_error (reselectUserFolder);
        return bytes;
    }

    void save (std::string_view bytes, std::string_view previous = {}) const
    {
        if (bytes.empty() || bytes.size() > limit) throw std::runtime_error (reselectUserFolder);
        const LibraryWriteLock lock (file.parent_path());
        // A stale grant must never replace another instance's choice or reset.
        if (previous.empty() || read() == previous) writeFile (file, bytes, true);
    }

    void reset() const
    {
        const LibraryWriteLock lock (file.parent_path());
        fs::remove (file);
    }

private:
    static constexpr size_t limit = 1024 * 1024;
    fs::path file;
};
}
