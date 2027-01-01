# Order is part of the host program interface. Keep existing slots stable.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(factory_files)
# Clean retired programs from incremental build packages.
foreach(name IN ITEMS "Mild Motion" "Pearly Chords" "Lush Strings" "Staccato Vibe" "Sweet Swirl" "Chords-Clouds"
                      "Warm Strings" "Symphonic Hall")
  file(REMOVE "${CMAKE_BINARY_DIR}/out/Factory/${name}.xml")
endforeach()
foreach(name IN ITEMS "Soft Lotus" "Lotus Choir" "Endless Bloom" "Prism Drift"
                      "Velvet Haze" "Crystal Rain")
  list(APPEND factory_files "${CMAKE_CURRENT_SOURCE_DIR}/resources/presets/${name}.xml")
endforeach()
set(embed_script "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_presets.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${embed_script}" ${factory_files})
execute_process(COMMAND "${Python3_EXECUTABLE}" "${embed_script}"
                        "${CMAKE_CURRENT_BINARY_DIR}/FactoryPresets.inc" "${CMAKE_BINARY_DIR}/out/Factory"
                        "${SOFTLOTUS_VERSION}" ${factory_files}
                COMMAND_ERROR_IS_FATAL ANY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}" "${SOFTLOTUS_GENERATED}")

add_library(softlotus-dsp STATIC dsp/EffectChain.cpp
  dsp/effects/Compressor.cpp
  dsp/effects/Equalizer.cpp
  dsp/effects/PreDelay.cpp
  dsp/effects/StereoDelay.cpp
  dsp/effects/Reverb.cpp
  dsp/effects/Choir.cpp
  dsp/effects/Symphonic.cpp)
target_compile_features(softlotus-dsp PUBLIC cxx_std_20)
# A host block can switch between tiled and single-sample processing. Keep
# multiply/add rounding identical in the kernels and their header templates.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
  target_compile_options(softlotus-dsp PUBLIC "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-ffp-contract=off>")
endif()
softlotus_enable_warnings(softlotus-dsp)
option(SOFTLOTUS_FORCE_SOFTWARE_FLUSH "Exercise software denormal handling even on CPUs with hardware flushing" OFF)
if(SOFTLOTUS_FORCE_SOFTWARE_FLUSH)
  target_compile_definitions(softlotus-dsp PUBLIC SOFTLOTUS_FORCE_SOFTWARE_FLUSH=1)
endif()
target_include_directories(softlotus-dsp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(softlotus-dsp PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(SOFTLOTUS_BUILD_PLUGIN)
  # Keep the outlined logo in the plug-in binary on every platform.
  set(logo_file "${CMAKE_CURRENT_SOURCE_DIR}/resources/SoftLotus.svg")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${logo_file}")
  file(READ "${logo_file}" logo_svg)
  file(CONFIGURE OUTPUT "${SOFTLOTUS_GENERATED}/SoftLotusLogo.h" CONTENT [=[
#pragma once
namespace softlotus::ui {
inline constexpr unsigned char logoSVG[] = R"svg(@logo_svg@)svg";
}
]=] @ONLY)

  set(BABAB_VST_LOGO "${PROJECT_SOURCE_DIR}/docs/licenses/vst-compatible.png")
  include(ui/about/AboutAssets.cmake)
  set_property(SOURCE ui/Editor.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/about")

  set(softlotus_formats VST3 CLAP AU)
  if(SOFTLOTUS_BUILD_STANDALONE)
    list(APPEND softlotus_formats APP)
  endif()
  set(font_notices "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/LICENSE-Roboto.txt"
                   "${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/LICENSE-MPLUS1p.txt")
  set(softlotus_sources SoftLotus.cpp SoftLotus.h config.h resources/resource.h
                        state/SessionState.cpp ui/Editor.cpp ui/PresetActions.cpp)
  if(IOS)
    include(apple/Targets.cmake)
    return()
  endif()
  iplug_add_plugin(SoftLotus
    SOURCES ${softlotus_sources}
    RESOURCES resources/fonts/Roboto-Regular.ttf resources/fonts/MPLUS1p-Regular.ttf ${font_notices}
    RC_INCLUDE_DIRS "${SOFTLOTUS_GENERATED}"
    FORMATS ${softlotus_formats}
    LINK softlotus-dsp)
  # iPlug2 creates its AUv2 interface during iplug_add_plugin. Adapt the
  # interface sources once all requested formats have been configured.
  include(IPlugAdaptations.cmake)
  include(PresetParser.cmake)
  if(APPLE)
    foreach(format IN ITEMS AU CLAP VST3 macOS)
      string(TOLOWER "${format}" suffix)
      if(format STREQUAL "macOS")
        set(suffix app)
      endif()
      if(TARGET SoftLotus-${suffix})
        set_property(TARGET SoftLotus-${suffix} PROPERTY MACOSX_BUNDLE_INFO_PLIST
          "${SOFTLOTUS_GENERATED}/SoftLotus-${format}-Info.plist")
        if(NOT suffix STREQUAL "app")
          # Multi-config generators otherwise append Release/ to the bundle path.
          set_property(TARGET SoftLotus-${suffix} PROPERTY LIBRARY_OUTPUT_DIRECTORY_RELEASE
            "${CMAKE_BINARY_DIR}/out")
          if(XCODE)
            if(NOT DEFINED CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY)
              set_property(TARGET SoftLotus-${suffix} PROPERTY XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-")
            endif()
          else()
            # The Apple Silicon linker signs the executable alone. Seal the resources too.
            add_custom_command(TARGET SoftLotus-${suffix} POST_BUILD
              COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:SoftLotus-${suffix}>"
              VERBATIM)
          endif()
        endif()
      endif()
    endforeach()
  endif()
  if(NOT TARGET SoftLotus-vst3)
    message(FATAL_ERROR "The iPlug2 VST3 SDK is missing or incomplete in ${VST3_SDK_DIR}")
  endif()
  if(NOT TARGET SoftLotus-clap OR NOT IPLUG2_CLAP_SUPPORTED)
    message(FATAL_ERROR "Check the CLAP SDK at ${CLAP_SDK_DIR} and helpers at ${CLAP_HELPERS_DIR}")
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Release archives ship the build-tree modules directly.
    set_target_properties(SoftLotus-vst3 SoftLotus-clap PROPERTIES SKIP_BUILD_RPATH TRUE)
  endif()
  # Keep a reference for the verifier even when using an external iPlug2 checkout.
  function(softlotus_sdk_notice name source)
    configure_file("${source}" "${SOFTLOTUS_GENERATED}/${name}.txt" COPYONLY)
    install(FILES "${source}" DESTINATION licenses RENAME "${name}.txt" COMPONENT notices)
  endfunction()
  install(FILES "${SOFTLOTUS_GENERATED}/SoftLotus.txt" DESTINATION licenses COMPONENT notices)
  install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME GPL-3.0.txt COMPONENT notices)
  if(APPLE)
    softlotus_sdk_notice(MetalNanoVG "${IPLUG2_DIR}/Dependencies/IGraphics/MetalNanoVG/LICENSE")
  endif()
  softlotus_sdk_notice(iPlug2 "${IPLUG2_DIR}/LICENSE.txt")
  softlotus_sdk_notice(VST3 "${VST3_SDK_DIR}/LICENSE.txt")
  softlotus_sdk_notice(CLAP "${CLAP_SDK_DIR}/LICENSE")
  softlotus_sdk_notice(CLAP-helpers "${CLAP_HELPERS_DIR}/LICENSE")
  install(FILES resources/iPlug2-dependencies.txt ${font_notices}
          "${PROJECT_SOURCE_DIR}/docs/licenses/vst-compatible.png" DESTINATION licenses COMPONENT notices)

  target_compile_definitions(SoftLotus-vst3 PRIVATE VST3_PRESET_LIST=1)
  if(WIN32)
    add_custom_command(TARGET SoftLotus-clap POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE:SoftLotus-clap>.resources"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${font_notices} "$<TARGET_FILE:SoftLotus-clap>.resources"
      VERBATIM)
    add_custom_command(TARGET SoftLotus-vst3 POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${font_notices} "$<TARGET_FILE_DIR:SoftLotus-vst3>/../Resources"
      VERBATIM)
  endif()

  if(SOFTLOTUS_ENABLE_PLUGIN_VALIDATION)
    set(isolated_host "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_host.py")
    find_program(SOFTLOTUS_PLUGINVAL_EXECUTABLE NAMES pluginval REQUIRED
      HINTS /Applications/pluginval.app/Contents/MacOS "$ENV{HOME}/Applications/pluginval.app/Contents/MacOS")
    if(APPLE)
      set(softlotus_vst3_bundle "$<TARGET_BUNDLE_DIR:SoftLotus-vst3>")
    else()
      set(softlotus_vst3_bundle "${CMAKE_BINARY_DIR}/out/SoftLotus.vst3")
    endif()
    add_custom_target(softlotus-validate
      COMMAND "${CMAKE_COMMAND}" -E echo "Validating VST3 with pluginval"
      COMMAND ${isolated_host} "${SOFTLOTUS_PLUGINVAL_EXECUTABLE}" --validate "${softlotus_vst3_bundle}"
              --strictness-level 5 --skip-gui-tests --timeout-ms 120000
      DEPENDS SoftLotus-vst3 USES_TERMINAL VERBATIM)

    if(APPLE)
      find_program(SOFTLOTUS_AUVAL_EXECUTABLE NAMES auval REQUIRED PATHS /usr/bin)
      if(IPLUG_DEPLOY_PLUGINS)
        message(FATAL_ERROR "Disable IPLUG_DEPLOY_PLUGINS before running temporary Audio Unit validation")
      endif()
      add_dependencies(softlotus-validate SoftLotus-au)
      add_custom_command(TARGET softlotus-validate POST_BUILD
        COMMAND ${isolated_host} /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/validate-audio-unit.sh"
                "$<TARGET_BUNDLE_DIR:SoftLotus-au>" "${SOFTLOTUS_AUVAL_EXECUTABLE}"
                "${SOFTLOTUS_PLUGINVAL_EXECUTABLE}" aufx Slts BABA
        VERBATIM)
    endif()
  endif()
endif()

# Keep the command-line tools at the top level of the build directory.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(SOFTLOTUS_ENABLE_BENCHMARK)
  add_executable(softlotus-hall-transitions bench/HallTransitions.cpp)
  target_link_libraries(softlotus-hall-transitions PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-hall-transitions)
  add_executable(softlotus-stability bench/Stability.cpp)
  target_link_libraries(softlotus-stability PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-stability)
  add_executable(softlotus-benchmark bench/ProcessorBenchmark.cpp
    bench/TimingBenchmark.cpp bench/BehaviorBenchmark.cpp)
  target_link_libraries(softlotus-benchmark PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-benchmark)
  add_custom_target(softlotus-benchmark-run
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/benchmarks"
    COMMAND softlotus-benchmark --output "${CMAKE_BINARY_DIR}/benchmarks/metrics.csv"
    DEPENDS softlotus-benchmark USES_TERMINAL)
  add_custom_target(softlotus-behavior-run
    COMMAND softlotus-benchmark --behavior-only
      --render-dir "${CMAKE_BINARY_DIR}/behavior/audio"
      --checklist "${CMAKE_BINARY_DIR}/behavior/listening-checklist.md"
      --behavior-report "${CMAKE_BINARY_DIR}/behavior/behavior-report.md"
    DEPENDS softlotus-benchmark USES_TERMINAL VERBATIM)
endif()

if(SOFTLOTUS_ENABLE_TESTS)
  add_test(NAME softlotus-embed-presets COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_embed_presets.py")
  if(SOFTLOTUS_BUILD_PLUGIN)
    add_executable(softlotus-preset-tests tests/PresetTests.cpp)
    target_include_directories(softlotus-preset-tests PRIVATE "${IPLUG2_DIR}/WDL")
    target_compile_features(softlotus-preset-tests PRIVATE cxx_std_20)
    add_test(NAME softlotus-presets COMMAND softlotus-preset-tests)
    add_executable(softlotus-session-tests tests/SessionXMLTests.cpp)
    target_include_directories(softlotus-session-tests PRIVATE "${IPLUG2_DIR}/WDL")
    target_compile_features(softlotus-session-tests PRIVATE cxx_std_20)
    add_test(NAME softlotus-session-xml COMMAND softlotus-session-tests)
  endif()
  add_executable(softlotus-ipad-layout-tests tests/IPadLayout.cpp)
  target_compile_features(softlotus-ipad-layout-tests PRIVATE cxx_std_20)
  softlotus_enable_warnings(softlotus-ipad-layout-tests)
  add_test(NAME softlotus-ipad-layout COMMAND softlotus-ipad-layout-tests)
  add_executable(softlotus-ipad-automation-tests tests/ipad/Automation.cpp)
  target_link_libraries(softlotus-ipad-automation-tests PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-ipad-automation-tests)
  add_test(NAME softlotus-ipad-automation COMMAND softlotus-ipad-automation-tests)
  add_test(NAME softlotus-ipad-bundle COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ipad/Bundle.py")
  find_package(Threads REQUIRED)
  add_executable(softlotus-thread-tests tests/ThreadTests.cpp)
  target_compile_features(softlotus-thread-tests PRIVATE cxx_std_20)
  target_link_libraries(softlotus-thread-tests PRIVATE Threads::Threads)
  softlotus_enable_warnings(softlotus-thread-tests)
  add_test(NAME softlotus-threads COMMAND softlotus-thread-tests)
  set_tests_properties(softlotus-threads PROPERTIES TIMEOUT 30 LABELS concurrency)

  add_executable(softlotus-tests
    tests/ProcessorTests.cpp
    tests/TailTests.cpp
    tests/VisualizationTests.cpp
    tests/FactoryTests.cpp
    tests/DelayTests.cpp
    tests/SymphonicTests.cpp
    tests/DynamicsTests.cpp
    tests/ReverbTests.cpp
    tests/RoutingTests.cpp
    tests/SimdTests.cpp)
  target_link_libraries(softlotus-tests PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-tests)
  # Keep the documented portable build target sufficient for a full CTest run.
  add_dependencies(softlotus-tests softlotus-thread-tests
    softlotus-ipad-layout-tests softlotus-ipad-automation-tests)
  add_custom_target(softlotus-test-run
    COMMAND softlotus-tests COMMAND softlotus-thread-tests
    COMMAND softlotus-ipad-layout-tests COMMAND softlotus-ipad-automation-tests
    DEPENDS softlotus-tests USES_TERMINAL)
  add_test(NAME softlotus-adapters
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/AdapterTests.cmake")
  add_test(NAME softlotus-release
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_release.py")
  add_test(NAME softlotus-benchmark-comparison
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_compare_benchmarks.py")
  # Native builds include the benchmark. Portable test-only builds may omit it.
  if(SOFTLOTUS_BUILD_PLUGIN AND TARGET softlotus-benchmark)
    set_tests_properties(softlotus-benchmark-comparison PROPERTIES
      ENVIRONMENT "SOFTLOTUS_BENCHMARK_EXE=$<TARGET_FILE:softlotus-benchmark>")
  endif()
  add_test(NAME softlotus-unit COMMAND softlotus-tests)
  if(SOFTLOTUS_ENABLE_TSAN)
    set_tests_properties(softlotus-unit PROPERTIES TIMEOUT 900)
  else()
    set_tests_properties(softlotus-unit PROPERTIES TIMEOUT 180)
  endif()
endif()

function(softlotus_host_test format)
  add_test(NAME softlotus-${format} COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_host.py" "$<TARGET_FILE:softlotus-${format}-tests>" ${ARGN})
  set_tests_properties(softlotus-${format} PROPERTIES TIMEOUT 30)
  if(NOT format STREQUAL "au")
    set_tests_properties(softlotus-${format} PROPERTIES LABELS concurrency)
  endif()

  if(SOFTLOTUS_ENABLE_BENCHMARK AND (format STREQUAL "vst3" OR format STREQUAL "clap"))
    # Run the formats serially, after all test executables and modules have linked.
    if(NOT TARGET softlotus-host-benchmark-run)
      add_custom_target(softlotus-host-benchmark-run)
    endif()
    add_dependencies(softlotus-host-benchmark-run softlotus-${format}-tests)
    add_custom_command(TARGET softlotus-host-benchmark-run POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E env "SOFTLOTUS_HOST_BENCHMARK=${CMAKE_BINARY_DIR}/benchmarks/host"
        "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_host.py"
        "$<TARGET_FILE:softlotus-${format}-tests>" ${ARGN}
      VERBATIM)
  endif()
endfunction()

if(SOFTLOTUS_ENABLE_TESTS AND TARGET SoftLotus-vst3 AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  add_executable(softlotus-vst3-tests
    tests/VST3Tests.cpp
    "${VST3_SDK_DIR}/pluginterfaces/base/coreiids.cpp"
    "${VST3_SDK_DIR}/pluginterfaces/base/funknown.cpp"
    "${VST3_SDK_DIR}/public.sdk/source/common/memorystream.cpp")
  target_include_directories(softlotus-vst3-tests PRIVATE "${VST3_SDK_DIR}" "${IPLUG2_DIR}/WDL")
  target_link_libraries(softlotus-vst3-tests PRIVATE Threads::Threads)
  target_compile_features(softlotus-vst3-tests PRIVATE cxx_std_20)
  if(WIN32)
    target_compile_definitions(softlotus-vst3-tests PRIVATE NOMINMAX)
    target_link_libraries(softlotus-vst3-tests PRIVATE ole32)
    if(MINGW)
      target_link_options(softlotus-vst3-tests PRIVATE -municode)
    endif()
  else()
    target_link_libraries(softlotus-vst3-tests PRIVATE ${CMAKE_DL_LIBS})
  endif()
  add_dependencies(softlotus-vst3-tests SoftLotus-vst3)
  softlotus_host_test(vst3 "$<TARGET_FILE:SoftLotus-vst3>")
endif()

if(SOFTLOTUS_ENABLE_TESTS AND APPLE AND TARGET SoftLotus-au)
  add_executable(softlotus-au-tests tests/AUStateTests.cpp)
  target_compile_features(softlotus-au-tests PRIVATE cxx_std_20)
  target_include_directories(softlotus-au-tests PRIVATE "${IPLUG2_DIR}/WDL")
  target_link_libraries(softlotus-au-tests PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
  add_dependencies(softlotus-au-tests SoftLotus-au)
  softlotus_host_test(au "$<TARGET_FILE:SoftLotus-au>")
endif()

if(SOFTLOTUS_ENABLE_TESTS AND TARGET SoftLotus-clap)
  add_executable(softlotus-clap-tests tests/CLAPTests.cpp)
  target_include_directories(softlotus-clap-tests PRIVATE "${CLAP_SDK_DIR}/include" "${IPLUG2_DIR}/WDL")
  target_compile_features(softlotus-clap-tests PRIVATE cxx_std_20)
  if(WIN32)
    target_compile_definitions(softlotus-clap-tests PRIVATE NOMINMAX)
  endif()
  target_link_libraries(softlotus-clap-tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  add_dependencies(softlotus-clap-tests SoftLotus-clap)
  set(clap_plugin_path "$<TARGET_FILE:SoftLotus-clap>")
  if(APPLE)
    set(clap_plugin_path "$<TARGET_BUNDLE_DIR:SoftLotus-clap>")
  endif()
  softlotus_host_test(clap "$<TARGET_FILE:SoftLotus-clap>" "${clap_plugin_path}")
endif()

if(SOFTLOTUS_ENABLE_TESTS AND TARGET SoftLotus-clap AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  option(SOFTLOTUS_TEST_EDITOR "Exercise the Linux plug-in editors in private Xvfb displays" OFF)
  if(SOFTLOTUS_TEST_EDITOR)
    find_program(SOFTLOTUS_XVFB Xvfb REQUIRED)
    find_package(X11 REQUIRED COMPONENTS Xtst)
    find_package(OpenGL REQUIRED)
    find_library(SOFTLOTUS_TEST_EGL EGL REQUIRED)
    add_executable(softlotus-editor-tests tests/EditorTests.cpp)
    target_compile_features(softlotus-editor-tests PRIVATE cxx_std_20)
    target_include_directories(softlotus-editor-tests PRIVATE "${CLAP_SDK_DIR}/include" "${IPLUG2_DIR}/WDL")
    target_link_libraries(softlotus-editor-tests PRIVATE Threads::Threads X11::X11 X11::Xtst
      OpenGL::GL ${SOFTLOTUS_TEST_EGL} ${CMAKE_DL_LIBS})
    add_dependencies(softlotus-editor-tests SoftLotus-clap)
    add_test(NAME softlotus-editor COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_editor.py" "${SOFTLOTUS_XVFB}"
      "$<TARGET_FILE:softlotus-editor-tests>" "${clap_plugin_path}")
    # Allow the full software-rendered interaction test to finish on shared
    # runners. Keep the short graphics scenarios on their own tighter limit.
    set_tests_properties(softlotus-editor PROPERTIES TIMEOUT 210 LABELS concurrency)
    if(IGRAPHICS_BACKEND STREQUAL "NANOVG" AND IGRAPHICS_RENDERER STREQUAL "GL3")
      # Exercise both host attachment paths, including a current GLX context
      # where NanoVG cannot compile the shaders needed for the first frame.
      function(softlotus_graphics_test format host scenario)
        set(test "softlotus-editor-${format}-${scenario}")
        add_test(NAME ${test} COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_editor.py" "${SOFTLOTUS_XVFB}"
          "$<TARGET_FILE:${host}>" "$<TARGET_FILE:SoftLotus-${format}>" "--${scenario}")
        set_tests_properties(${test} PROPERTIES TIMEOUT 30 LABELS graphics)
      endfunction()
      target_compile_definitions(softlotus-vst3-tests PRIVATE SOFTLOTUS_TEST_EDITOR)
      target_link_libraries(softlotus-vst3-tests PRIVATE X11::X11 X11::Xtst OpenGL::GL ${SOFTLOTUS_TEST_EGL})
      foreach(scenario IN ITEMS reject-indirect reject-indirect-allowed
                                reject-indirect-multiscreen reject-indirect-multiscreen-allowed
                                reject-glx-fallback reject-glx-fallback-allowed
                                reject-glx-fallback-multiscreen reject-glx-fallback-multiscreen-allowed
                                reject-other-screen reject-mixed-depth reject-no-glx reject-gl31 reject-glsl140
                                reject-stale-parent reject-zero-parent
                                destroy-parent destroy-parent-tick destroy-parent-scale
                                host-egl host-gles restore-size deny-resize)
        softlotus_graphics_test(clap softlotus-editor-tests ${scenario})
        softlotus_graphics_test(vst3 softlotus-vst3-tests ${scenario})
      endforeach()
      softlotus_graphics_test(vst3 softlotus-vst3-tests accept-gl32)
      softlotus_graphics_test(vst3 softlotus-vst3-tests accept-multiscreen)
      softlotus_graphics_test(vst3 softlotus-vst3-tests accept-mixed-depth)
      softlotus_graphics_test(vst3 softlotus-vst3-tests destroy-parent-size)
      softlotus_graphics_test(vst3 softlotus-vst3-tests session)
      softlotus_graphics_test(clap softlotus-editor-tests text-entry)
      softlotus_graphics_test(clap softlotus-editor-tests preset-names)
      set_tests_properties(softlotus-editor-clap-text-entry PROPERTIES TIMEOUT 90
        ENVIRONMENT "SOFTLOTUS_EDITOR_TIMEOUT=75")
      softlotus_graphics_test(clap softlotus-editor-tests reparent)
      softlotus_graphics_test(clap softlotus-editor-tests hidden-size)
      softlotus_graphics_test(clap softlotus-editor-tests floating)
    endif()
    if(SOFTLOTUS_ENABLE_TSAN)
      # Single-thread only the software renderer. The editor and audio worker
      # still overlap. Keep the system font library exceptions local to Xvfb.
      set_tests_properties(softlotus-editor PROPERTIES TIMEOUT 330
        ENVIRONMENT "LP_NUM_THREADS=0;SOFTLOTUS_EDITOR_TIMEOUT=300"
        ENVIRONMENT_MODIFICATION
          "TSAN_OPTIONS=string_append::suppressions=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/gtk.tsan.supp\"")
    endif()
  endif()
endif()
