#pragma once

#include "PresetText.h"
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#if defined(_WIN32)
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <sys/file.h>
#include <unistd.h>
#endif
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace softlotus::presets
{
namespace fs = std::filesystem;

inline fs::path utf8Path (std::string_view text)
{
    return fs::path (std::u8string (text.begin(), text.end()));
}

inline std::string readXML (const fs::path& file)
{
    const std::runtime_error invalid ("Invalid or unsupported Soft Lotus preset.");
    if (!fs::is_regular_file (file)) throw invalid;
    checkXMLSize (fs::file_size (file));
    std::ifstream in (file, std::ios::binary);
    std::string xml (xmlByteLimit + 1, 0);
    in.read (xml.data(), xml.size());
    xml.resize (in.gcount());
    checkXMLSize (xml.size()); // The file may have changed between stat and read.
    if (!in.eof()) throw invalid;
    return xml;
}

inline constexpr auto nameTaken = "This name is already taken. Choose another name.";

// Publish a staged file without overwriting a concurrent Save As. Native
// exclusive rename also works on volumes without hard-link support.
inline void publishNew (const fs::path& temp, const fs::path& file)
{
#if defined(_WIN32)
    if (_wrename (temp.c_str(), file.c_str()) == 0) return;
#elif defined(__APPLE__)
    if (renamex_np (temp.c_str(), file.c_str(), RENAME_EXCL) == 0) return;
#elif defined(__linux__) && defined(RENAME_NOREPLACE)
    if (renameat2 (AT_FDCWD, temp.c_str(), AT_FDCWD, file.c_str(), RENAME_NOREPLACE) == 0) return;
#endif
#if defined(_WIN32) || defined(__APPLE__) || (defined(__linux__) && defined(RENAME_NOREPLACE))
    if (errno == EEXIST) throw std::runtime_error (nameTaken);
#endif
    // Older kernels and some network volumes lack exclusive rename.
    std::error_code error;
    fs::create_hard_link (temp, file, error);
    if (error == std::errc::file_exists) throw std::runtime_error (nameTaken);
    if (error) throw fs::filesystem_error ("Cannot publish preset", temp, file, error);
    fs::remove (temp);
}

inline void writeFile (const fs::path& file, std::string_view xml, bool replace)
{
    if (!replace && fs::exists (file)) throw std::runtime_error (nameTaken);
    // Stage beside the destination so an interrupted write leaves the previous file intact.
    auto temp = file;
    temp += "." + std::to_string (std::random_device{}()) + ".tmp";
    try
    {
        std::ofstream out;
        out.exceptions (std::ios::failbit | std::ios::badbit);
        out.open (temp, std::ios::binary);
        out << xml;
        out.close();
        if (replace) fs::rename (temp, file);
        else publishNew (temp, file);
    }
    catch (...)
    {
        std::error_code ignored;
        fs::remove (temp, ignored);
        throw;
    }
}

// Keep user filenames portable even when a preset travels to Windows.
inline bool reservedName (std::string_view name)
{
    auto stem = name.substr (0, name.find ('.'));
    while (stem.ends_with (' ')) stem.remove_suffix (1);
    std::string upper (stem);
    for (auto& c : upper)
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL"
        || upper == "CONIN$" || upper == "CONOUT$") return true;
    if (!upper.starts_with ("COM") && !upper.starts_with ("LPT")) return false;
    const auto number = upper.substr (3);
    return (number.size() == 1 && number[0] >= '1' && number[0] <= '9')
        || number == "\xc2\xb9" || number == "\xc2\xb2" || number == "\xc2\xb3";
}

// Serialize the check and publication across plug-in instances and processes.
// Keep a stable lock file: a preset itself is replaced by rename, and unlinking
// the lock file would let another process lock a different inode.
class LibraryWriteLock
{
    int fd = -1;
public:
    explicit LibraryWriteLock (const fs::path& directory)
    {
        const auto file = directory / ".softlotus.lock";
#if defined(_WIN32)
        if (_wsopen_s (&fd, file.c_str(), _O_CREAT | _O_RDWR | _O_NOINHERIT,
                       _SH_DENYRW, _S_IREAD | _S_IWRITE) == 0) return;
#else
        fd = ::open (file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd >= 0)
        {
            if (::flock (fd, LOCK_EX | LOCK_NB) == 0) return;
            ::close (fd);
        }
#endif
        throw std::runtime_error ("Preset library is busy or unavailable. Try again.");
    }

    LibraryWriteLock (const LibraryWriteLock&) = delete;
    LibraryWriteLock& operator= (const LibraryWriteLock&) = delete;
    ~LibraryWriteLock()
    {
#if defined(_WIN32)
        _close (fd);
#else
        ::close (fd);
#endif
    }
};
}
