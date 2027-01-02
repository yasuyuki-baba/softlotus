#pragma once

#include "../UserPresetFolder.h"

namespace softlotus::presets
{
inline constexpr auto reselectUserFolder =
    "Cannot access the user presets. Choose the User folder again from the preset menu.";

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

// Store the folder choice beside the sandbox's Factory and User folders.
class UserFolderBookmark
{
public:
    explicit UserFolderBookmark (const fs::path& root) : file (root / "UserFolder.bookmark") {}

    // An empty selection disables the library even if the sandbox contains XML.
    // An explicitly selected local folder needs no security-scoped access.
    template<class Resolve> UserFolder open (Resolve resolve) const
    {
        const auto bytes = read();
        if (bytes.empty()) return {};
        if (bytes == localChoice) return { userDirectory (file.parent_path() / "User") };
        return resolve (bytes);
    }

    bool selectLocal (const fs::path& directory) const
    {
        const auto local = file.parent_path() / "User";
        std::error_code error;
        if (!fs::equivalent (directory, local, error)) return false;
        saveVerified (userDirectory (local), localChoice);
        return true;
    }

    // A failed switch must leave the current choice intact.
    void saveVerified (const fs::path& directory, std::string_view bytes) const
    {
        const fs::directory_iterator readable (directory);
        const LibraryWriteLock writable (directory);
        save (bytes);
    }

    // Claim the first picker before showing it so cancellation and editor
    // closure count across the standalone app and all AU hosts.
    bool claimInitialPicker() const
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
    static constexpr std::string_view localChoice = "SoftLotus.LocalUserFolder";
    static constexpr size_t limit = 1024 * 1024;
    fs::path file;
};
}
