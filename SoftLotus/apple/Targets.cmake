# The SwiftUI app loads its embedded audio effect. Only the extension links the DSP and editor.
enable_language(Swift)
set(apple_fonts resources/fonts/Roboto-Regular.ttf resources/fonts/MPLUS1p-Regular.ttf)
set(app_resources apple/PrivacyInfo.xcprivacy ${apple_fonts})

if(IOS)
  set(au_sdk iPlug2::AUv3iOS)
  include(apple/Metadata.cmake)
  set(au_sources_platform apple/ViewController.mm apple/PresetDirectory.mm)
  set(app_plist "${CMAKE_CURRENT_SOURCE_DIR}/apple/App.plist.in")
  set(unit_plist "${CMAKE_CURRENT_SOURCE_DIR}/apple/Unit.plist.in")
  list(APPEND app_resources apple/Assets.xcassets)
  set(app_entitlements "${CMAKE_CURRENT_BINARY_DIR}/Host.entitlements")
  set(unit_entitlements "${CMAKE_CURRENT_BINARY_DIR}/Unit.entitlements")

  # iPlug2 stops the display link on close but leaves the view attached.
  function(softlotus_detach_canvas variable)
    set(view "${${variable}}")
    softlotus_replace_exact(view 1 "  mGraphics = nil;"
      "  [super removeFromSuperview];\n  mGraphics = nil;")
    set(${variable} "${view}" PARENT_SCOPE)
  endfunction()
  softlotus_adapt_source(iPlug2::IGraphics IGraphics/Platforms/IGraphicsIOS_view.mm softlotus_detach_canvas)
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/IGraphicsIOS_view.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
else()
  set(au_sdk iPlug2::AUv3)
  set(SOFTLOTUS_APP_ID "io.github.yasuyuki-baba.SoftLotus")
  set(au_sources_platform apple/MacViewController.mm apple/MacPresetFolder.mm)
  set(app_plist "${SOFTLOTUS_GENERATED}/SoftLotus-macOS-Info.plist")
  set(unit_plist "${SOFTLOTUS_GENERATED}/SoftLotus-AUv3-Info.plist")
  set(app_entitlements "${CMAKE_CURRENT_SOURCE_DIR}/apple/MacApp.entitlements")
  set(unit_entitlements "${CMAKE_CURRENT_SOURCE_DIR}/apple/MacUnit.entitlements")
  include(apple/MacIcon.cmake)
  list(APPEND app_resources "${icon}")

  # This build links the editor directly into the extension. The SDK normally
  # expects an additional AUv3Framework bundle for fonts on macOS.
  function(softlotus_unit_resources variable)
    set(paths "${${variable}}")
    softlotus_replace_exact(paths 2 "pBundle = [NSBundle bundleWithIdentifier:frameworkBundleID];"
      "pBundle = [NSBundle bundleWithIdentifier:frameworkBundleID] ?: [NSBundle bundleWithIdentifier:[NSString stringWithUTF8String:bundleID]];")
    set(${variable} "${paths}" PARENT_SCOPE)
  endfunction()
  softlotus_adapt_source(iPlug2::IPlug IPlug/IPlugPaths.mm softlotus_unit_resources)
endif()
include(apple/AudioUnit.cmake)

get_target_property(au_sources ${au_sdk} INTERFACE_SOURCES)
set_source_files_properties(${au_sources} ${au_sources_platform} PROPERTIES COMPILE_FLAGS "-fobjc-arc")
add_executable(SoftLotusUnit MACOSX_BUNDLE ${softlotus_sources} ${au_sources_platform})
iplug_add_target(SoftLotusUnit PRIVATE
  INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/resources"
  DEFINE OBJC_PREFIX=vSoftLotus SOFTLOTUS_UNIT_ID="${SOFTLOTUS_APP_ID}.AUv3"
  LINK ${au_sdk} ${IGRAPHICS_LIB} softlotus-dsp)
iplug_apply_objc_prefix_header(SoftLotusUnit)
target_link_options(SoftLotusUnit PRIVATE "-Wl,-e,_NSExtensionMain")
set_target_properties(SoftLotusUnit PROPERTIES
  CXX_STANDARD 20 OBJCXX_STANDARD 20
  XCODE_PRODUCT_TYPE com.apple.product-type.app-extension
  XCODE_EXPLICIT_FILE_TYPE wrapper.app-extension
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${SOFTLOTUS_APP_ID}.AUv3"
  XCODE_ATTRIBUTE_WRAPPER_EXTENSION appex
  XCODE_ATTRIBUTE_SKIP_INSTALL YES
  XCODE_ATTRIBUTE_APPLICATION_EXTENSION_API_ONLY YES
  XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${unit_entitlements}"
  BUNDLE_EXTENSION appex
  MACOSX_BUNDLE_INFO_PLIST "${unit_plist}")

set_source_files_properties(${app_resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(SoftLotus MACOSX_BUNDLE apple/App.swift ${app_resources})
target_compile_options(SoftLotus PRIVATE -parse-as-library)
target_link_libraries(SoftLotus PRIVATE "-framework AVFoundation" "-framework CoreAudioKit")
set_target_properties(SoftLotus PROPERTIES
  XCODE_GENERATE_SCHEME YES
  XCODE_ATTRIBUTE_SWIFT_VERSION 5.0
  XCODE_ATTRIBUTE_INSTALL_PATH /Applications
  XCODE_ATTRIBUTE_SKIP_INSTALL NO
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${SOFTLOTUS_APP_ID}"
  XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${app_entitlements}"
  XCODE_EMBED_APP_EXTENSIONS SoftLotusUnit
  XCODE_EMBED_APP_EXTENSIONS_CODE_SIGN_ON_COPY YES
  MACOSX_BUNDLE_INFO_PLIST "${app_plist}")
add_dependencies(SoftLotus SoftLotusUnit)

if(IOS)
  target_compile_definitions(SoftLotusUnit PRIVATE SOFTLOTUS_IPAD=1 APP_GROUP_ID="${group_id}")
  if(IPLUG2_IOS_PLATFORM STREQUAL "SIMULATOR")
    target_sources(SoftLotus PRIVATE tests/AUv3Checks.swift tests/ipad/Simulator.swift)
  endif()
  set_target_properties(SoftLotus PROPERTIES XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon)
  set_target_properties(SoftLotus SoftLotusUnit PROPERTIES
    XCODE_ATTRIBUTE_SUPPORTS_MACCATALYST NO XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2")
else()
  target_compile_definitions(SoftLotusUnit PRIVATE SOFTLOTUS_MAC_PRESET_FOLDER=1)
  target_sources(SoftLotus PRIVATE apple/MacAudio.swift apple/MacAudioHardware.swift
    apple/MacAudioSettings.swift apple/MacAudioPanel.swift apple/MacEditor.swift)
  target_link_libraries(SoftLotus PRIVATE "-framework CoreAudio" "-framework AudioToolbox")
  target_sources(SoftLotusUnit PRIVATE ${apple_fonts})
  set_target_properties(SoftLotus PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/out")
  if(NOT DEFINED CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY)
    set_target_properties(SoftLotus SoftLotusUnit PROPERTIES XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-")
  endif()
endif()

function(apple_notice path name)
  set(copy "${CMAKE_CURRENT_BINARY_DIR}/notices/${name}")
  configure_file("${path}" "${copy}" COPYONLY)
  set_source_files_properties("${copy}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/notices)
  target_sources(SoftLotus PRIVATE "${copy}")
endfunction()
apple_notice(../LICENSE GPL-3.0.txt)
apple_notice("${SOFTLOTUS_GENERATED}/SoftLotus.txt" SoftLotus.txt)
apple_notice("${IPLUG2_DIR}/LICENSE.txt" iPlug2.txt)
apple_notice(resources/iPlug2-dependencies.txt iPlug2-dependencies.txt)
apple_notice(resources/fonts/LICENSE-Roboto.txt Roboto.txt)
apple_notice(resources/fonts/LICENSE-MPLUS1p.txt MPLUS1p.txt)
apple_notice("${IPLUG2_DIR}/Dependencies/IGraphics/MetalNanoVG/LICENSE" MetalNanoVG.txt)
