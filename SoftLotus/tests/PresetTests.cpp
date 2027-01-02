#include "../PresetLibrary.h"
#include "../UserPresetFolder.h"
#include "../apple/UserFolderBookmark.h"
#include "SoftLotusVersion.h"
#include <iostream>

namespace
{
void require (bool condition, const char* message)
{
    if (!condition) throw std::runtime_error (message);
}

template<class Action> void rejected (Action action, std::string_view diagnostic = {})
{
    try { action(); }
    catch (const std::exception& e)
    {
        if (std::string_view (e.what()).find (diagnostic) == std::string_view::npos) throw;
        return;
    }
    throw std::runtime_error ("Invalid preset operation succeeded");
}

void testInitialFolderPicker (const std::filesystem::path& root)
{
    using namespace softlotus::presets;
    loadFactory (root);
    const UserFolderBookmark first (root), second (root);
    require (first.read().empty() && first.claimInitialPicker(), "First editor missed the folder picker");
    require (!second.claimInitialPicker() && second.read().empty(), "Cancellation changed the folder or reopened the picker");
    require (!UserFolderBookmark (root).claimInitialPicker(), "Restart reopened the picker after cancellation");
    first.save ("selected");
    second.reset();
    require (!UserFolderBookmark (root).claimInitialPicker(), "Forgetting a folder reopened the picker");

    const auto configured = root / "Configured";
    loadFactory (configured);
    const UserFolderBookmark existing (configured);
    existing.save ("existing");
    require (!existing.claimInitialPicker() && existing.read() == "existing", "Picker opened for an existing shared folder");
    existing.reset();
    require (!existing.claimInitialPicker(), "Reset re-enabled the picker for an existing user");

    const auto unavailable = root / "Unavailable";
    loadFactory (unavailable);
    writeFile (unavailable / "UserFolder.bookmark", "", false);
    require (!UserFolderBookmark (unavailable).claimInitialPicker(), "Damaged bookmark mistaken for a first launch");
}

void testRequiredUserFolder (const std::filesystem::path& root)
{
    using namespace softlotus;
    using namespace softlotus::presets;
    const auto sandbox = root / "Sandbox" / "Presets";
    const auto desktop = root / "Desktop" / "Presets";
    loadFactory (sandbox);
    loadFactory (desktop);
    const auto local = sandbox / "User";
    const auto shared = desktop / "User";
    const auto saved = parseXML (factoryXML.front());
    Library (local).add (saved);

    const UserFolderBookmark setting (sandbox);
    const auto open = [&] {
        return UserFolderBookmark (sandbox).open ([&] (const std::string& bytes) -> UserFolder {
            if (bytes != "desktop") throw std::runtime_error (reselectUserFolder);
            return { shared };
        });
    };

    require (setting.claimInitialPicker(), "An existing local preset skipped the first picker");
    const auto cancelled = open();
    require (!cancelled.selected(), "Cancellation exposed the sandbox library");
    rejected ([&] { cancelled.requireSameDirectory ({}); }, "Choose a user preset folder");
    rejected ([&] { cancelled.requireSameDirectory (local); }, "Choose a user preset folder");
    require (!setting.selectLocal (shared) && !open().selected(), "External path bypassed folder authorization");

    setting.saveVerified (shared, "desktop");
    open().requireSameDirectory (shared);
    {
        const LibraryWriteLock busy (local);
        rejected ([&] { setting.selectLocal (local); });
        open().requireSameDirectory (shared);
    }
    require (setting.selectLocal (local), "Explicit local selection failed");
    open().requireSameDirectory (local);
    rejected ([&] { open().requireSameDirectory (shared); }, "folder changed");
    require (Library (open().directory).load (saved) == saved, "Local selection hid existing files");

    setting.reset();
    require (!open().selected() && !setting.claimInitialPicker(), "Forgetting a folder enabled User or reopened the picker");
    rejected ([&] { open().requireSameDirectory (local); }, "Choose a user preset folder");
    setting.save ("expired");
    rejected ([&] { open(); }, "Choose the User folder");
    require (Library (local).load (saved) == saved, "Forgetting a folder changed its files");
}

void testSharedUserFolder (const std::filesystem::path& root)
{
    using namespace softlotus;
    using namespace softlotus::presets;
    const auto local = root / "Sandbox" / "Presets";
    const auto desktop = root / "Soft Lotus" / "Presets";
    loadFactory (local);
    loadFactory (desktop);
    const auto selected = selectedUserDirectory (desktop / "User" / "");
    require (selected == desktop / "User" && selectedUserDirectory (desktop) == selected,
             "The picker must isolate the shared User directory");
    require (userDirectory (selected / "") == selected, "A resolved User URL may end in a slash");
    rejected ([&] { userDirectory (desktop); }); // A restored grant must still identify User.
    rejected ([&] { selectedUserDirectory (desktop / "Factory"); });
    rejected ([&] { selectedUserDirectory (root / "Missing" / "User"); });
    rejected ([&] { selectedUserDirectory ("User"); });
#ifndef _WIN32
    const auto alias = root / "User";
    fs::create_directory_symlink (desktop / "Factory", alias);
    rejected ([&] { selectedUserDirectory (alias); });
    fs::remove (alias);
#endif

    const Library desktopUsers (desktop / "User"), shared (selected), localUsers (local / "User");
    auto sound = parseXML (factoryXML.front());
    sound.setName ("Shared");
    localUsers.add (sound);
    desktopUsers.add (sound);
    auto edited = sound;
    edited.values[decay] = 5.6;
    shared.save (sound, edited);
    require (desktopUsers.load (sound) == edited && localUsers.load (sound) == sound,
             "Shared edit did not stay in the selected User directory");
    desktopUsers.erase (edited);
    require (shared.list().empty() && localUsers.list() == std::vector { sound },
             "Sharing copied or deleted local presets");
    require (readXML (desktop / "Factory" / "Soft Lotus.xml") == factoryXML.front()
             && readXML (local / "Factory" / "Soft Lotus.xml") == factoryXML.front(),
             "User sharing changed factory programs");

    const UserFolder current { selected };
    current.requireSameDirectory (desktop / "User");
    rejected ([&] { current.requireSameDirectory (local / "User"); }, "folder changed");
    const UserFolderBookmark setting (local);
    const std::string bytes ("a\0b", 3);
    require (setting.read().empty(), "Unexpected shared folder on first use");
    setting.save (bytes);
    require (UserFolderBookmark (local).read() == bytes, "Lost bookmark data across instances");
    rejected ([&] { setting.save (""); });
    setting.save ("renewed", bytes);
    setting.save ("stale", bytes);
    require (setting.read() == "renewed", "Stale renewal replaced a newer selection");
    setting.reset();
    setting.save ("stale", "renewed");
    require (setting.read().empty() && localUsers.load (sound) == sound, "Reset lost a preset or revived a grant");
    writeFile (local / "UserFolder.bookmark", "", false);
    rejected ([&] { setting.read(); }, "Choose the User folder");
    setting.reset();
}

void testRejectedVersions (const std::filesystem::path& root)
{
    using namespace softlotus;
    static_assert (presets::presetVersion == "1");
    const auto factory = root / "Factory" / "Soft Lotus.xml";
    const auto user = root / "User" / factory.filename();
    const presets::Library library (root / "User");
    auto preset = presets::parseXML (factoryXML.front());
    preset.values[decay] = 5.6;
    const auto current = presets::serializeXML (preset);
    require (current.find (" pluginVersion=\"" PLUG_VERSION_STR "\"") != current.npos,
             "User file is missing the plug-in version");
    const auto rejectFile = [&] (const std::string& xml) {
        rejected ([&] { presets::parseXML (xml); });
        presets::writeFile (factory, xml, true);
        presets::writeFile (user, xml, false);
        std::vector<PresetIssue> issues;
        const auto bank = presets::loadFactory (root, &issues);
        require (issues.size() == 1 && issues.front().file == "Factory/Soft Lotus.xml"
                 && bank[0].settings == factoryPresets[0].settings && bank[0].fx == factoryPresets[0].fx,
                 "Unsupported factory format did not report a fallback");
        issues.clear();
        require (library.list (&issues).empty() && issues.size() == 1 && issues.front().file == "User/Soft Lotus.xml",
                 "Unsupported user format was not reported");
        rejected ([&] { library.save (preset, preset); });
        require (presets::readXML (user) == xml && presets::readXML (factory) == xml,
                 "Unsupported XML was overwritten");
        std::filesystem::remove (user);
    };
    constexpr std::string_view format = "version=\"1\"";
    for (const auto version : { "version=\"2\"", "version=\"3\"" })
    {
        // Supply all keys so only the format version makes the file invalid.
        auto xml = current;
        rejectFile (xml.replace (xml.find (format), format.size(), version));
    }
    // A pre-release file also used version 1, but ended after the first 39 keys.
    auto incomplete = presets::factoryRevision (current);
    incomplete.erase (incomplete.find ("<shimmer>"));
    rejectFile (incomplete + "</SoftLotus>\n");
    presets::writeFile (factory, factoryXML.front(), true);
}

void testPresetText (const std::filesystem::path& file)
{
    using namespace softlotus;
    std::string xml (factoryXML.front());
    const auto original = presets::parseXML (xml);
    // Interrupt an external save at every byte before the closing tag is complete.
    for (size_t length = 0; length <= xml.rfind ('>'); ++length)
        rejected ([&] { presets::parseXML (std::string_view (xml).substr (0, length)); });

    const auto named = [&] (std::string_view name) {
        return std::string (xml).replace (xml.find ("Soft Lotus"), 10, name);
    };
    auto preset = original;
    for (const auto text : { "\x80", "\xc0\xaf", "\xe0\x80\x80", "\xed\xa0\x80", "\xed\xbf\xbf",
                             "\xef\xbf\xbe", "\xef\xbf\xbf", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80",
                             "\xf0\x9f\x8c", "\xe8X\xae", "\x01" })
    {
        rejected ([&] { preset.setName (text); });
        rejected ([&] { presets::parseXML (named (text)); });
        require (preset == original, "Invalid rename changed the previous preset");
    }
    for (const auto entity : { "&#xD800;", "&#xDC00;", "&#xFFFF;", "&#x110000;", "&#65bad;", "&#4294967361;" })
        rejected ([&] { presets::parseXML (named (entity)); });
    rejected ([&] { presets::parseXML (xml + '\0'); });
    preset.setName ("\xe8\x93\xae & \xf0\x9f\xaa\xb7");
    require (presets::parseXML (named ("&#34030; &amp; &#x1FAB7;")) == preset
             && presets::parseXML (presets::serializeXML (preset)) == preset, "UTF-8 preset name changed");
    const auto atLimit = std::string (44, 'a') + "\xf0\x9f\x8c\xb8";
    preset.setName (atLimit);
    rejected ([&] { preset.setName (atLimit + "x"); });
    require (presets::parseXML (named (atLimit)) == preset, "48-byte preset name changed");

    auto full = xml;
    full.resize (presets::xmlByteLimit, ' ');
    presets::writeFile (file, full, false);
    require (presets::read (file) == original, "XML byte limit rejected a valid file");
    presets::writeFile (file, full + ' ', true);
    rejected ([&] { presets::read (file); }, "8192-byte");
    rejected ([&] { presets::parseXML (full + ' '); }, "8192-byte");
    const auto count = std::count (xml.begin(), xml.end(), '<');
    for (int i = static_cast<int> (count); i < 150; ++i)
        xml.insert (xml.find ("<decay>"), "<extra/>");
    require (presets::parseXML (xml) == original, "XML markup limit rejected a valid file");
    xml.insert (xml.find ("<decay>"), "<extra/>");
    rejected ([&] { presets::parseXML (xml); }, "150 '<'");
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
            require (xml.find (" pluginVersion=\"" PLUG_VERSION_STR "\"") != xml.npos,
                     "Factory file is missing the plug-in version");
            const auto disk = presets::read (file);
            for (int id = 0; id < static_cast<int> (disk.values.size()); ++id)
                require (installed[i].value (id) == factoryPresets[i].value (id)
                         && static_cast<float> (disk.values[id]) == installed[i].value (id),
                         "XML does not match the built-in program");
        }
        const auto first = root / "Factory" / "Soft Lotus.xml";
        testPresetText (root / "limits.xml");
        // Existing factory copies may predate the stamp or carry a different
        // release version. Both can upgrade if the source is unchanged.
        const auto stamped = [] (std::string xml) {
            xml.insert (xml.find (" name=\""), " pluginVersion=\"0.1.2\"");
            return xml;
        };
        const auto source = presets::factoryRevision (factoryXML.front());
        require (source.find ("pluginVersion=") == source.npos
                 && presets::parseXML (source) == presets::read (first),
                 "An unstamped preset must still load with identical settings");
        auto windows = stamped (source);
        for (size_t pos = 0; (pos = windows.find ('\n', pos)) != windows.npos; pos += 2)
            windows.insert (pos, 1, '\r');
        for (const auto& xml : { source, stamped (source), windows })
        {
            presets::writeFile (first, xml, true);
            presets::loadFactory (root);
            require (presets::readXML (first) == factoryXML.front(), "Factory build stamp not refreshed");
        }
        auto editedRelease = stamped (source);
        editedRelease.insert (editedRelease.find ("<decay>"), "<note>local edit</note>");
        presets::writeFile (first, editedRelease, true);
        presets::loadFactory (root);
        require (presets::readXML (first) == editedRelease, "Version update overwrote a local edit");
        testInitialFolderPicker (root / "Offer");
        testRequiredUserFolder (root / "Required");
        testSharedUserFolder (root / "Sharing");
        testRejectedVersions (root);
        std::string xml (factoryXML.front());
        wdl_xml_parser parser (xml.data(), static_cast<int> (xml.size()));
        require (!parser.parse() && parser.element_root, "Cannot parse factory fixture");
        require (presets::readValues (*parser.element_root) == presets::parseXML (xml).values,
                 "Preset settings differ from their XML values");
        const auto malformed = root / "invalid.xml";
        const auto bad = [&] (std::string text) {
            std::ofstream (malformed) << text;
            rejected ([&] { presets::read (malformed); });
        };
        const auto tag = xml.find ("<decay>");
        constexpr auto extras = "<note>text</note><note/><metadata><decay>99</decay></metadata>";
        const auto withExtras = [extras] (std::string text) {
            text.insert (text.find ("<decay>"), extras);
            return text;
        };
        require (presets::parseXML (withExtras (xml)) == presets::parseXML (xml),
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
        auto current = presets::serializeXML (presets::parseXML (xml));
        bad (std::string (current).replace (current.find ("version=\"1\""), 11, "version=\"9\""));
        const auto leftNote = current.find ("<delayLeftNote>") + std::string_view ("<delayLeftNote>").size();
        bad (current.replace (leftNote, current.find ('<', leftNote) - leftNote, "9.5"));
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
        std::vector<PresetIssue> issues;
        const auto reload = presets::loadFactory (root, &issues);
        require (issues.size() == 1 && issues.front().file == "Factory/Lotus Choir.xml"
                 && issues.front().reason.find ("built-in") != std::string::npos, "Factory fallback went unreported");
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
        issues.clear();
        require (library.list (&issues) == std::vector { renamed } && issues.size() == 1
                 && issues.front().file == "User/Bloom & Drift.xml" && issues.front().reason.find ("Haze.xml") != std::string::npos,
                 "User library did not explain the mismatched name");
        const auto tooBig = root / "User" / "Large.xml";
        presets::writeFile (tooBig, std::string (presets::xmlByteLimit + 1, ' '), false);
        issues.clear();
        require (library.list (&issues) == std::vector { renamed } && issues.size() == 2
                 && std::any_of (issues.begin(), issues.end(), [] (const auto& issue) {
                     return issue.file == "User/Large.xml" && issue.reason.find ("8192-byte") != std::string::npos;
                 }), "User library lost a file diagnostic");
        fs::remove (tooBig);
        fs::remove (userFile);
        require (!fs::exists (root / "User" / "Bloom & Drift.xml"), "Rename left the old file behind");
        std::ofstream (root / "User" / "Bad.xml") << "<SoftLotus version=\"1\" name=\"Bad\"></SoftLotus>";
        require (library.list() == std::vector { renamed }, "Malformed XML disrupted the library");
        auto invalid = renamed;
        invalid.values[decay] = std::numeric_limits<double>::infinity();
        rejected ([&] { library.save (renamed, invalid); });
        invalid = renamed;
        invalid.name[0] = static_cast<char> (0xf0); // Incomplete four-byte character.
        rejected ([&] { library.save (renamed, invalid); });
        require (library.load (renamed) == renamed, "Invalid rename removed or damaged the original");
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
