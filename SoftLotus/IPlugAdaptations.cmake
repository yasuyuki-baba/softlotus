include("${CMAKE_CURRENT_LIST_DIR}/AdaptSource.cmake")

# Adapt only build-tree copies. Leave the submodule and external checkouts intact.
function(softlotus_adapt_source target path)
  set(original "${IPLUG2_DIR}/${path}")
  get_target_property(sources ${target} INTERFACE_SOURCES)
  if(NOT original IN_LIST sources)
    message(FATAL_ERROR "Expected ${original} in ${target} sources")
  endif()
  get_filename_component(name "${path}" NAME)
  set(copy "${CMAKE_CURRENT_BINARY_DIR}/${name}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
  file(READ "${original}" source)
  if(ARGC EQUAL 3)
    cmake_language(CALL "${ARGV2}" source)
  else()
    softlotus_replace_exact(source 1 "${ARGV2}" "${ARGV3}")
    set(source "#include \"ParameterText.h\"\n${source}")
  endif()
  file(CONFIGURE OUTPUT "${copy}" CONTENT "// Adapted by Soft Lotus from iPlug2 @path@.\n@source@" @ONLY)
  list(REMOVE_ITEM sources "${original}")
  set_property(TARGET ${target} PROPERTY INTERFACE_SOURCES "${sources};${copy}")
endfunction()

# All hosts and IGraphics call IParam::StringToValue.
softlotus_adapt_source(iPlug2::IPlug IPlug/IPlugParameter.cpp
  "v = atof(str);" "v = softlotus::parseParameterText(str, GetLabel()).value_or(Value());")

# NanoVG's GL3 renderer compiles GLSL 1.50 shaders. A current GLX context
# alone does not guarantee they can be compiled. Leave initialized false on
# failure so iPlug2 releases the GLX and X11 resources and rejects the view.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND IGRAPHICS_BACKEND STREQUAL "NANOVG"
   AND IGRAPHICS_RENDERER STREQUAL "GL3")
  target_sources(iPlug2::IGraphics INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/ui/LinuxEditor.cpp")
  include(LinuxEditor.cmake)
  include(LinuxResize.cmake)
  softlotus_adapt_source(iPlug2::IGraphics IGraphics/IGraphics.cpp softlotus_adapt_linux_resize)
  if(TARGET SoftLotus-vst3)
    softlotus_adapt_source(iPlug2::VST3 IPlug/VST3/IPlugVST3.cpp softlotus_adapt_linux_vst3_resize)
  endif()
  softlotus_adapt_source(iPlug2::IGraphics IGraphics/Platforms/IGraphicsLinux.cpp softlotus_adapt_linux_editor)
  softlotus_adapt_source(iPlug2::IGraphics IGraphics/IGraphicsEditorDelegate.cpp softlotus_adapt_linux_scale)
endif()
include(TextEntry.cmake)

# The pinned CLAP adapter owns a private queue shared by process and flush.
# Compile its cpp beside the adapted header so quoted includes use the same
# definition as the plug-in, including when an external IPLUG2_DIR is used.
if(IPLUG2_CLAP_SUPPORTED AND NOT IOS)
  set(clap_header "${IPLUG2_DIR}/IPlug/CLAP/IPlugCLAP.h")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${clap_header}")
  file(READ "${clap_header}" adapted)
  softlotus_replace_exact(adapted 1 "IPlugQueue<ParamToHost> mParamValuesToHost"
    [=[protected:
  void SupersedePendingValues(uint64_t lanes = ~uint64_t{0}) { mParamValuesToHost.supersedeValues(lanes); }
  bool TakeFlushRetry() { return mParamValuesToHost.takeRetryRequest(); }
  // Allow the plug-in to defer host automation until its sample offset.
  clap_process_status ProcessClapAudio(const clap_process* block) noexcept { return IPlugCLAP::process(block); }
  void FlushClapOutput(const clap_output_events* events) noexcept { ProcessOutputParams(events); }
  void RestartClapTail() noexcept { mTailCount = 0; }
  void FlushClapTail(int samples) noexcept
  {
    if (samples == GetTailSize()) return;
    // Notify now and consume any pending notification from reset().
    IPlugProcessor::SetTailSize(samples);
    mTailUpdate = false;
    GetClapHost().tailChanged();
  }
private:
  softlotus::ClapEdits<ParamToHost> mParamValuesToHost]=])
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/IPlugCLAP.h"
    CONTENT "// Adapted by Soft Lotus from iPlug2 IPlug/CLAP/IPlugCLAP.h.\n#include \"ClapEdits.h\"\n@adapted@" @ONLY)
  include(ClapProcessing.cmake)
  include(ClapEditor.cmake)
  function(softlotus_adapt_clap variable)
    set(contents "${${variable}}")
    softlotus_adapt_clap_processing(contents)
    softlotus_adapt_clap_editor(contents)
    if(COMMAND softlotus_adapt_linux_clap_resize)
      softlotus_adapt_linux_clap_resize(contents)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      # set_parent is for embedding only. Reopening a visible editor would
      # lose its original X11 connection and leave a child behind. hide()
      # closes the embedded view, after which the host can change parents.
      softlotus_replace_exact(contents 1 [=[  if (mX11Floating)
    return false;
#endif
#if defined OS_MAC
  return GUIWindowAttach(pWindow->cocoa);]=]
        [=[  if (mX11Floating || !pWindow->api || strcmp(pWindow->api, CLAP_WINDOW_API_X11) || !pWindow->x11)
    return false;
  if (mGUIOpen)
    return mWindow == reinterpret_cast<void*>(static_cast<uintptr_t>(pWindow->x11));
#endif
#if defined OS_MAC
  return GUIWindowAttach(pWindow->cocoa);]=])
    endif()
    set(${variable} "${contents}" PARENT_SCOPE)
  endfunction()
  softlotus_adapt_source(iPlug2::CLAP IPlug/CLAP/IPlugCLAP.cpp softlotus_adapt_clap)
endif()

# AU bypass skips SoftLotus::ProcessBlock. Sanitize the dry signal even for
# in-place buffers and duplicate the connected input for mono-to-stereo.
function(softlotus_adapt_bypass variable)
  set(original [=[  else
    IPlugProcessor::ProcessBlock(mScratchData[ERoute::kInput].Get(), mScratchData[ERoute::kOutput].Get(), nFrames);]=])
  set(adapted "${${variable}}")
  softlotus_replace_exact(adapted 1 "${original}" [=[  else
  {
    const auto inputs = mScratchData[ERoute::kInput].Get();
    auto** outputs = mScratchData[ERoute::kOutput].Get();
    const int connected = NInChansConnected();
    const int first = IsChannelConnected(ERoute::kInput, 0) ? 0 : 1;
    for (int channel = 0; channel < MaxNChannels(ERoute::kOutput); ++channel)
    {
      if (!IsChannelConnected(ERoute::kOutput, channel)) continue;
      const auto* dry = connected ? inputs[connected == 1 ? first : channel] : nullptr;
      for (int i = 0; i < nFrames; ++i)
        outputs[channel][i] = dry && std::isfinite(dry[i]) ? dry[i] : sample{};
    }
  }]=])
  set(${variable} "#include <cmath>\n${adapted}" PARENT_SCOPE)
endfunction()
softlotus_adapt_source(iPlug2::IPlug IPlug/IPlugProcessor.cpp softlotus_adapt_bypass)

if(APPLE AND NOT IOS)
  if(NOT TARGET SoftLotus-au OR NOT TARGET iPlug2::AUv2)
    message(FATAL_ERROR "Configure the SoftLotus AU target before adapting the iPlug2 AUv2 sources")
  endif()
  # AU hosts may query TailTime before the next idle tick. Keep notification
  # delivery on the main thread while querying the live parameters on demand.
  set(au_header "${IPLUG2_DIR}/IPlug/AUv2/IPlugAU.h")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${au_header}")
  file(READ "${au_header}" adapted)
  softlotus_replace_exact(adapted 1 "  void InformListeners(" [=[protected:
  virtual double GetAUTailTime() const = 0;
  virtual AUPreset GetAUPreset() const = 0;
  virtual OSStatus SetAUCustomPreset(CFStringRef name) = 0;
  void InformHostOfTailChange() { InformListeners(kAudioUnitProperty_TailTime, kAudioUnitScope_Global); }
  void InformHostOfSessionChange() { InformListeners(kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global); }
private:
  void InformListeners(]=])
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/IPlugAU.h"
    CONTENT "// Adapted by Soft Lotus from iPlug2 IPlug/AUv2/IPlugAU.h.\n@adapted@" @ONLY)
  function(softlotus_adapt_au variable)
    set(result "${${variable}}")
    softlotus_replace_exact(result 1 [=[        if (GetTailIsInfinite())
          *((Float64*) pData) = std::numeric_limits<double>::infinity();
        else
          *((Float64*) pData) = static_cast<double>(GetTailSize()) / GetSampleRate();]=]
      "        *((Float64*) pData) = GetAUTailTime();")
    # PresentPreset and ClassInfo must expose the same sound. The caller
    # owns the name returned by GetAUPreset, including a user preset name.
    softlotus_replace_exact(result 1 [=[        pAUPreset->presetNumber = GetCurrentPresetIdx();
        const char* name = GetPresetName(pAUPreset->presetNumber);
        pAUPreset->presetName = CFStringCreateWithCString(0, name, kCFStringEncodingUTF8);]=]
      [=[        *pAUPreset = GetAUPreset();
        if (!pAUPreset->presetName) return kAudioUnitErr_InvalidPropertyValue;]=])
    softlotus_replace_exact(result 1 "  PutStrInDict(pDict, kAUPresetNameKey, GetPresetName(GetCurrentPresetIdx()));"
      [=[  const auto preset = GetAUPreset();
  if (!preset.presetName) { CFRelease(pDict); return kAudioUnitErr_InvalidPropertyValue; }
  CFDictionarySetValue(pDict, CFSTR(kAUPresetNameKey), preset.presetName);
  if (preset.presetNumber < 0) CFDictionarySetValue(pDict, CFSTR("SoftLotusCustomPreset"), kCFBooleanTrue);
  CFRelease(preset.presetName);]=])
    # OnPresetsModified and SetState notify only after a successful recall.
    softlotus_replace_exact(result 1 "  InformListeners(propID, scope);"
      [=[  if (propID != kAudioUnitProperty_PresentPreset && propID != kAudioUnitProperty_CurrentPreset
      && propID != kAudioUnitProperty_ClassInfo)
    InformListeners(propID, scope);]=])
    softlotus_replace_exact(result 1 [=[      int presetIdx = ((AUPreset*) pData)->presetNumber;
      RestorePreset(presetIdx);]=]
      [=[      if (!pData) return kAudioUnitErr_InvalidPropertyValue;
      const auto& preset = *static_cast<const AUPreset*>(pData);
      if (preset.presetNumber < 0)
      {
        const auto status = SetAUCustomPreset(preset.presetName);
        if (status != noErr) return status;
      }
      else if (!RestorePreset(preset.presetNumber)) return kAudioUnitErr_InvalidPropertyValue;
      if (propID == kAudioUnitProperty_CurrentPreset) InformListeners(propID, scope);]=])
    # A null inValue asks for the current value. The other form formats a
    # caller-supplied value without changing the parameter.
    softlotus_replace_exact(result 1 [=[        ENTER_PARAMS_MUTEX
        GetParam(pSFV->inParamID)->GetDisplay(*(pSFV->inValue), false, mParamDisplayStr);]=]
      [=[        if (pSFV->inParamID >= static_cast<AudioUnitParameterID>(NParams())) return kAudioUnitErr_InvalidParameter;
        ENTER_PARAMS_MUTEX
        const auto* param = GetParam(pSFV->inParamID);
        if (pSFV->inValue) param->GetDisplay(*pSFV->inValue, false, mParamDisplayStr);
        else param->GetDisplay(mParamDisplayStr);]=])
    softlotus_replace_exact(result 1 "          CStrLocal cStr(pVFS->inString);"
      [=[          if (pVFS->inParamID >= static_cast<AudioUnitParameterID>(NParams())) return kAudioUnitErr_InvalidParameter;
          CStrLocal cStr(pVFS->inString);]=])
    # Each block starts with a fresh ITimeInfo. Preserve the last valid tempo
    # when the host omits its callback, returns an error or supplies invalid data.
    softlotus_replace_exact(result 1 [=[  if (mHostCallbacks.beatAndTempoProc)
  {
    double currentBeat = 0.0, tempo = 0.0;
    mHostCallbacks.beatAndTempoProc(mHostCallbacks.hostUserData, &currentBeat, &tempo);

    if (tempo > 0.0)
      timeInfo.mTempo = tempo;]=]
      [=[  timeInfo.mTempo = GetTempo();
  if (mHostCallbacks.beatAndTempoProc)
  {
    double currentBeat = 0.0, tempo = 0.0;
    const auto status = mHostCallbacks.beatAndTempoProc(mHostCallbacks.hostUserData, &currentBeat, &tempo);
    if (status != noErr)
      currentBeat = 0.0;
    else if (std::isfinite(tempo) && tempo > 0.0)
      timeInfo.mTempo = tempo;]=])
    set(${variable} "#include <cmath>\n${result}" PARENT_SCOPE)
  endfunction()
  softlotus_adapt_source(iPlug2::AUv2 IPlug/AUv2/IPlugAU.cpp softlotus_adapt_au)
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/IPlugAU.cpp" PROPERTIES LANGUAGE OBJCXX)
endif()
