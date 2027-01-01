# The container hosts its embedded AUv3. Only the extension links the DSP and editor.
enable_language(Swift)
include(IPlugAdaptations.cmake)
include(PresetParser.cmake)
include(apple/AudioUnit.cmake)

include(apple/Metadata.cmake)

# iPlug2 stops the display link on close but leaves the view attached.
function(softlotus_detach_canvas variable)
  set(view "${${variable}}")
  softlotus_replace_exact(view 1 "  mGraphics = nil;"
    "  [super removeFromSuperview];\n  mGraphics = nil;")
  set(${variable} "${view}" PARENT_SCOPE)
endfunction()
softlotus_adapt_source(iPlug2::IGraphics IGraphics/Platforms/IGraphicsIOS_view.mm softlotus_detach_canvas)
get_target_property(au_sources iPlug2::AUv3iOS INTERFACE_SOURCES)
set_source_files_properties(${au_sources} apple/ViewController.mm apple/PresetDirectory.mm
  "${CMAKE_CURRENT_BINARY_DIR}/IGraphicsIOS_view.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
add_executable(SoftLotusUnit MACOSX_BUNDLE ${softlotus_sources} apple/ViewController.mm apple/PresetDirectory.mm)
iplug_add_target(SoftLotusUnit PRIVATE
  INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/resources"
  DEFINE SOFTLOTUS_IPAD=1 OBJC_PREFIX=vSoftLotus APP_GROUP_ID="${group_id}"
         SOFTLOTUS_UNIT_ID="${SOFTLOTUS_APP_ID}.AUv3"
  LINK iPlug2::AUv3iOS ${IGRAPHICS_LIB} softlotus-dsp)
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
  XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_BINARY_DIR}/Unit.entitlements"
  BUNDLE_EXTENSION appex
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/apple/Unit.plist.in")

# iPlug2 looks for fonts in the containing app on iOS.
set(app_resources apple/Assets.xcassets apple/PrivacyInfo.xcprivacy
                  resources/fonts/Roboto-Regular.ttf resources/fonts/MPLUS1p-Regular.ttf)
set_source_files_properties(${app_resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(SoftLotus MACOSX_BUNDLE apple/App.swift ${app_resources})
if(IPLUG2_IOS_PLATFORM STREQUAL "SIMULATOR")
  target_sources(SoftLotus PRIVATE tests/ipad/Simulator.swift)
endif()
target_compile_options(SoftLotus PRIVATE -parse-as-library)
target_link_libraries(SoftLotus PRIVATE "-framework AVFoundation" "-framework CoreAudioKit")
set_target_properties(SoftLotus PROPERTIES
  XCODE_GENERATE_SCHEME YES
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
  XCODE_ATTRIBUTE_SWIFT_VERSION 5.0
  XCODE_ATTRIBUTE_INSTALL_PATH /Applications
  XCODE_ATTRIBUTE_SKIP_INSTALL NO
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${SOFTLOTUS_APP_ID}"
  XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_BINARY_DIR}/Host.entitlements"
  XCODE_EMBED_APP_EXTENSIONS SoftLotusUnit
  XCODE_EMBED_APP_EXTENSIONS_CODE_SIGN_ON_COPY YES
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/apple/App.plist.in")
set_target_properties(SoftLotus SoftLotusUnit PROPERTIES
  XCODE_ATTRIBUTE_SUPPORTS_MACCATALYST NO
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2")
add_dependencies(SoftLotus SoftLotusUnit)

function(ipad_notice path name)
  set(copy "${CMAKE_CURRENT_BINARY_DIR}/notices/${name}")
  configure_file("${path}" "${copy}" COPYONLY)
  set_source_files_properties("${copy}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/notices)
  target_sources(SoftLotus PRIVATE "${copy}")
endfunction()
ipad_notice(../LICENSE GPL-3.0.txt)
ipad_notice("${SOFTLOTUS_GENERATED}/SoftLotus.txt" SoftLotus.txt)
ipad_notice("${IPLUG2_DIR}/LICENSE.txt" iPlug2.txt)
ipad_notice(resources/iPlug2-dependencies.txt iPlug2-dependencies.txt)
ipad_notice(resources/fonts/LICENSE-Roboto.txt Roboto.txt)
ipad_notice(resources/fonts/LICENSE-MPLUS1p.txt MPLUS1p.txt)
ipad_notice("${IPLUG2_DIR}/Dependencies/IGraphics/MetalNanoVG/LICENSE" MetalNanoVG.txt)
