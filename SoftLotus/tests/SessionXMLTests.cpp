#include "../state/SessionXML.h"
#include <iostream>

namespace
{
using namespace softlotus;
using namespace softlotus::state;

void require (bool ok, const char* message)
{
    if (!ok) throw std::runtime_error (message);
}

auto parse (std::string_view xml)
{
    return decodeSession ({ reinterpret_cast<const uint8_t*> (xml.data()), xml.size() });
}

struct Comma : std::numpunct<char>
{
    char do_decimal_point() const override { return ','; }
};

void testSession()
{
    auto a = presets::parseXML (factoryXML.front());
    auto b = presets::parseXML (factoryXML.back());
    a.setName ("\xe8\x93\xae & \xf0\x9f\x8c\xb8");
    b.setName (std::string (48, '&'));
    auto current = a.values;
    current[decay] = 4.123456789012345;
    auto second = b.values;
    second[decay] = 2.375;
    std::locale::global (std::locale (std::locale::classic(), new Comma));
    const auto single = serializeSessionXML (Session {}, current);
    require (single.find ("<SoftLotusSession version=\"1\" pluginVersion=\"" PLUG_VERSION_STR "\" active=\"A\">")
             != single.npos && single.find ("<B ") == single.npos, "Unexpected session header or unused B side");
    const auto first = parse (single);
    require (first && first->active == current && !first->session.user && first->session.other.slot == -1,
             "Single program lost precision or created a user reference");
    require (!parse (std::string (single).replace (single.find ("active=\"A\""), 10, "active=\"B\"")),
             "Missing active side accepted");

    // Exercise all four combinations of user and factory references in both directions.
    for (int mask = 0; mask < 4; ++mask)
        for (bool playingB : { false, true })
        {
            const Session session { 0, mask & 1 ? a : UserPreset {},
                                    { 5, second, mask & 2 ? b : UserPreset {} }, playingB };
            const auto xml = serializeSessionXML (session, current);
            const auto decoded = parse (xml);
            require (decoded && decoded->active == current
                     && decoded->session.selection() == session.selection()
                     && decoded->session.other.slot == 5 && decoded->session.other.values == second
                     && decoded->session.other.reference == session.other.reference
                     && serializeSessionXML (decoded->session, decoded->active) == xml,
                     "A/B edit or embedded user reference did not round-trip");
        }
    const auto xml = serializeSessionXML ({ 0, a, { 5, second, b }, true }, current);
    const auto replace = [&] (std::string_view from, std::string_view to) {
        const auto offset = xml.find (from);
        require (offset != xml.npos, "Missing fixture element");
        return std::string (xml).replace (offset, from.size(), to);
    };
    const auto otherBuild = parse (replace ("pluginVersion=\"" PLUG_VERSION_STR "\"", "pluginVersion=\"99.1.2\""));
    require (otherBuild && otherBuild->active == current, "Writer version incorrectly used as schema version");
    require (parse ("\xef\xbb\xbf" + xml).has_value(), "UTF-8 marker rejected");
    for (const auto& bad : { replace ("Session version=\"1\"", "Session version=\"2\""),
                             replace ("active=\"B\"", "active=\"C\""),
                             replace ("slot=\"5\"", "slot=\"-1\""),
                             replace ("slot=\"0\"", "slot=\"6\""),
                             replace ("slot=\"0\"", "slot=\"0x\""),
                             replace ("<Reference version=\"1\"", "<Reference version=\"2\""),
                             replace ("<Current version=\"1\"", "<Current version=\"3\""),
                             replace ("name=\"", "name=\"/"),
                             replace ("name=\"", "name=\"\xed\xa0\x80"),
                             replace ("</A>", "<Reference/></A>"),
                             replace ("</B>", "<Current/></B>"),
                             replace ("</B>", "</B><B/>"),
                             replace ("<decay>", "<decay>2</decay><decay>"),
                             replace ("<decay>", "<decay>nan"),
                             replace ("<decay>", "<decay>9999"),
                             replace ("</Current>", "</"), xml + '\0', xml + "junk",
                             xml + std::string (maxSessionBytes, ' ') })
        require (!parse (bad), "Malformed session accepted");
    // Every prefix must fail until the session root closes.
    for (size_t length = 0; length < xml.size(); ++length)
        require (!parse (std::string_view (xml).substr (0, length)), "Truncated session accepted");
}
}

int main()
{
    try { testSession(); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
