# Also runnable with cmake -P for platform-independent metadata tests.
set(SOFTLOTUS_VERSION "0.0.0" CACHE STRING "Soft Lotus version (major.minor.patch)")
set(SOFTLOTUS_MACOS_MIN "12.0")
if(NOT SOFTLOTUS_VERSION MATCHES "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)$")
  message(FATAL_ERROR "Expected SOFTLOTUS_VERSION in major.minor.patch form")
endif()
set(SOFTLOTUS_MAJOR "${CMAKE_MATCH_1}")
set(SOFTLOTUS_MINOR "${CMAKE_MATCH_2}")
set(SOFTLOTUS_PATCH "${CMAKE_MATCH_3}")
if(SOFTLOTUS_MAJOR GREATER 65535 OR SOFTLOTUS_MINOR GREATER 255 OR SOFTLOTUS_PATCH GREATER 255)
  message(FATAL_ERROR "SOFTLOTUS_VERSION exceeds the iPlug2 16/8/8-bit version fields")
endif()
math(EXPR SOFTLOTUS_VERSION_INT "(${SOFTLOTUS_MAJOR} << 16) | (${SOFTLOTUS_MINOR} << 8) | ${SOFTLOTUS_PATCH}")
math(EXPR hex "${SOFTLOTUS_VERSION_INT}" OUTPUT_FORMAT HEXADECIMAL)
string(SUBSTRING "${hex}" 2 -1 hex)
string(LENGTH "${hex}" digits)
math(EXPR padding "8 - ${digits}")
string(REPEAT "0" ${padding} zeros)
set(SOFTLOTUS_VERSION_HEX "0x${zeros}${hex}")

set(SOFTLOTUS_GENERATED "${CMAKE_BINARY_DIR}/SoftLotus/generated")
configure_file("${CMAKE_CURRENT_LIST_DIR}/Version.h.in" "${SOFTLOTUS_GENERATED}/SoftLotusVersion.h" @ONLY)
# A locally configured version number alone does not identify a release tag.
if("$ENV{GITHUB_REF_TYPE}" STREQUAL "tag" AND "$ENV{GITHUB_REF_NAME}" STREQUAL "v${SOFTLOTUS_VERSION}")
  set(SOFTLOTUS_SOURCE_INSTRUCTIONS
"To obtain this release's source, build scripts and pinned iPlug2 submodule, run

git clone --branch v${SOFTLOTUS_VERSION} --recurse-submodules https://github.com/yasuyuki-baba/softlotus.git")
else()
  set(SOFTLOTUS_SOURCE_INSTRUCTIONS
"For this untagged build, ask the distributor for the exact source, including
local changes, build scripts and the pinned iPlug2 submodule.")
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/resources/SoftLotus.txt.in" "${SOFTLOTUS_GENERATED}/SoftLotus.txt" @ONLY)
foreach(format IN ITEMS CLAP VST3 macOS)
  set(plist "SoftLotus-${format}-Info.plist")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/resources/${plist}.in" "${SOFTLOTUS_GENERATED}/${plist}" @ONLY)
endforeach()
# Desktop app and extension use the release version as the build number.
# Scope the substitutions so the iPad build can use its own store build number.
block()
  set(SOFTLOTUS_APP_BUILD "${SOFTLOTUS_VERSION}")
  set(softlotus_mac_min "<key>LSMinimumSystemVersion</key><string>${SOFTLOTUS_MACOS_MIN}</string>")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/apple/Unit.plist.in"
                 "${SOFTLOTUS_GENERATED}/SoftLotus-AUv3-Info.plist" @ONLY)
endblock()
