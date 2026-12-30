#include "../PresetLibrary.h"
#include <iostream>

namespace
{
void require (bool condition, const char* message)
{
    if (!condition) throw std::runtime_error (message);
}

template<class Action> void rejected (Action action)
{
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error ("Invalid preset operation succeeded");
}
}

int main()
{
    namespace fs = std::filesystem;
    using namespace softlotus;
    const auto root = fs::temp_directory_path() / ("lotus-" + std::to_string (std::random_device{}()));
    if (!fs::create_directory (root)) return 1;
    try
    {
        const auto installed = presets::loadFactory (root);
        require (fs::is_directory (root / "User"), "User library was not created");
        for (size_t i = 0; i < factoryPresets.size(); ++i)
        {
            const auto file = root / "Factory" / (std::string (factoryPresets[i].name) + ".xml");
            std::ifstream in (file, std::ios::binary);
            const std::string xml (std::istreambuf_iterator<char> (in), {});
            require (xml == factoryXML[i], "Extracted XML differs from embedded file");
            const auto disk = presets::read (file);
            for (int id = 0; id < static_cast<int> (disk.values.size()); ++id)
                require (installed[i].value (id) == factoryPresets[i].value (id)
                         && static_cast<float> (disk.values[id]) == installed[i].value (id),
                         "XML does not match the built-in program");
        }
        const auto first = root / "Factory" / "Soft Lotus.xml";
        // Upgrade unedited previous factory files and preserve their user copies.
        for (const auto& revision : previousFactoryXML)
        {
            const auto slot = revision.slot;
            const auto file = root / "Factory" / (std::string (factoryPresets[slot].name) + ".xml");
            std::string old (revision.xml);
            std::erase (old, '\r');
            const auto user = root / "User" / file.filename();
            presets::writeFile (user, old, false);
            require (presets::parseXML (old).values[int (parameterCount) + effects::delaySync] == 0,
                     "Legacy XML must use manual delay times");
            auto windows = old;
            for (size_t pos = 0; (pos = windows.find ('\n', pos)) != std::string::npos; pos += 2)
                if (!pos || windows[pos - 1] != '\r') windows.insert (pos, 1, '\r');
            presets::writeFile (file, windows, true);
            const auto upgraded = presets::loadFactory (root);
            require (upgraded[slot].fx == factoryPresets[slot].fx && upgraded[slot].settings == factoryPresets[slot].settings
                     && presets::readXML (file) == factoryXML[slot],
                     "Previous factory revision was not updated");
            require (presets::readXML (user) == old, "Factory upgrade changed a user preset");
            fs::remove (user);
        }
        // Simulate a future bank with one extra parameter and a nonzero default.
        std::string xml (factoryXML.front());
        wdl_xml_parser parser (xml.data(), static_cast<int> (xml.size()));
        require (!parser.parse() && parser.element_root, "Cannot parse factory fixture");
        std::array<double, 44> extended {};
        extended.back() = .75;
        presets::decodeValues (*parser.element_root, extended);
        require (extended.back() == .75 && extended[decay] == 3.4, "Legacy defaults or values lost");
        const auto malformed = root / "invalid.xml";
        const auto bad = [&] (std::string text) {
            std::ofstream (malformed) << text;
            rejected ([&] { presets::read (malformed); });
        };
        const auto tag = xml.find ("<decay>");
        auto legacy = xml;
        legacy.insert (tag, "<vocalMode>1</vocalMode><chorusMode>1</chorusMode><chorusAMD>50</chorusAMD>");
        require (presets::parseXML (legacy) == presets::parseXML (xml), "Retired type changed preset values");
        constexpr auto extras = "<note>text</note><note/><metadata><decay>99</decay></metadata>";
        const auto withExtras = [extras] (std::string text) {
            text.insert (text.find ("<decay>"), extras);
            return text;
        };
        require (presets::parseXML (withExtras (legacy)) == presets::parseXML (xml),
                 "Unknown fields changed preset values");
        auto annotatedXML = xml;
        for (int i = 0; i < 4; ++i) annotatedXML = withExtras (annotatedXML);
        std::ofstream (malformed) << annotatedXML;
        require (presets::read (malformed) == presets::parseXML (xml), "Extra XML metadata rejected on disk");
        for (int i = 0; i < 20; ++i) annotatedXML = withExtras (annotatedXML);
        bad (annotatedXML);
        bad (withExtras (xml).insert (tag, "<decay>1</decay>"));
        auto missingKey = xml;
        missingKey.erase (tag, xml.find ("</decay>") + 8 - tag);
        bad (missingKey);
        bad (missingKey.insert (tag, extras));
        bad (missingKey.insert (tag, "<feedback>12</feedback>"));
        bad (std::string (xml).replace (xml.find ("version=\"3\""), 11, "version=\"9\""));
        bad (std::string (xml).replace (xml.find ("9</delayLeftNote>"), 1, "9.5"));
        auto custom = presets::read (first);
        custom.values[decay] = 7.2;
        presets::write (first, custom, true);
        constexpr auto utf8BOM = "\xEF\xBB\xBF";
        const auto local = utf8BOM + withExtras (presets::readXML (first));
        std::ofstream (first, std::ios::binary) << local;
        const auto broken = root / "Factory" / "Lotus Choir.xml";
        std::ofstream (broken, std::ios::binary) << "broken";
        const auto missing = root / "Factory" / "Velvet Haze.xml";
        fs::remove (missing);
        const auto reload = presets::loadFactory (root);
        require (reload[0].settings[decay] == 7.2f && presets::readXML (first) == local,
                 "Existing factory XML was ignored or replaced");
        require (reload[1].settings == factoryPresets[1].settings && fs::file_size (broken) == 6,
                 "Malformed file should fall back without rewriting");
        require (fs::is_regular_file (missing), "Missing factory XML was not restored");
        require (presets::loadFactory (first)[0].settings == factoryPresets[0].settings,
                 "Failed to fall back when the library directory is unavailable");
        presets::Library library (root / "User");
        UserPreset patch;
        patch.setName ("Bloom & Drift");
        for (const auto& factory : factoryPresets)
        {
            for (int i = 0; i < static_cast<int> (patch.values.size()); ++i) patch.values[i] = factory.value (i);
            library.add (patch);
            require (library.list() == std::vector { patch }, "XML round trip lost data");
            library.erase (patch);
        }
        for (auto name : { "CON", "aUx.demo", "Lpt9", "com1 .test", "PRN", "nul" })
        {
            auto reserved = patch;
            reserved.setName (name);
            rejected ([&] { library.add (reserved); });
        }
        require (!presets::reservedName ("Comet") && !presets::reservedName ("COM10"), "Valid name rejected");
        const auto staged = root / "staged";
        std::ofstream (staged) << "replacement";
        try
        {
            presets::publishNew (staged, first);
            throw std::runtime_error ("Duplicate publish succeeded");
        }
        catch (const std::runtime_error& error)
        {
            require (std::string_view (error.what()) == presets::nameTaken, "Unexpected collision message");
        }
        require (presets::read (first) == custom, "Exclusive publish overwrote an existing preset");
        rejected ([&] { patch.setName ("../escape"); });
        library.add (patch);
        const auto userFile = root / "User" / "Bloom & Drift.xml";
        const auto annotated = utf8BOM + withExtras (presets::readXML (userFile));
        std::ofstream (userFile, std::ios::binary) << annotated;
        require (library.list() == std::vector { patch }, "UTF-8 BOM or unknown fields hid a user preset");
        rejected ([&] { library.add (patch); });
        auto edited = patch;
        edited.values[decay] = 8.43;
        {
            const presets::LibraryWriteLock concurrentWriter (root / "User");
            auto alternate = edited;
            alternate.setName ("Haze");
            rejected ([&] { library.save (patch, edited); });
            rejected ([&] { library.save (patch, alternate); });
            rejected ([&] { library.add (alternate); });
            rejected ([&] { library.erase (patch); });
            require (library.list() == std::vector { patch }, "Busy library lost or duplicated a sound");
        }
        library.save (patch, edited);
        require (library.load (patch) == edited, "Recall used the cached menu values");
        rejected ([&] { library.erase (patch); });
        rejected ([&] { library.save (patch, patch); });
        auto renamed = edited;
        renamed.setName ("Haze");
        library.save (edited, renamed);
        rejected ([&] { library.load (edited); });
        presets::write (userFile, renamed, false);
        rejected ([&] { library.load (edited); }); // XML name no longer matches the file.
        fs::remove (userFile);
        require (!fs::exists (root / "User" / "Bloom & Drift.xml"), "Rename left the old file behind");
        std::ofstream (root / "User" / "Bad.xml") << "<SoftLotus version=\"1\" name=\"Bad\"></SoftLotus>";
        require (library.list() == std::vector { renamed }, "Malformed XML disrupted the library");
        auto invalid = renamed;
        invalid.values[decay] = std::numeric_limits<double>::infinity();
        rejected ([&] { library.save (renamed, invalid); });
        auto lotus = renamed;
        lotus.setName ("\xE8\x93\xAE"); // U+84EE
        library.add (lotus);
        require (library.list() == std::vector { renamed, lotus }, "UTF-8 preset order changed");
        library.erase (lotus);
        library.erase (renamed);
        require (library.list().empty(), "Delete failed");
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        fs::remove_all (root);
        return 1;
    }
    fs::remove_all (root);
}
