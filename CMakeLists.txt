cmake_minimum_required(VERSION 3.25)
include(SoftLotus/Version.cmake)
# Set the toolchain defaults before CMake enables any languages.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
    message(FATAL_ERROR "Use the Xcode generator for the iPad app and AUv3 extension")
  endif()
  set(CMAKE_OSX_DEPLOYMENT_TARGET "16.0" CACHE STRING "Minimum iPadOS version")
  set(IPLUG2_IOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}")
  set(IGRAPHICS_RENDERER METAL)
elseif(CMAKE_HOST_APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Supported macOS architecture" FORCE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "${SOFTLOTUS_MACOS_MIN}" CACHE STRING "Minimum macOS version" FORCE)
  set(IPLUG2_UNIVERSAL OFF CACHE BOOL "Build a universal binary" FORCE)
endif()
project(SoftLotus VERSION "${SOFTLOTUS_VERSION}" LANGUAGES C CXX)

include(CTest)

option(SOFTLOTUS_BUILD_PLUGIN "Build the native plug-ins and the containing app on Apple platforms" ON)
option(SOFTLOTUS_BUILD_STANDALONE "Build the optional iPlug2 standalone on Windows or Linux" OFF)
option(SOFTLOTUS_ENABLE_PLUGIN_VALIDATION "Enable pluginval/auval validation target" OFF)
option(SOFTLOTUS_ENABLE_BENCHMARK "Enable offline benchmark target" ON)
option(SOFTLOTUS_ENABLE_TESTS "Enable unit test target" ON)
option(SOFTLOTUS_ENABLE_TSAN "Instrument the plug-ins and test hosts with ThreadSanitizer" OFF)

if(SOFTLOTUS_ENABLE_TSAN)
  if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    message(FATAL_ERROR "ThreadSanitizer requires GCC or Clang on Linux, or Clang on macOS")
  endif()
  include(CheckCXXCompilerFlag)
  block()
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=thread)
    check_cxx_compiler_flag(-fsanitize=thread SOFTLOTUS_HAS_TSAN)
  endblock()
  if(NOT SOFTLOTUS_HAS_TSAN)
    message(FATAL_ERROR "The selected compiler cannot compile and link with -fsanitize=thread")
  endif()
  # A host must initialize the runtime before loading an instrumented module.
  # Include the DSP, adapter sources, modules and their test executables.
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=thread)
endif()

if(SOFTLOTUS_BUILD_PLUGIN)
  if(APPLE AND NOT XCODE)
    message(FATAL_ERROR "Use the Xcode generator to embed the Audio Unit extension (macOS: --preset macos-xcode)")
  endif()
  set(IPLUG2_DIR "$ENV{IPLUG2_DIR}" CACHE PATH "Path to a local iPlug2 framework with the VST3 and CLAP SDKs")
  option(IPLUG_DEPLOY_PLUGINS "Deploy built plugins into the local DAW search paths" OFF)
  if(SOFTLOTUS_ENABLE_TSAN AND (IPLUG_DEPLOY_PLUGINS OR SOFTLOTUS_ENABLE_PLUGIN_VALIDATION))
    message(FATAL_ERROR "Disable deployment and external validators when using ThreadSanitizer")
  endif()
  set(IPLUG2_CXX_STANDARD 20)

  if(NOT IPLUG2_DIR)
    set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules/iPlug2")
    if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
      message(FATAL_ERROR "Initialize iPlug2 with: git submodule update --init modules/iPlug2")
    endif()
    set(use_bundled_iplug2 TRUE)
  endif()
  if(use_bundled_iplug2 AND NOT IOS)
    include(FetchContent)
    FetchContent_Declare(vst3_sdk
      GIT_REPOSITORY https://github.com/steinbergmedia/vst3sdk.git
      GIT_TAG 9fad9770f2ae8542ab1a548a68c1ad1ac690abe0
      GIT_SUBMODULES base pluginterfaces public.sdk
      SOURCE_SUBDIR softlotus-fetch-only)
    # Pin compatible versions of the CLAP SDK and helpers for this iPlug2 fork.
    FetchContent_Declare(clap_sdk
      GIT_REPOSITORY https://github.com/free-audio/clap.git
      GIT_TAG 195b42a004144fab0b3cf95e9c067187d15365b7
      SOURCE_SUBDIR softlotus-fetch-only)
    FetchContent_Declare(clap_helpers
      GIT_REPOSITORY https://github.com/free-audio/clap-helpers.git
      GIT_TAG a380c978f429103e08afc1d17e9efbf3e3c96ee2
      SOURCE_SUBDIR softlotus-fetch-only)
    FetchContent_MakeAvailable(vst3_sdk clap_sdk clap_helpers)
    set(softlotus_sdk_root "${CMAKE_CURRENT_BINARY_DIR}/sdks")
    file(COPY "${clap_sdk_SOURCE_DIR}/include" "${clap_sdk_SOURCE_DIR}/LICENSE"
      DESTINATION "${softlotus_sdk_root}/CLAP_SDK")
    file(COPY "${clap_helpers_SOURCE_DIR}/include" "${clap_helpers_SOURCE_DIR}/LICENSE"
      DESTINATION "${softlotus_sdk_root}/CLAP_HELPERS")
    file(COPY
      "${vst3_sdk_SOURCE_DIR}/base"
      "${vst3_sdk_SOURCE_DIR}/pluginterfaces"
      "${vst3_sdk_SOURCE_DIR}/public.sdk"
      "${vst3_sdk_SOURCE_DIR}/LICENSE.txt"
      DESTINATION "${softlotus_sdk_root}/VST3_SDK"
      PATTERN ".git" EXCLUDE)
  endif()

  if(IOS AND NOT TARGET iPlug2::Extras::IWebViewControl)
    # The effect does not use the SDK's optional web view.
    add_library(iPlug2::Extras::IWebViewControl INTERFACE IMPORTED)
  endif()
  include("${IPLUG2_DIR}/iPlug2.cmake")
  if(DEFINED softlotus_sdk_root)
    # The pinned framework initializes each imported target once. Redirect only
    # VST3 and CLAP so other formats keep the framework's own dependencies.
    include("${IPLUG2_CMAKE_DIR}/IPlug.cmake")
    block(PROPAGATE VST3_SDK_DIR CLAP_SDK_DIR CLAP_HELPERS_DIR)
      set(IPLUG_DEPS_DIR "${softlotus_sdk_root}")
      include("${IPLUG2_CMAKE_DIR}/VST3.cmake")
      include("${IPLUG2_CMAKE_DIR}/CLAP.cmake")
    endblock()
  endif()
  find_package(iPlug2 REQUIRED)
endif()

# Keep stricter diagnostics local to targets built entirely from our sources.
function(softlotus_enable_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endfunction()

add_subdirectory(SoftLotus)

option(SOFTLOTUS_BUILD_AUDITION "Build the arpeggio audition renderer" OFF)
if(SOFTLOTUS_BUILD_AUDITION)
  add_executable(softlotus-audition tools/audition/AuditionRenderer.cpp)
  target_link_libraries(softlotus-audition PRIVATE softlotus-dsp)
  softlotus_enable_warnings(softlotus-audition)
  if(SOFTLOTUS_ENABLE_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME softlotus-audition-integration
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/audition/test_audition.py"
              "$<TARGET_FILE:softlotus-audition>")
    set_tests_properties(softlotus-audition-integration PROPERTIES TIMEOUT 180)
  endif()
endif()
