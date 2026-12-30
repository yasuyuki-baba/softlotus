#include "VST3AutomationTests.h"
#include "VST3Benchmark.h"

namespace
{
void checkPlugin (const Module::PathChar* path)
{
    Module module (path);
    auto factory = owned (module.symbol<IPluginFactory* (PLUGIN_API *)()> ("GetPluginFactory")());
    require (factory && factory->countClasses() == 1, "Unexpected number of VST3 classes");

    PFactoryInfo factoryInfo {};
    require (factory->getFactoryInfo (&factoryInfo) == kResultOk, "VST3 factory metadata is unavailable");
    require (std::string_view (factoryInfo.vendor) == "babab", "Unexpected VST3 vendor");
    require (std::string_view (factoryInfo.url) == "https://github.com/yasuyuki-baba/softlotus",
             "Unexpected VST3 project URL");
    require (std::string_view (factoryInfo.email).empty(), "Unexpected VST3 contact email");

    auto factory2 = getInterface<IPluginFactory2> (*factory, INLINE_UID_OF (IPluginFactory2));
    PClassInfo2 info {};
    require (factory2->getClassInfo2 (0, &info) == kResultOk
                 && std::string_view (info.version) == PLUG_VERSION_STR
                 && std::string_view (info.name) == "Soft Lotus Reverb", "Unexpected VST3 class");
    // The processor UID ends with the manufacturer and plug-in codes (BABA, Slts).
    constexpr TUID processorID = INLINE_UID (0xF2AEE70D, 0x00DE4F4E, 0x42414241, 0x536C7473);
    require (std::memcmp (info.cid, processorID, sizeof (TUID)) == 0, "Unexpected VST3 processor ID");

    const auto createComponent = [&] (FUnknown* host = nullptr)
    {
        void* result = nullptr;
        require (factory->createInstance (info.cid, INLINE_UID_OF (IComponent), &result) == kResultOk
                     && result != nullptr, "VST3 component could not be instantiated");
        auto component = owned (static_cast<IComponent*> (result));
        require (component->initialize (host) == kResultOk, "VST3 initialization failed");
        return component;
    };

    if (softlotus::bench::HostBenchmark::enabled())
    {
        softlotus::bench::HostBenchmark suite ("vst3");
        benchmarkProcessing (suite, createComponent);
        return;
    }

    checkCombinedRamps (createComponent);

#if defined(__linux__)
    {
        auto loop = owned (new TimerLoop);
        auto component = createComponent (loop);
        checkSyncedBypass (*component, [&] {
            require (loop->timer, "Missing VST3 idle timer");
            loop->timer->onTimer();
        });
        require (component->terminate() == kResultOk, "VST3 synced delay termination failed");
    }
#endif
    {
        auto component = createComponent();
        checkSyncedBypass (*component, [] {});
        require (component->terminate() == kResultOk, "VST3 synced delay termination without idle failed");
    }

    {
        auto component = createComponent();
        auto controller = getInterface<IEditController> (*component, INLINE_UID_OF (IEditController));
        auto processor = getInterface<IAudioProcessor> (*component, INLINE_UID_OF (IAudioProcessor));
        require (controller->getParameterCount() == 43 + 2, "Expected 43 parameters plus program change and bypass");
        checkPreset (*controller, softlotus::factoryPresets.front(), "VST3 startup values differ from Soft Lotus");

        {
            auto view = owned (controller->createView (ViewType::kEditor));
            ViewRect size {};
            require (view && view->getSize (&size) == kResultOk
                         && size.getWidth() == 960 && size.getHeight() == 552,
                     "VST3 editor view or initial size is incorrect");
        }

        // The host's reset defaults are independent of the installed first program.
        const softlotus::FactoryPreset defaults { "", softlotus::defaultParameters() };
        for (int index = 0; index < controller->getParameterCount(); ++index)
        {
            ParameterInfo parameter {};
            require (controller->getParameterInfo (index, parameter) == kResultOk, "Missing VST3 parameter info");
            if (parameter.id >= 43) continue;
            const auto value = controller->normalizedParamToPlain (parameter.id, parameter.defaultNormalizedValue);
            require (std::abs (value - defaults.value (parameter.id)) < 0.02, "A VST3 parameter default changed");
        }

        require (controller->normalizedParamToPlain (softlotus::decay, 1.) == 40.,
                 "VST3 Decay must reach 40 seconds");
        for (auto separator : { u'.', u',' })
        {
            String128 text { u'5', separator, u'6', u' ', u's' };
            ParamValue normalized = 0;
            require (controller->getParamValueByString (softlotus::decay, text, normalized) == kResultOk
                         && std::abs (controller->normalizedParamToPlain (softlotus::decay, normalized) - 5.6) < 1e-6,
                     "VST3 truncated fractional Decay");
        }
        const auto checkLabel = [&] (softlotus::effects::FXParameter param, std::u16string_view label, double plain) {
            const auto id = static_cast<ParamID> (softlotus::parameterCount) + param;
            String128 text {};
            std::copy (label.begin(), label.end(), text);
            ParamValue result = .375;
            const auto status = controller->getParamValueByString (id, text, result);
            if (plain < 0)
                require (status == kResultFalse && result == .375, "VST3 accepted an unknown label");
            else
                require (status == kResultOk && std::abs (controller->normalizedParamToPlain (id, result) - plain) < 1e-6,
                         "VST3 lost a display label");
        };
        checkLabel (softlotus::effects::delaySync, u"ON", 1);
        checkLabel (softlotus::effects::delaySync, u" Off ", 0);
        checkLabel (softlotus::effects::delaySync, u"unknown", -1);
        checkLabel (softlotus::effects::delayRightNote, u"1/8d", 10);
        checkLabel (softlotus::effects::delayLeftNote, u"1/64", -1);
        checkLabel (softlotus::effects::delayLeftNote, u"", -1);
        constexpr softlotus::Parameters changed { 40.f, 61, 52 };
        for (ParamID index = 0; index < changed.size(); ++index)
            require (controller->setParamNormalized (index, controller->plainParamToNormalized (index, changed[index]))
                         == kResultOk, "VST3 parameter update failed");

        constexpr ParamID mixID = static_cast<int> (softlotus::parameterCount) + softlotus::effects::outputMix;
        constexpr ParamID reverbMixID = static_cast<int> (softlotus::parameterCount) + softlotus::effects::reverbMix;
        constexpr ParamID infiniteRatioID = 29;
        const auto hasParameter = [&] (ParamID id, std::u16string_view name) {
            for (int index = 0; index < controller->getParameterCount(); ++index)
            {
                ParameterInfo info {};
                if (controller->getParameterInfo (index, info) == kResultOk && info.id == id)
                    return std::u16string_view (info.title) == name;
            }
            return false;
        };
        require (hasParameter (mixID, u"Output Mix") && hasParameter (reverbMixID, u"Reverb Mix")
                     && controller->getParamNormalized (mixID) == 1.0,
                 "VST3 mix controls or defaults are incorrect");
        require (hasParameter (infiniteRatioID, u"Compressor Infinite Ratio")
                     && controller->getParamNormalized (infiniteRatioID) == 0.0
                     && controller->setParamNormalized (infiniteRatioID, 1.0) == kResultOk,
                 "VST3 infinite compressor ratio or default is incorrect");
        for (ParamID id = 30; id < 43; ++id)
            require (controller->setParamNormalized (id, 1.0) == kResultOk, "Routing or Shimmer control update failed");
        require (controller->setParamNormalized (mixID, 0.37) == kResultOk, "VST3 Output Mix update failed");
        ShortStream state;
        require (component->getState (&state) == kResultOk && state.getSize() > 0, "VST3 state save failed");
        for (const auto result : { kResultOk, kResultFalse })
        {
            ShortStream stopped;
            stopped.limit = static_cast<int32> (state.getSize()) - 1;
            stopped.stopResult = result;
            require (component->getState (&stopped) != kResultOk && stopped.getSize() == stopped.limit,
                     "VST3 accepted an incomplete bypass word");
        }
        auto restored = createComponent();
        auto restoredController = getInterface<IEditController> (*restored, INLINE_UID_OF (IEditController));
        require (state.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&state) == kResultOk, "VST3 state restore failed");
        for (ParamID index = 0; index < changed.size(); ++index)
        {
            const auto value = restoredController->normalizedParamToPlain (
                index, restoredController->getParamNormalized (index));
            require (std::abs (value - changed[index]) < 0.02, "VST3 state lost a parameter");
        }
        require (std::abs (restoredController->getParamNormalized (mixID) - 0.37) < 0.001,
                 "VST3 state lost Output Mix");
        require (restoredController->getParamNormalized (infiniteRatioID) == 1.0,
                 "VST3 state lost infinite compressor ratio");
        for (ParamID id = 30; id < 43; ++id)
            require (restoredController->getParamNormalized (id) == 1, "New control lost on restore");
        bool selectedPreset = false;
        auto handler = owned (new ComponentHandler);
        require (controller->setComponentHandler (handler) == kResultOk, "VST3 rejected the host handler");
        for (int index = 0; index < controller->getParameterCount(); ++index)
        {
            ParameterInfo parameter {};
            if (controller->getParameterInfo (index, parameter) != kResultOk
                || !(parameter.flags & ParameterInfo::kIsProgramChange))
                continue;

            require (parameter.stepCount == static_cast<int> (softlotus::factoryPresets.size()) - 1,
                     "VST3 factory preset count is incorrect");
            for (size_t slot = 0; slot < softlotus::factoryPresets.size(); ++slot)
            {
                const auto& patch = softlotus::factoryPresets[slot];
                const auto normalized = static_cast<double> (slot) / parameter.stepCount;
                require (controller->setParamNormalized (parameter.id, normalized) == kResultOk,
                         "VST3 factory preset selection failed");
                require (handler->refreshes == static_cast<int> (slot + 1) && !handler->edited,
                         "VST3 program change must invalidate host values without recording edits");
                checkPreset (*controller, patch, "VST3 controller values are stale after program change");
                MemoryStream presetState;
                require (component->getState (&presetState) == kResultOk
                             && presetState.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                             && restored->setState (&presetState) == kResultOk, "Preset state restore failed");
                require (restoredController->getParamNormalized (parameter.id) == normalized,
                         "VST3 state lost the current preset slot");
                checkPreset (*restoredController, patch, "VST3 state lost factory preset values");
            }
            require (controller->setParamNormalized (mixID, .37) == kResultOk, "Preset edit failed");
            MemoryStream edited;
            require (component->getState (&edited) == kResultOk
                     && restoredController->setParamNormalized (parameter.id, 0.) == kResultOk
                     && edited.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&edited) == kResultOk
                     && restoredController->getParamNormalized (parameter.id) == 1.
                     && std::abs (restoredController->getParamNormalized (mixID) - .37) < .001,
                     "Restoring the last program lost its slot or overwrote edits");
            // Insert a saved A side before the VST3 bypass word. B is the edited last preset.
            MemoryStream comparison;
            const auto prefix = static_cast<int32> (edited.getSize() - sizeof (int32));
            std::array<int32, 3> header { 0x53414231, 1, 3 };
            softlotus::SoundValues alternate {};
            for (int id = 0; id < 43; ++id) alternate[id] = softlotus::factoryPresets[3].value (id);
            alternate[mixID] = 54.;
            int32 bypass = 1;
            require (comparison.write (edited.getData(), prefix, nullptr) == kResultOk
                     && comparison.write (header.data(), sizeof (header), nullptr) == kResultOk
                     && comparison.write (alternate.data(), sizeof (alternate), nullptr) == kResultOk
                     && comparison.write (&bypass, sizeof (bypass), nullptr) == kResultOk
                     && comparison.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&comparison) == kResultOk, "A/B session load failed");
            MemoryStream saved;
            require (restored->getState (&saved) == kResultOk && saved.getSize() == comparison.getSize()
                     && std::equal (comparison.getData() + prefix, comparison.getData() + comparison.getSize(),
                                    saved.getData() + prefix)
                     && restoredController->getParamNormalized (parameter.id) == 1.
                     && std::abs (restoredController->getParamNormalized (mixID) - .37) < .001,
                     "A/B recall lost the selected sound, alternate settings or bypass flag");
            // Both references are embedded in the session, independent of the preset library.
            softlotus::UserPreset a, b;
            a.setName ("Verse");
            b.setName ("Bridge");
            a.values = b.values = alternate;
            b.values[mixID] = 65.;
            std::array<int32, 2> users { 0x53555031, 3 };
            MemoryStream custom;
            require (custom.write (edited.getData(), prefix, nullptr) == kResultOk
                     && custom.write (users.data(), sizeof (users), nullptr) == kResultOk, "User header failed");
            for (auto* ref : { &b, &a })
                require (custom.write (ref->name.data(), sizeof (ref->name), nullptr) == kResultOk
                         && custom.write (ref->values.data(), sizeof (ref->values), nullptr) == kResultOk,
                         "User reference failed");
            require (custom.write (comparison.getData() + prefix, comparison.getSize() - prefix, nullptr) == kResultOk
                     && custom.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&custom) == kResultOk
                     && restoredController->setParamNormalized (mixID, .23) == kResultOk, "User A/B load failed");
            MemoryStream automated;
            require (restored->getState (&automated) == kResultOk && automated.getSize() == custom.getSize()
                     && std::equal (custom.getData() + prefix, custom.getData() + custom.getSize(),
                                    automated.getData() + prefix)
                     && automated.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&automated) == kResultOk
                     && std::abs (restoredController->getParamNormalized (mixID) - .23) < .001,
                     "Host edit lost the user reference, comparison or edited mix");

            // A damaged active sound must not partially replace a valid session.
            const auto checkInvalid = [&] (MemoryStream& damaged) {
                MemoryStream after;
                require (restored->setState (&damaged) != kResultOk, "VST3 accepted an invalid state");
                require (std::abs (restoredController->getParamNormalized (mixID) - .23) < .001
                         && restored->getState (&after) == kResultOk && after.getSize() == automated.getSize()
                         && std::equal (after.getData(), after.getData() + after.getSize(), automated.getData()),
                         "Invalid state partially replaced the session");
            };
            const auto corrupt = [&] (int offset, auto invalid) {
                MemoryStream damaged;
                require (damaged.write (custom.getData(), static_cast<int32> (custom.getSize()), nullptr) == kResultOk
                         && damaged.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk, "Invalid state setup failed");
                std::memcpy (damaged.getData() + offset, &invalid, sizeof (invalid));
                checkInvalid (damaged);
            };
            corrupt (39 * sizeof (double), std::numeric_limits<double>::quiet_NaN());
            corrupt (softlotus::decay * sizeof (double), 41.);
            corrupt (static_cast<int> (custom.getSize() - sizeof (int32)), int32 { 2 });
            MemoryStream truncated (custom.getData(), custom.getSize() - sizeof (int32));
            checkInvalid (truncated);
            require (comparison.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&comparison) == kResultOk, "Comparison reload failed");
            MemoryStream switched;
            require (restoredController->setParamNormalized (parameter.id, .5) == kResultOk
                     && restored->getState (&switched) == kResultOk && switched.getSize() == saved.getSize()
                     && std::equal (saved.getData() + prefix, saved.getData() + saved.getSize(),
                                    switched.getData() + prefix), "Factory recall overwrote the other side");
            MemoryStream single;
            require (edited.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&edited) == kResultOk && restored->getState (&single) == kResultOk
                     && single.getSize() == edited.getSize(), "Single sound retained a stale comparison");
            require (controller->setParamNormalized (parameter.id, 1.0) == kResultOk,
                     "Failed to select Crystal Rain for tail test");
            selectedPreset = true;
            break;
        }
        require (selectedPreset, "VST3 factory preset parameter is missing");
        require (restored->terminate() == kResultOk, "Restored VST3 termination failed");

        for (const auto& [inputs, outputs] : { std::pair { 2, 2 }, std::pair { 1, 1 }, std::pair { 1, 2 } })
        {
            auto inputArrangement = inputs == 2 ? SpeakerArr::kStereo : SpeakerArr::kMono;
            auto outputArrangement = outputs == 2 ? SpeakerArr::kStereo : SpeakerArr::kMono;
            require (processor->setBusArrangements (&inputArrangement, 1, &outputArrangement, 1) == kResultOk,
                     "VST3 bus arrangement rejected");
            constexpr int frames = 256;
            const double rate = inputs == 2 ? 48000. : outputs == 1 ? 44100. : 96000.;
            ProcessSetup setup { kRealtime, kSample32, frames, rate };
            require (processor->setupProcessing (setup) == kResultOk
                         && component->activateBus (kAudio, kInput, 0, true) == kResultOk
                         && component->activateBus (kAudio, kOutput, 0, true) == kResultOk
                         && component->setActive (true) == kResultOk
                         && processor->setProcessing (true) == kResultOk, "VST3 setup failed");
            // Crystal Rain's 3 s reverb dominates the echoes at 120 BPM. Include 12 dB compressor, 9 dB EQ and 2 dB parallel gain.
            const auto tail = static_cast<uint32> (std::ceil ((4.75 * (1. + (23. + 24.) / 90.) + .03 + .1) * rate));
            require (processor->getLatencySamples() == 0 && processor->getTailSamples() == tail,
                     "VST3 latency or tail is wrong");

            std::array<float, frames> input {}, left {}, right {};
            input.front() = 0.5f;
            float* in[] { input.data(), inputs == 2 ? input.data() : nullptr };
            float* out[] { left.data(), right.data() };
            AudioBusBuffers inputBus, outputBus;
            inputBus.numChannels = inputs;
            outputBus.numChannels = outputs;
            inputBus.channelBuffers32 = in;
            outputBus.channelBuffers32 = out;
            ProcessData block;
            block.processMode = kRealtime;
            block.symbolicSampleSize = kSample32;
            block.numSamples = frames;
            block.numInputs = block.numOutputs = 1;
            block.inputs = &inputBus;
            block.outputs = &outputBus;
            if (outputs == 2)
            {
                // The last state word is the host bypass flag. Mono must reach both outputs.
                MemoryStream normal, bypassed;
                int32 enabled = 1;
                require (component->getState (&normal) == kResultOk && normal.getSize() >= sizeof (int32)
                         && bypassed.write (normal.getData(), static_cast<int32> (normal.getSize() - sizeof (int32)), nullptr) == kResultOk
                         && bypassed.write (&enabled, sizeof (enabled), nullptr) == kResultOk
                         && bypassed.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                         && component->setState (&bypassed) == kResultOk, "VST3 bypass setup failed");
                std::array<float, frames> second {};
                second[7] = -.875f;
                if (inputs == 2) in[1] = second.data();
                require (processor->process (block) == kResultOk && left == input && right == (inputs == 2 ? second : input),
                         "VST3 bypass changed the dry signal");
                if (inputs == 2) in[1] = input.data();
                require (normal.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                         && component->setState (&normal) == kResultOk, "VST3 bypass release failed");
            }
            bool heardTail = false, heardSpread = false;
            for (int i = 0; i < 100; ++i)
            {
                require (processor->process (block) == kResultOk, "VST3 processing failed");
                heardTail |= std::any_of (left.begin(), left.end(), [] (float v) { return std::abs (v) > 1e-6f; });
                heardSpread |= right != left && std::any_of (right.begin(), right.end(), [] (float v) { return std::abs (v) > 1e-6f; });
                input.fill (0);
            }
            require (heardTail, "VST3 impulse produced no return");
            if (inputs == 1 && outputs == 2) require (heardSpread, "VST3 mono input lost stereo spread");
            require (processor->setProcessing (false) == kResultOk && component->setActive (false) == kResultOk,
                     "VST3 deactivation failed");
        }
        require (controller->setParamNormalized (mixID, 0.) == kResultOk && processor->getTailSamples() == 0,
                 "VST3 dry mix should update the tail before processing resumes");
        require (component->terminate() == kResultOk, "VST3 termination failed");
    }
    std::cout << "VST3 metadata, state, mono/stereo processing, latency and tail passed\n";
}
}

#ifdef _WIN32
int wmain (int argc, wchar_t** argv)
#else
int main (int argc, char** argv)
#endif
{
    try
    {
        require (argc == 2, "The VST3 module path is required");
        checkPlugin (argv[1]);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
