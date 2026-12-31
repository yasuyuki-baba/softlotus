#include "ComparisonState.h"
#include <AudioToolbox/AudioToolbox.h>
#include <AudioUnit/AudioUnit.h>
#include <array>
#include <cmath>
#include <cstdlib>
#include <dlfcn.h>
#include <iostream>
#include <limits>

static void require (bool ok, const char* message)
{
    if (ok) return;
    std::cerr << message << '\n';
    std::exit (1);
}

static double tailTime (AudioUnit unit)
{
    Float64 seconds = 0;
    UInt32 size = sizeof (seconds);
    require (AudioUnitGetProperty (unit, kAudioUnitProperty_TailTime, kAudioUnitScope_Global,
                                   0, &seconds, &size) == noErr, "Cannot read AU tail");
    return seconds;
}

static OSStatus restore (AudioUnit unit, CFPropertyListRef state)
{
    return AudioUnitSetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global,
                                 0, &state, sizeof (state));
}

static void checkParameterText (AudioUnit unit)
{
    constexpr auto global = kAudioUnitScope_Global;
    constexpr auto format = kAudioUnitProperty_ParameterStringFromValue;
    constexpr auto parse = kAudioUnitProperty_ParameterValueFromString;
    constexpr AudioUnitParameterID note = int (softlotus::parameterCount) + softlotus::effects::delayLeftNote;
    const auto checkNote = [&] (const AudioUnitParameterValue* value, CFStringRef expected) {
        AudioUnitParameterStringFromValue request { note, value, nullptr };
        UInt32 size = sizeof (request);
        require (AudioUnitGetProperty (unit, format, global, 0, &request, &size) == noErr
                 && request.outString && CFEqual (request.outString, expected), "Incorrect AU delay note text");
        CFRelease (request.outString);
    };
    // A host may request the current value without passing a pointer, even
    // before the next editor tick. An explicit query must not edit the note.
    require (AudioUnitSetParameter (unit, note, global, 0, 10.f, 0) == noErr, "AU note edit failed");
    checkNote (nullptr, CFSTR ("1/8D"));
    const AudioUnitParameterValue quarter = 6.f;
    checkNote (&quarter, CFSTR ("1/4"));
    checkNote (nullptr, CFSTR ("1/8D"));
    require (AudioUnitSetParameter (unit, note, global, 0, 9.f, 0) == noErr, "Cannot restore AU note");

    constexpr AudioUnitParameterID unknown = softlotus::SoundValues {}.size();
    AudioUnitParameterStringFromValue toText { unknown, &quarter, nullptr };
    UInt32 size = sizeof (toText);
    require (AudioUnitGetProperty (unit, format, global, 0, &toText, &size) != noErr, "AU formatted an unknown ID");
    AudioUnitParameterValueFromString fromText { unknown, CFSTR ("1/4"), 0.f };
    size = sizeof (fromText);
    require (AudioUnitGetProperty (unit, parse, global, 0, &fromText, &size) != noErr, "AU parsed an unknown ID");
}

static void checkNotifications (AudioUnit unit, CFPropertyListRef comparison, CFPropertyListRef truncated)
{
    constexpr auto global = kAudioUnitScope_Global;
    constexpr AudioUnitPropertyID present = kAudioUnitProperty_PresentPreset;
    constexpr AudioUnitPropertyID info = kAudioUnitProperty_ClassInfo;
    constexpr AudioUnitPropertyID tail = kAudioUnitProperty_TailTime;
    struct Changes
    {
        int presets = 0;
        int sessions = 0;
        int slot = -1;
        CFStringRef expectedName = nullptr;
        float decay = 0;
        double seconds = -1.;
    } changes;
    const AudioUnitPropertyListenerProc listener = [] (void* user, AudioUnit au, AudioUnitPropertyID id,
                                                      AudioUnitScope, AudioUnitElement) {
        auto& observed = *static_cast<Changes*> (user);
        if (id == tail) observed.seconds = tailTime (au);
        if (id == info) ++observed.sessions;
        if (id != present) return;
        AUPreset current {};
        UInt32 size = sizeof (current);
        require (AudioUnitGetProperty (au, present, global, 0, &current, &size) == noErr,
                 "Cannot read the current AU preset");
        observed.slot = current.presetNumber;
        require (current.presetName && observed.expectedName && CFEqual (current.presetName, observed.expectedName),
                 "AU published a stale preset name");
        CFRelease (current.presetName);
        require (AudioUnitGetParameter (au, softlotus::decay, global, 0, &observed.decay) == noErr,
                 "Cannot read Decay during the AU preset notification");
        ++observed.presets;
    };
    for (auto id : { present, info, tail })
        require (AudioUnitAddPropertyListener (unit, id, listener, &changes) == noErr, "Cannot add AU listener");

    // The host and editor both call RestorePreset. Start with the edited slot 2
    // from the state tests, and inspect the recalled sound inside the callback.
    const AUPreset preset { 0, CFSTR ("Soft Lotus") };
    changes.expectedName = preset.presetName;
    require (AudioUnitSetProperty (unit, present, global, 0, &preset, sizeof (preset)) == noErr
             && changes.presets == 1, "Expected one AU preset notification");
    require (changes.slot == 0 && changes.decay == softlotus::factoryPresets[0].value (softlotus::decay),
             "AU notified before restoring factory values");
    for (int slot : { -1, static_cast<int> (softlotus::factoryPresets.size()) })
    {
        const AUPreset missing { slot, slot < 0 ? nullptr : CFSTR ("Unknown") };
        require (AudioUnitSetProperty (unit, present, global, 0, &missing, sizeof (missing)) != noErr
                 && changes.presets == 1, "AU accepted or notified an unsupported preset");
    }
    require (restore (unit, truncated) != noErr && changes.presets == 1 && changes.sessions == 0,
             "Failed AU restore notified a change");
    // The user reference has slot 2 underneath it. Restoring it from the
    // same numbered factory slot must still publish a distinct identity.
    const AUPreset factory { 2, CFSTR ("Endless Bloom") };
    changes.expectedName = factory.presetName;
    require (AudioUnitSetProperty (unit, present, global, 0, &factory, sizeof (factory)) == noErr
             && changes.presets == 2 && changes.slot == 2, "AU did not restore factory slot 2");
    changes.expectedName = CFSTR ("Bridge");
    require (restore (unit, comparison) == noErr && changes.presets == 3 && changes.sessions == 1
             && changes.slot == -1 && changes.decay == 6.5f,
             "AU did not publish the user sound after restoring ClassInfo");
    require (restore (unit, comparison) == noErr && changes.presets == 3 && changes.sessions == 2,
             "AU repeated the preset notification for the same user sound");
    for (float mix : { 0.f, 100.f })
    {
        constexpr int outputMix = int (softlotus::parameterCount) + softlotus::effects::outputMix;
        require (AudioUnitSetParameter (unit, outputMix, global, 0, mix, 0) == noErr, "AU Mix edit failed");
        const double seconds = tailTime (unit);
        require (mix == 0 ? seconds == 0 : seconds > 0, "AU tail read waited for an idle tick");
        for (int i = 0; i < 50 && changes.seconds != seconds; ++i)
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, .02, false);
        require (changes.seconds == seconds, "AU tail listener missed a Mix edit");
    }
    for (auto id : { present, info, tail })
        require (AudioUnitRemovePropertyListenerWithUserData (unit, id, listener, &changes) == noErr,
                 "Cannot remove AU listener");
}

static float drySample (UInt32 channel, UInt32 index)
{
    constexpr float infinity = std::numeric_limits<float>::infinity();
    constexpr std::array samples { .375f, std::numeric_limits<float>::quiet_NaN(), infinity, -infinity, -.25f };
    return samples[(index + channel) % samples.size()];
}

static void checkTempo (AudioUnit unit, AudioBufferList* output, UInt32 frames, AudioTimeStamp time)
{
    constexpr auto global = kAudioUnitScope_Global;
    const UInt32 bypass = 0;
    require (AudioUnitSetProperty (unit, kAudioUnitProperty_BypassEffect, global, 0, &bypass, sizeof (bypass)) == noErr,
             "Cannot disable AU bypass for tempo test");
    const AUPreset preset { 0, CFSTR ("Soft Lotus") }; // Sync on, both delay taps follow the host.
    require (AudioUnitSetProperty (unit, kAudioUnitProperty_PresentPreset, global, 0, &preset, sizeof (preset)) == noErr,
             "Cannot select a synced AU preset");
    struct Transport { Float64 bpm; OSStatus status; } transport { 120., noErr };
    HostCallbackInfo callbacks {};
    callbacks.hostUserData = &transport;
    callbacks.beatAndTempoProc = [] (void* data, Float64* beat, Float64* bpm) -> OSStatus {
        const auto& current = *static_cast<Transport*> (data);
        *beat = 0.;
        *bpm = current.bpm;
        return current.status;
    };
    const auto render = [&] {
        require (AudioUnitSetProperty (unit, kAudioUnitProperty_HostCallbacks, global, 0, &callbacks,
                                       sizeof (callbacks)) == noErr, "AU rejected host callbacks");
        AudioUnitRenderActionFlags flags = 0;
        time.mSampleTime += frames;
        require (AudioUnitRender (unit, &flags, &time, 0, frames, output) == noErr, "AU tempo render failed");
        return tailTime (unit);
    };
    const auto fast = render();
    transport.bpm = 80.;
    const auto slow = render();
    require (slow > fast, "AU ignored a tempo change");
    transport = { 150., kAudioUnitErr_CannotDoInCurrentContext };
    require (render() == slow, "AU accepted a failed tempo callback");
    transport = { std::numeric_limits<Float64>::infinity(), noErr };
    require (render() == slow, "AU used a non-finite tempo");
    transport.bpm = 0.;
    require (render() == slow, "AU lost the tempo at zero BPM");
    callbacks = {};
    require (render() == slow, "AU lost the tempo when the host omitted its callback");
}

static void checkBypass (AudioUnit unit, UInt32 inputs, UInt32 outputs)
{
    AudioStreamBasicDescription format {};
    UInt32 size = sizeof (format);
    constexpr auto stream = kAudioUnitProperty_StreamFormat;
    require (AudioUnitGetProperty (unit, stream, kAudioUnitScope_Input, 0, &format, &size) == noErr,
             "Cannot read AU stream format");
    format.mSampleRate = 48000;
    format.mChannelsPerFrame = inputs;
    require (AudioUnitSetProperty (unit, stream, kAudioUnitScope_Input, 0, &format, size) == noErr,
             "AU rejected input format");
    format.mChannelsPerFrame = outputs;
    require (AudioUnitSetProperty (unit, stream, kAudioUnitScope_Output, 0, &format, size) == noErr,
             "AU rejected output format");

    AURenderCallbackStruct source {};
    source.inputProc = [] (void*, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32,
                           UInt32 count, AudioBufferList* input) -> OSStatus {
        for (UInt32 ch = 0; ch < input->mNumberBuffers; ++ch)
        {
            auto* samples = static_cast<float*> (input->mBuffers[ch].mData);
            if (!samples) return kAudioUnitErr_InvalidPropertyValue;
            for (UInt32 i = 0; i < count; ++i) samples[i] = drySample (ch, i);
        }
        return noErr;
    };
    require (AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input,
                                   0, &source, sizeof (source)) == noErr, "AU rejected input callback");
    require (AudioUnitInitialize (unit) == noErr, "Cannot initialize AU");
    const UInt32 bypass = 1;
    require (AudioUnitSetProperty (unit, kAudioUnitProperty_BypassEffect, kAudioUnitScope_Global,
                                   0, &bypass, sizeof (bypass)) == noErr, "AU rejected bypass");

    constexpr UInt32 frames = 64;
    float left[frames] {}, right[frames] {};
    // AudioBufferList has space for only one AudioBuffer in its declaration.
    struct { UInt32 count; AudioBuffer buffers[2]; } output {
        outputs, { { 1, sizeof (left), left }, { 1, sizeof (right), right } }
    };
    AudioTimeStamp time {};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    time.mSampleTime = frames * (inputs + outputs);
    AudioUnitRenderActionFlags flags = 0;
    require (AudioUnitRender (unit, &flags, &time, 0, frames, reinterpret_cast<AudioBufferList*> (&output)) == noErr,
             "AU bypass render failed");
    for (UInt32 ch = 0; ch < outputs; ++ch)
        for (UInt32 i = 0; i < frames; ++i)
        {
            const auto dry = drySample (inputs == 1 ? 0 : ch, i);
            require ((ch == 0 ? left : right)[i] == (std::isfinite (dry) ? dry : 0.f),
                     "AU bypass returned a non-finite sample or changed the dry signal");
        }
    if (inputs == 2 && outputs == 2)
        checkTempo (unit, reinterpret_cast<AudioBufferList*> (&output), frames, time);
    AudioUnitUninitialize (unit);
}

int main (int argc, char** argv)
{
    require (argc == 2, "Expected the AU binary path");
    auto* module = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    require (module, "Cannot load AU binary");
    auto factory = reinterpret_cast<AudioComponentFactoryFunction> (dlsym (module, "SoftLotus_Factory"));
    require (factory, "Missing AU factory");
    // Register the build in this process only, independent of installed versions.
    AudioComponentDescription desc { kAudioUnitType_Effect, 0x536c7473, 0x42414241, 0, 0 }; // Slts, BABA
    auto component = AudioComponentRegister (&desc, CFSTR ("BABA: Soft Lotus"), 1, factory);
    AudioUnit unit = nullptr;
    require (component && AudioComponentInstanceNew (component, &unit) == noErr, "AU creation failed");
    constexpr auto global = kAudioUnitScope_Global;
    constexpr auto property = kAudioUnitProperty_ClassInfo;
    checkParameterText (unit);
    for (auto text : { CFSTR ("5.6 s"), CFSTR ("5,6 s") })
    {
        AudioUnitParameterValueFromString conversion {};
        conversion.inParamID = softlotus::decay;
        conversion.inString = text;
        UInt32 size = sizeof (conversion);
        require (AudioUnitGetProperty (unit, kAudioUnitProperty_ParameterValueFromString, global, 0,
                                       &conversion, &size) == noErr && std::abs (conversion.outValue - 5.6f) < 1e-5f,
                 "AU truncated fractional Decay");
    }
    auto setDecay = [&] (float seconds) {
        require (AudioUnitSetParameter (unit, 0, global, 0, seconds, 0) == noErr, "AU edit failed");
    };
    auto decay = [&] {
        float seconds = 0;
        require (AudioUnitGetParameter (unit, 0, global, 0, &seconds) == noErr, "AU read failed");
        return seconds;
    };
    setDecay (6.5f);
    const auto save = [&] {
        CFPropertyListRef saved = nullptr;
        UInt32 size = sizeof (saved);
        require (AudioUnitGetProperty (unit, property, global, 0, &saved, &size) == noErr && saved,
                 "AU ClassInfo unavailable");
        return static_cast<CFDictionaryRef> (saved);
    };
    const auto payload = [] (CFDictionaryRef dict) {
        auto data = static_cast<CFDataRef> (CFDictionaryGetValue (dict, CFSTR (kAUPresetDataKey)));
        require (data && CFGetTypeID (data) == CFDataGetTypeID(), "Missing AU payload");
        return data;
    };
    auto saved = save();
    // A negative preset names the edited sound, even if the name isn't a valid file name.
    constexpr auto present = kAudioUnitProperty_PresentPreset;
    const AUPreset host { -1, CFSTR ("Intro / Outro") };
    require (AudioUnitSetProperty (unit, present, global, 0, &host, sizeof (host)) == noErr,
             "AU rejected a host-named preset");
    auto named = save();
    const auto label = CFDictionaryGetValue (named, CFSTR (kAUPresetNameKey));
    require (label && CFEqual (label, host.presetName) && CFEqual (payload (saved), payload (named)),
             "AU lost the host preset name or modified the session");
    const auto checkPreset = [&] (const AUPreset& expected) {
        AUPreset current {};
        UInt32 size = sizeof (current);
        require (AudioUnitGetProperty (unit, present, global, 0, &current, &size) == noErr
                 && current.presetNumber == expected.presetNumber && current.presetName
                 && CFEqual (current.presetName, expected.presetName), "AU returned a stale preset");
        CFRelease (current.presetName);
    };
    checkPreset (host);
    const AUPreset factoryPreset { 0, CFSTR ("Soft Lotus") };
    require (AudioUnitSetProperty (unit, present, global, 0, &factoryPreset, sizeof (factoryPreset)) == noErr,
             "AU did not recall a factory preset after a custom preset");
    checkPreset (factoryPreset);
    require (restore (unit, named) == noErr && decay() == 6.5f, "AU lost a custom preset on restore");
    CFRelease (named);
    checkPreset (host);
    require (restore (unit, saved) == noErr, "AU could not restore the original sound");
    checkPreset (factoryPreset);
    setDecay (2.f);
    auto broken = CFDictionaryCreateMutableCopy (nullptr, 0, static_cast<CFDictionaryRef> (saved));
    const UInt8 byte = 0;
    auto data = CFDataCreate (nullptr, &byte, 1);
    CFDictionarySetValue (broken, CFSTR (kAUPresetDataKey), data);
    require (restore (unit, broken) != noErr && std::abs (decay() - 2.f) < 1e-5f, "Invalid AU state applied");
    const auto original = payload (saved);
    const std::span<const UInt8> xml (CFDataGetBytePtr (original), static_cast<size_t> (CFDataGetLength (original)));
    require (restore (unit, saved) == noErr && std::abs (decay() - 6.5f) < 1e-5f, "AU round trip failed");
    const auto bytes = comparisonState (xml);
    auto comparison = CFDataCreate (nullptr, bytes.data(), bytes.size());
    auto session = CFDictionaryCreateMutableCopy (nullptr, 0, saved);
    CFDictionarySetValue (session, CFSTR (kAUPresetDataKey), comparison);
    setDecay (2.f);
    require (restore (unit, session) == noErr && std::abs (decay() - 6.5f) < 1e-5f,
             "AU replaced the edited sound with the factory program");
    auto recalled = save();
    require (CFEqual (comparison, payload (recalled)), "AU lost the program, user references or A/B state");
    const auto name = CFDictionaryGetValue (recalled, CFSTR (kAUPresetNameKey));
    require (name && CFEqual (name, CFSTR ("Bridge")), "AU ClassInfo used a factory name for a user sound");
    setDecay (2.f);
    auto beforeFailure = save();
    const auto initial = checkedSession (xml);
    const auto legacy = legacySingleSound (initial.active, initial.session.slot);
    auto binary = CFDataCreate (nullptr, legacy.data(), legacy.size());
    CFDictionarySetValue (session, CFSTR (kAUPresetDataKey), binary);
    require (restore (unit, session) != noErr, "AU accepted a binary SLP5 session");
    auto afterBinary = save();
    require (CFEqual (beforeFailure, afterBinary) && std::abs (decay() - 2.f) < 1e-5f,
             "Rejected binary AU state changed the current sound or comparison");
    CFRelease (afterBinary);
    CFRelease (binary);
    auto prefix = CFDataCreate (nullptr, bytes.data(), legacy.size());
    CFDictionarySetValue (session, CFSTR (kAUPresetDataKey), prefix);
    require (restore (unit, session) != noErr, "AU accepted incomplete XML at the minimal SLP5 size");
    CFRelease (prefix);
    auto truncated = CFDataCreate (nullptr, bytes.data(), bytes.size() - 1);
    CFDictionarySetValue (session, CFSTR (kAUPresetDataKey), truncated);
    require (restore (unit, session) != noErr, "Truncated AU comparison accepted");
    auto unchanged = save();
    require (CFEqual (payload (beforeFailure), payload (unchanged)), "Failed AU restore changed the comparison");
    checkNotifications (unit, recalled, session);
    CFRelease (unchanged);
    CFRelease (beforeFailure);
    CFRelease (truncated);
    CFRelease (recalled);
    CFRelease (session);
    CFRelease (comparison);
    CFRelease (data);
    CFRelease (broken);
    CFRelease (saved);
    checkBypass (unit, 1, 1);
    checkBypass (unit, 1, 2);
    checkBypass (unit, 2, 2);
    AudioComponentInstanceDispose (unit);
}
