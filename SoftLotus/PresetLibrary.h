#pragma once

#include "PresetFiles.h"
#include "PresetXML.h"
#include <vector>

namespace softlotus::presets
{
inline UserPreset read (const fs::path& file)
{
    return parseXML (readXML (file));
}

inline void write (const fs::path& file, const UserPreset& preset, bool replace)
{
    writeFile (file, serializeXML (preset), replace);
}

using FactoryBank = std::array<FactoryPreset, factoryPresets.size()>;

// Files from outside the plug-in can have names that cannot be drawn as UTF-8.
inline std::string displayFilename (const fs::path& file)
{
    try
    {
        const auto bytes = file.filename().u8string();
        std::string text (bytes.begin(), bytes.end());
        if (validXMLText (text) && text.find_first_of ("\t\r\n") == text.npos) return text;
    }
    catch (const std::exception&) {}
    return "(invalid filename)";
}

inline std::string issueReason (const std::exception& error)
{
    // Native filesystem messages may include unprintable paths or use a local encoding.
    if (dynamic_cast<const fs::filesystem_error*> (&error) || !validXMLText (error.what()))
        return "Cannot access the preset file. Check its location and permissions.";
    return error.what();
}

// Compare the original factory sources. Ignore only Windows line endings
// and the build stamp inserted by embed_presets.py, preserving local edits.
inline std::string factoryRevision (std::string_view source)
{
    std::string xml (source);
    for (size_t pos = 0; (pos = xml.find ("\r\n", pos)) != std::string::npos; ++pos)
        xml.erase (pos, 1);
    constexpr std::string_view stamp = " pluginVersion=\"";
    const auto root = xml.find ("<SoftLotus ");
    const auto attr = xml.find (stamp, root);
    if (attr == xml.npos || attr >= xml.find ('>', root)) return xml;
    const auto end = xml.find_first_not_of ("0123456789.", attr + stamp.size());
    if (end != xml.npos && xml[end] == '"') xml.erase (attr, end + 1 - attr);
    return xml;
}

// Run once during instance construction. The audio thread and program changes only see memory.
inline FactoryBank loadFactory (const fs::path& root,
                                std::vector<PresetIssue>* issues = nullptr)
{
    auto bank = factoryPresets;
    if (!root.is_absolute()) return bank;
    std::error_code error;
    fs::create_directories (root / "User", error);
    const auto folder = root / "Factory";
    fs::create_directories (folder, error);
    for (size_t i = 0; i < bank.size(); ++i)
    {
        auto& preset = bank[i];
        try
        {
            const auto file = folder / utf8Path (std::string (preset.name) + ".xml");
            if (fs::is_symlink (file)) throw std::runtime_error ("Symbolic links are not supported.");
            if (!fs::exists (file)) writeFile (file, factoryXML[i], false);
            const auto xml = readXML (file);
            if (xml == factoryXML[i]) continue;
            if (factoryRevision (xml) == factoryRevision (factoryXML[i]))
            {
                writeFile (file, factoryXML[i], true);
                continue;
            }
            const auto disk = parseXML (xml);
            if (std::string_view (disk.name.data()) != preset.name)
                throw std::runtime_error ("The XML name must match the factory program name.");
            std::copy_n (disk.values.begin(), preset.settings.size(), preset.settings.begin());
            std::copy_n (disk.values.begin() + preset.settings.size(), preset.fx.size(), preset.fx.begin());
        }
        catch (const std::exception& e)
        {
            if (issues) issues->push_back ({"Factory/" + std::string (preset.name) + ".xml",
                                           issueReason (e) + "\nUsing the built-in sound."});
        }
    }
    return bank;
}

class Library
{
public:
    explicit Library (fs::path directory) : root (std::move (directory))
    {
        if (!root.is_absolute()) throw std::runtime_error ("Preset directory unavailable.");
    }

    std::vector<UserPreset> list (std::vector<PresetIssue>* issues = nullptr) const
    {
        std::vector<UserPreset> result;
        if (!fs::exists (root)) return result;
        for (const auto& entry : fs::directory_iterator (root))
        {
            auto extension = entry.path().extension().native();
            for (auto& c : extension)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (extension != fs::path (".xml").native()) continue;
            try
            {
                if (entry.is_symlink()) throw std::runtime_error ("Symbolic links are not supported.");
                const auto preset = read (entry.path());
                if (path (preset) != entry.path())
                    throw std::runtime_error ("The filename must match the XML name. Use " +
                                              std::string (preset.name.data()) + ".xml");
                result.push_back (preset);
            }
            catch (const std::exception& e)
            {
                if (issues) issues->push_back ({"User/" + displayFilename (entry.path()), issueReason (e)});
            }
        }
        std::sort (result.begin(), result.end(), [] (const auto& a, const auto& b) {
            // Compare UTF-8 bytes consistently regardless of the platform's char signedness.
            return std::string_view (a.name.data()) < std::string_view (b.name.data());
        });
        return result;
    }

    // A second instance can edit, rename or delete a file while the menu is open.
    UserPreset load (const UserPreset& entry) const
    {
        const auto file = path (entry);
        if (fs::exists (file) && !fs::is_symlink (file))
        {
            const auto current = read (file);
            if (current.name == entry.name) return current;
        }
        throw std::runtime_error ("This preset changed or was removed. Reopen the preset menu.");
    }

    void add (const UserPreset& preset) const
    {
        fs::create_directories (root);
        const LibraryWriteLock lock (root);
        addLocked (preset);
    }

    void save (const UserPreset& original, const UserPreset& updated) const
    {
        const LibraryWriteLock lock (root);
        check (original);
        if (original.name == updated.name) write (path (original), updated, true);
        else
        {
            addLocked (updated);
            eraseLocked (original);
        }
    }

    void erase (const UserPreset& preset) const
    {
        const LibraryWriteLock lock (root);
        eraseLocked (preset);
    }

private:
    void addLocked (const UserPreset& preset) const
    {
        const auto file = path (preset);
        if (reservedName (preset.name.data())) throw std::runtime_error ("Choose a non-reserved filename.");
        write (file, preset, false);
    }

    void eraseLocked (const UserPreset& preset) const
    {
        check (preset);
        if (!fs::remove (path (preset))) throw std::runtime_error ("Could not delete preset.");
    }

    fs::path path (const UserPreset& preset) const
    {
        if (!preset.valid()) throw std::runtime_error ("Invalid preset.");
        return root / utf8Path (std::string (preset.name.data()) + ".xml");
    }

    void check (const UserPreset& original) const
    {
        if (load (original) != original)
            throw std::runtime_error ("This preset changed or was removed. Reload it or use Save As.");
    }

    fs::path root;
};
}
