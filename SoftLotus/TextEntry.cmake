# Keep the private control declaration and stb_textedit's undo buffer in sync.
# IGraphics and NanoVG both include ITextEntryControl.h via the include path.
function(softlotus_adapt_text_entry variable)
  set(original "${IPLUG2_DIR}/IGraphics/Controls/ITextEntryControl.h")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
  file(READ "${original}" header)
  softlotus_replace_exact(header 5 "char16_t" "char32_t")
  softlotus_replace_exact(header 1 "std::u16string mEditString;" [=[std::u32string mEditString;
  IPopupMenu mEditMenu {"", {"Cut", "Copy", "Paste"}};]=])
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ITextEntryControl.h"
    CONTENT "// Adapted by Soft Lotus from iPlug2 IGraphics/Controls/ITextEntryControl.h.\n@header@" @ONLY)

  # A new header earlier on the search path does not invalidate an existing
  # object that read the upstream header. Change the affected compile commands
  # as well. Each platform file includes NanoVG's implementation directly.
  get_target_property(consumers iPlug2::IGraphics INTERFACE_SOURCES)
  list(FILTER consumers INCLUDE REGEX "/IGraphics(Mac|IOS|Linux|Win)?[.](cpp|mm)$")
  set_property(SOURCE ${consumers} APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
  set_property(SOURCE ${consumers} APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ITextEntryControl.h")

  set(source "${${variable}}")
  softlotus_replace_exact(source 1 "stbKey == '.'" "stbKey == '.' || stbKey == ','")
  # A static callback keeps the first editor's address after it closes.
  softlotus_replace_exact(source 1 [=[static IPopupMenu menu {"", {"Cut", "Copy", "Paste"}, [&](IPopupMenu* pMenu) {]=]
    "mEditMenu.SetFunction([this](IPopupMenu* pMenu) {")
  softlotus_replace_exact(source 1 "    }\n    };" "    });")
  softlotus_replace_exact(source 1 "CreatePopupMenu(*this, menu," "CreatePopupMenu(*this, mEditMenu,")

  # Convert at the UTF-8 boundaries only. No intermediate UTF-16 half can
  # become a filename when deleting, selecting, pasting or undoing text.
  softlotus_replace_exact(source 4 "char16_t" "char32_t")
  softlotus_replace_exact(source 1 "isspace(ch)" "((ch) < 128 && isspace(static_cast<unsigned char>(ch)))")
  softlotus_replace_exact(source 2 "  _this->SetStr(UTF16ToUTF8String(_this->mEditString).c_str());\n" "")
  softlotus_replace_exact(source 1 "mEditString.data() + start, mEditString.data() + end"
    "std::u32string_view(mEditString).substr(start, end - start)")
  softlotus_replace_exact(source 6 "UTF16ToUTF8String" "softlotus::ui::text::encode")
  softlotus_replace_exact(source 2 "UTF8ToUTF16String" "softlotus::ui::text::decode")
  softlotus_replace_exact(source 1 "      stb_textedit_paste (" "      if (uText.empty()) return;\n      stb_textedit_paste (")
  # Undo in a new field must never replay the previous field's offsets.
  softlotus_replace_exact(source 1 "  SetStr(str);"
    "  stb_textedit_initialize_state(&mEditState, true);\n  SetStr(str);")
  softlotus_replace_exact(source 1 "#include \"IPlugUtilities.h\""
    "#include \"IPlugUtilities.h\"\n#include \"ui/TextEntry.h\"")
  set(${variable} "${source}" PARENT_SCOPE)
endfunction()

softlotus_adapt_source(iPlug2::IGraphics IGraphics/Controls/ITextEntryControl.cpp softlotus_adapt_text_entry)
