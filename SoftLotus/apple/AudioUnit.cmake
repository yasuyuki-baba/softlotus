# Specialize the pinned instrument-oriented wrapper for one effect bus.
# Only the build copies are changed. The host and extension use the same AU.
function(softlotus_au_section variable first after replacement)
  set(contents "${${variable}}")
  foreach(marker IN ITEMS "${first}" "${after}")
    string(FIND "${contents}" "${marker}" pos)
    string(FIND "${contents}" "${marker}" last REVERSE)
    if(pos LESS 0 OR NOT pos EQUAL last)
      message(FATAL_ERROR "Review iPlug2 AUv3 adaptation at '${marker}'")
    endif()
  endforeach()
  string(FIND "${contents}" "${first}" begin)
  if(begin GREATER_EQUAL pos)
    message(FATAL_ERROR "Unexpected order of iPlug2 AUv3 adaptation points")
  endif()
  string(SUBSTRING "${contents}" 0 ${begin} prefix)
  string(SUBSTRING "${contents}" ${pos} -1 suffix)
  set(${variable} "${prefix}${replacement}\n\n${suffix}" PARENT_SCOPE)
endfunction()

set(au_header "${IPLUG2_DIR}/IPlug/AUv3/IPlugAUv3.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${au_header}")
file(READ "${au_header}" header)
softlotus_replace_exact(header 1 "  void InformHostOfPresetChange() override {};"
  [=[  void InformHostOfPresetChange() override;
  void InformHostOfSessionChange();
  void InformHostOfTailChange();
  void DirtyParametersFromUI() override;
  void OnRestoreState() override;
  void RunIdleTimer() { OnTimer(); }
  void OutputDry(uint32_t frames) { PassThroughBuffers(0.f, frames); }
  virtual double GetAUTailTime() const = 0;
  virtual AUPreset GetAUPreset() const = 0;
  virtual OSStatus SetAUCustomPreset(CFStringRef name) = 0;
  virtual OSStatus SetState(CFPropertyListRef state) = 0;

protected:
  const AURenderEvent* auEvents = nullptr;
  bool NextAUParameter(int frames, int& offset, int& id, double& value);
public:]=])
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/IPlugAUv3.h"
  CONTENT "// Adapted by Soft Lotus from iPlug2 IPlug/AUv3/IPlugAUv3.h.\n#include <AudioToolbox/AudioToolbox.h>\n@header@" @ONLY)
target_include_directories(iPlug2::AUv3iOS BEFORE INTERFACE "${CMAKE_CURRENT_BINARY_DIR}")

function(softlotus_adapt_au_bridge variable)
  set(result "${${variable}}")
  softlotus_au_section(result "//void IPlugAUv3::HandleOneEvent" "const char* IPlugAUv3::GetParamDisplay"
    [=[#include "apple/Bridge.inc"]=])
  # The pull block may replace the input with a buffer sized for just this
  # callback. Casting GetBlockSize() float samples would read past its end.
  softlotus_replace_exact(result 1 "pInBufList->mBuffers[i].mData), GetBlockSize()"
    "pInBufList->mBuffers[i].mData), pInBufList->mBuffers[i].mDataByteSize / sizeof(float)")
  softlotus_replace_exact(result 1 "SetChannelConnections(ERoute::kInput, chanIdx, MaxNChannels(kOutput)"
    "SetChannelConnections(ERoute::kOutput, chanIdx, MaxNChannels(kOutput)")
  set(${variable} "#include <cmath>\n${result}" PARENT_SCOPE)
endfunction()

function(softlotus_adapt_au_unit variable)
  set(result "${${variable}}")
  # The project lists stereo first. The SDK assumes the last layout is widest.
  softlotus_replace_exact(result 2 "pTags[nTags-1]" "pTags[0]")
  softlotus_replace_exact(result 1 " // assume last tag has most channels" "")
  softlotus_replace_exact(result 1 "pAUParam.value = pParam->GetDefault();" "pAUParam.value = pParam->Value();")
  softlotus_replace_exact(result 1 "  AUAudioUnitPreset* mCurrentPreset;\n  NSInteger mCurrentFactoryPresetIndex;"
    "  std::atomic<bool> mEffectBypassed;")
  # Without the global observer, do not ask the tree to remove an
  # unregistered token. Editor gestures can use a nil originator.
  softlotus_replace_exact(result 1 "  AUParameterObserverToken mUIUpdateParamObserverToken;" "")
  softlotus_au_section(result "  if (mUIUpdateParamObserverToken != nullptr)\n  {"
    "  // delete on the main thread" "")
  softlotus_au_section(result "  if (mUIUpdateParamObserverToken != nullptr)\n    [parameterToChange setValue:realValue"
    "- (void) endInformHostOfParamChange:" [=[  [parameterToChange setValue:realValue originator:nil];
}]=])
  softlotus_replace_exact(result 2 "originator:mUIUpdateParamObserverToken" "originator:nil")
  # The constructor already applied the initial factory settings. A queued
  # preset recall can undo a host's immediate fullState or parameter restore.
  softlotus_au_section(result "  mCurrentFactoryPresetIndex = 0;" "  mPlug->OnParamReset(kReset);"
    [=[#include "apple/ParameterTree.inc"]=])
  softlotus_au_section(result "  // delete on the main thread" "#pragma mark - AUAudioUnit (Overrides)"
    [=[  // A host can release its last reference off the main thread.
  IPlugAUv3* plug = mPlug;
  if ([NSThread isMainThread]) delete plug;
  else dispatch_async(dispatch_get_main_queue(), ^{ delete plug; });
}]=])
  softlotus_replace_exact(result 1 "  if (![super allocateRenderResourcesAndReturnError:ppOutError])"
    [=[  AVAudioFormat* input = mBufferedInputBuses.Get(0)->bus.format;
  AVAudioFormat* output = mBufferedOutputBuses.Get(0)->bus.format;
  if (!input.isStandard || !output.isStandard || input.sampleRate != output.sampleRate ||
      input.channelCount < 1 || input.channelCount > output.channelCount || output.channelCount > 2 ||
      !self.maximumFramesToRender || self.maximumFramesToRender > INT_MAX)
  {
    if (ppOutError) *ppOutError = [NSError errorWithDomain:NSOSStatusErrorDomain
                                                   code:kAudioUnitErr_FormatNotSupported userInfo:nil];
    return NO;
  }
  if (![super allocateRenderResourcesAndReturnError:ppOutError])]=])
  softlotus_au_section(result "- (AUInternalRenderBlock) internalRenderBlock" "- (BOOL) canProcessInPlace"
    [=[#include "apple/Render.inc"
#include "apple/Presets.inc"]=])
  softlotus_au_section(result "- (NSTimeInterval) tailTime" "- (NSIndexSet*) supportedViewConfigurations"
    [=[- (NSTimeInterval) tailTime
{
  return mPlug->GetAUTailTime();
}]=])
  set(${variable} "#include <atomic>\n#include <cmath>\n#include <climits>\n${result}" PARENT_SCOPE)
endfunction()

softlotus_adapt_source(iPlug2::AUv3iOS IPlug/AUv3/IPlugAUv3.mm softlotus_adapt_au_bridge)
softlotus_adapt_source(iPlug2::AUv3iOS IPlug/AUv3/IPlugAUAudioUnit.mm softlotus_adapt_au_unit)
