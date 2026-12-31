include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# Use the same parser for the plug-in and preset tests. A truncated end
# tag must follow WDL's normal parse-error path, even during external edits.
set(xml_header "${IPLUG2_DIR}/WDL/xmlparse.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${xml_header}")
file(READ "${xml_header}" parser)
softlotus_replace_exact(parser 1 "if (strcmp(tok,elem->name))" "if (!tok || strcmp(tok,elem->name))")
# A session has more sibling elements than a preset. Keep the stack bound
# independent of the number of sounds and parameters in a document.
softlotus_replace_exact(parser 1 "parse_element_body(wdl_xml_element *elem)"
  "parse_element_body(wdl_xml_element *elem, int depth = 0)")
softlotus_replace_exact(parser 1 "const char *ret = parse_element_body(sub);"
  [=[if (depth >= 150) return "too many nested elements";
            const char *ret = parse_element_body(sub, depth + 1);]=])

# Check the whole numeric character reference before WDL turns it into
# UTF-8. A malformed value must never silently become a different name.
softlotus_replace_exact(parser 1 [=[          if (tmp[1] >= '0' && tmp[1] <= '9') byteval = atoi(tmp+1);
          if (tmp[1] == 'x') byteval = strtol(tmp+2,NULL,16);]=]
  [=[          const bool hex = tmp[1] == 'x';
          unsigned code = 0;
          const auto result = std::from_chars(tmp + (hex ? 2 : 1), tmp + i, code, hex ? 16 : 10);
          if (result.ec != std::errc{} || result.ptr != tmp + i || !softlotus::validXMLCharacter(code))
            return false;
          byteval = static_cast<int>(code);]=])
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/SoftLotusXMLParser.h"
  CONTENT "// Adapted by Soft Lotus from iPlug2 WDL/xmlparse.h.\n#include <charconv>\n@parser@" @ONLY)
