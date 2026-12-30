#pragma once

#include "../UserPresets.h"
#include "SoftLotusVersion.h"
#include <limits>
#include "../dsp/effects/FXParameters.h"

#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"

#include <cstring>
#include <atomic>
#include <barrier>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace Steinberg;
using namespace Steinberg::Vst;

void require (bool condition, const char* message)
{
    if (! condition)
        throw std::runtime_error (message);
}

struct Module
{
#ifdef _WIN32
    using PathChar = wchar_t;
    HMODULE handle;
    void close() { FreeLibrary (handle); }
    auto lookup (const char* name) { return GetProcAddress (handle, name); }
#else
    using PathChar = char;
    void* handle;
    void close() { dlclose (handle); }
    auto lookup (const char* name) { return dlsym (handle, name); }
#endif
    using Hook = bool (*)();
    Hook shutdown = nullptr;

    explicit Module (const PathChar* path)
    {
#ifdef _WIN32
        handle = LoadLibraryW (path);
        require (handle != nullptr, "Could not load VST3 module");
#else
        handle = dlopen (path, RTLD_NOW | RTLD_LOCAL);
        if (!handle) throw std::runtime_error (dlerror());
#endif
        try
        {
#ifdef _WIN32
            shutdown = symbol<Hook> ("ExitDll");
            require (symbol<Hook> ("InitDll")(), "VST3 DLL initialization failed");
#else
            shutdown = symbol<Hook> ("ModuleExit");
            require (symbol<bool (*) (void*)> ("ModuleEntry") (handle), "VST3 module entry failed");
#endif
        }
        catch (...)
        {
            close();
            throw;
        }
    }

    ~Module()
    {
        shutdown();
        close();
    }

    template<typename Function>
    Function symbol (const char* name)
    {
        const auto address = lookup (name);
        require (address != nullptr, name);
        return reinterpret_cast<Function> (address);
    }
};

template<typename Interface>
IPtr<Interface> getInterface (FUnknown& object, const TUID id)
{
    void* result = nullptr;
    require (object.queryInterface (id, &result) == kResultOk && result != nullptr,
             "Required VST3 interface is unavailable");
    return owned (static_cast<Interface*> (result));
}

void checkPreset (IEditController& controller, const softlotus::FactoryPreset& patch, const char* message)
{
    for (ParamID id = 0; id < patch.settings.size() + patch.fx.size(); ++id)
    {
        const auto value = controller.normalizedParamToPlain (id, controller.getParamNormalized (id));
        require (std::abs (value - patch.value (id)) < 0.02, message);
    }
}

struct ComponentHandler final : IComponentHandler
{
    ComponentHandler() { FUNKNOWN_CTOR }
    DECLARE_FUNKNOWN_METHODS
    int refreshes = 0;
    int latencyChanges = 0;
    bool edited = false;
    tresult PLUGIN_API beginEdit (ParamID) override { edited = true; return kResultOk; }
    tresult PLUGIN_API performEdit (ParamID, ParamValue) override { edited = true; return kResultOk; }
    tresult PLUGIN_API endEdit (ParamID) override { edited = true; return kResultOk; }
    tresult PLUGIN_API restartComponent (int32 flags) override
    {
        if (flags & kParamValuesChanged) ++refreshes;
        if (flags & kLatencyChanged) ++latencyChanges;
        return kResultOk;
    }
};
IMPLEMENT_FUNKNOWN_METHODS (ComponentHandler, IComponentHandler, INLINE_UID_OF (IComponentHandler))

#if defined(__linux__)
// Give the plug-in its normal Linux idle timer, but tick it deterministically
// between the processor's program change and the controller acknowledgement.
using namespace Steinberg::Linux;
struct TimerLoop final : IRunLoop
{
    TimerLoop() { FUNKNOWN_CTOR }
    DECLARE_FUNKNOWN_METHODS
    ITimerHandler* timer = nullptr;
    tresult PLUGIN_API registerEventHandler (IEventHandler*, FileDescriptor) override { return kResultFalse; }
    tresult PLUGIN_API unregisterEventHandler (IEventHandler*) override { return kResultFalse; }
    tresult PLUGIN_API registerTimer (ITimerHandler* h, TimerInterval) override { timer = h; return kResultOk; }
    tresult PLUGIN_API unregisterTimer (ITimerHandler*) override { timer = nullptr; return kResultOk; }
};
IMPLEMENT_FUNKNOWN_METHODS (TimerLoop, IRunLoop, INLINE_UID_OF (IRunLoop))
#endif

struct ShortStream final : MemoryStream
{
    int32 limit = std::numeric_limits<int32>::max();
    tresult stopResult = kResultOk;
    tresult PLUGIN_API write (void* buffer, int32 size, int32* count) override
    {
        const auto remaining = limit - static_cast<int32> (getSize());
        if (remaining <= 0)
        {
            if (count) *count = 0;
            return stopResult;
        }
        return MemoryStream::write (buffer, std::min<int32> ({ size, remaining, 11 }), count);
    }

    tresult PLUGIN_API read (void* buffer, int32 size, int32* count) override
    {
        return MemoryStream::read (buffer, std::min<int32> (size, 17), count);
    }
};

// Chain automation lanes. Each supplies one or two points or an explicit linear ramp.
struct Changes final : IParameterChanges, IParamValueQueue
{
    ParamID id = kNoParamId;
    ParamValue value = 0;
    int32 firstOffset = 0;
    int32 secondOffset = -1;
    ParamValue secondValue = 0;
    Changes* other = nullptr;
    int32 rampSamples = 0;
    double rampStart = 0.;
    std::barrier<>* restoreAtSecondPoint = nullptr;
    tresult PLUGIN_API queryInterface (const TUID, void** result) override { *result = nullptr; return kNoInterface; }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    int32 PLUGIN_API getParameterCount() override { return other ? 1 + other->getParameterCount() : 1; }
    IParamValueQueue* PLUGIN_API getParameterData (int32 i) override
    {
        if (i == 0) return this;
        return other ? other->getParameterData (i - 1) : nullptr;
    }
    IParamValueQueue* PLUGIN_API addParameterData (const ParamID&, int32&) override { return nullptr; }
    ParamID PLUGIN_API getParameterId() override { return id; }
    int32 PLUGIN_API getPointCount() override { return rampSamples ? rampSamples : (secondOffset < 0 ? 1 : 2); }
    tresult PLUGIN_API getPoint (int32 i, int32& offset, ParamValue& result) override
    {
        if (i < 0 || i >= getPointCount()) return kResultFalse;
        if (rampSamples)
        {
            offset = i;
            result = std::lerp (rampStart, value, double (i + 1) / rampSamples);
            return kResultOk;
        }
        if (i == 1 && restoreAtSecondPoint)
        {
            restoreAtSecondPoint->arrive_and_wait();
            restoreAtSecondPoint->arrive_and_wait();
        }
        offset = i == 0 ? firstOffset : secondOffset;
        result = i == 0 ? value : secondValue;
        return kResultOk;
    }
    tresult PLUGIN_API addPoint (int32, ParamValue, int32&) override { return kResultFalse; }
};

void processStereo (IComponent& component, int rate, int frames, auto render)
{
    auto processor = getInterface<IAudioProcessor> (component, INLINE_UID_OF (IAudioProcessor));
    auto stereo = SpeakerArr::kStereo;
    ProcessSetup setup { kRealtime, kSample32, frames, double (rate) };
    require (processor->setBusArrangements (&stereo, 1, &stereo, 1) == kResultOk
             && processor->setupProcessing (setup) == kResultOk
             && component.activateBus (kAudio, kInput, 0, true) == kResultOk
             && component.activateBus (kAudio, kOutput, 0, true) == kResultOk
             && component.setActive (true) == kResultOk && processor->setProcessing (true) == kResultOk,
             "VST3 stereo setup failed");
    AudioBusBuffers in, out;
    in.numChannels = out.numChannels = 2;
    ProcessContext context {};
    context.sampleRate = rate;
    context.tempo = 120.;
    context.state = ProcessContext::kTempoValid | ProcessContext::kPlaying;
    ProcessData data;
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = frames;
    data.numInputs = data.numOutputs = 1;
    data.inputs = &in;
    data.outputs = &out;
    data.processContext = &context;
    render (*processor, data);
    require (processor->setProcessing (false) == kResultOk && component.setActive (false) == kResultOk
             && component.terminate() == kResultOk, "VST3 stereo shutdown failed");
}
}
