#pragma once

#include "VST3TestHost.h"
#include "ComparisonState.h"

namespace
{
// The VST3 bypass word follows the session, outside its XML document.
std::span<const unsigned char> vstSessionBytes (const MemoryStream& stream)
{
    require (stream.getSize() > static_cast<int32> (sizeof (int32)), "VST3 session is missing");
    return { reinterpret_cast<const unsigned char*> (stream.getData()),
             static_cast<size_t> (stream.getSize()) - sizeof (int32) };
}

bool sameState (const MemoryStream& a, const MemoryStream& b)
{
    return a.getSize() == b.getSize() && std::memcmp (a.getData(), b.getData(), a.getSize()) == 0;
}

void checkConcurrentSave (IComponent& component, IAudioProcessor& processor, IEditController& controller,
                          ProcessData block, ParamID programID, ParamID bypassID)
{
    // A DAW can save on its UI thread while process() publishes a program,
    // a Mix override and bypass. Every byte must belong to one complete block.
    Changes mix, program, bypass;
    mix.id = static_cast<ParamID> (softlotus::parameterCount) + softlotus::effects::outputMix;
    program.id = programID;
    bypass.id = bypassID;
    mix.other = &program;
    program.other = &bypass;
    block.inputParameterChanges = &mix;
    block.numSamples = 64;
    constexpr std::array slots { .2, .8 };
    const auto render = [&] (int side) {
        std::fill_n (block.inputs->channelBuffers64[0], block.numSamples, .125);
        program.value = slots[side];
        mix.value = side ? .37 : .15;
        bypass.value = side ? 0. : 1.;
        return processor.process (block) == kResultOk;
    };
    MemoryStream reference[2];
    for (int side : { 0, 1 })
        require (render (side) && component.getState (&reference[side]) == kResultOk
                 && controller.setParamNormalized (programID, slots[side]) == kResultOk,
                 "Cannot capture the two VST3 program states");
    require (!sameState (reference[0], reference[1]), "VST3 program states were identical");

    // Start each render and save together, without ordering their completion.
    constexpr int rounds = 128;
    std::barrier phase (2);
    bool rendered = true, coherent = true;
    std::thread audio ([&] {
        for (int i = 0; i < rounds; ++i)
        {
            phase.arrive_and_wait();
            rendered &= render (i % 2);
            phase.arrive_and_wait();
        }
    });
    for (int i = 0; i < rounds; ++i)
    {
        phase.arrive_and_wait();
        coherent &= controller.setParamNormalized (programID, slots[i % 2]) == kResultOk;
        for (int j = 0; j < 8; ++j)
        {
            MemoryStream saved;
            coherent &= component.getState (&saved) == kResultOk
                     && (sameState (saved, reference[0]) || sameState (saved, reference[1]));
        }
        phase.arrive_and_wait();
        MemoryStream settled;
        coherent &= component.getState (&settled) == kResultOk && sameState (settled, reference[i % 2]);
    }
    audio.join();
    require (rendered && coherent, "Concurrent VST3 save lost a program or mixed values from different blocks");
}

void checkSyncedBypass (IComponent& component, auto tickIdle)
{
    auto requirements = getInterface<IProcessContextRequirements> (component, INLINE_UID_OF (IProcessContextRequirements));
    require (requirements->getProcessContextRequirements() & IProcessContextRequirements::kNeedTempo,
             "VST3 did not request tempo from the host");
    auto controller = getInterface<IEditController> (component, INLINE_UID_OF (IEditController));
    auto processor = getInterface<IAudioProcessor> (component, INLINE_UID_OF (IAudioProcessor));
    Changes bypass, program;
    auto handler = owned (new ComponentHandler);
    require (controller->setComponentHandler (handler) == kResultOk, "VST3 rejected the host handler");
    for (int index = 0; index < controller->getParameterCount(); ++index)
    {
        ParameterInfo parameter {};
        if (controller->getParameterInfo (index, parameter) != kResultOk) continue;
        if (parameter.flags & ParameterInfo::kIsBypass) bypass.id = parameter.id;
        if (parameter.flags & ParameterInfo::kIsProgramChange) program.id = parameter.id;
    }
    require (bypass.id != kNoParamId, "VST3 bypass parameter missing");
    require (program.id != kNoParamId, "VST3 program parameter missing");

    // Isolate a single pair of synced echoes at 1/8 and dotted 1/8.
    using namespace softlotus::effects;
    const auto set = [&] (FXParameter parameter, double value) {
        const ParamID id = static_cast<int> (softlotus::parameterCount) + parameter;
        require (controller->setParamNormalized (id, controller->plainParamToNormalized (id, value)) == kResultOk,
                 "VST3 delay parameter setup failed");
    };
    require (controller->setParamNormalized (softlotus::feedback, 0.) == kResultOk, "VST3 feedback setup failed");
    for (auto id : { compOn, eqOn, reverbOn, symOn, parallelOn, delayLevel }) set (id, 0);
    set (delayOn, 1);
    set (delayMix, 100);
    set (delaySync, 1);
    set (delayLeftNote, 9);
    set (delayRightNote, 10);

    constexpr int frames = 256;
    auto mono = SpeakerArr::kMono, stereo = SpeakerArr::kStereo;
    ProcessSetup setup { kRealtime, kSample64, frames, 48000. };
    // A host is not required to reactivate the buses after renegotiation.
    require (processor->setBusArrangements (&mono, 1, &mono, 1) == kResultOk
             && processor->setupProcessing (setup) == kResultOk
             && component.activateBus (kAudio, kInput, 0, true) == kResultOk
             && component.activateBus (kAudio, kOutput, 0, true) == kResultOk
             && processor->setBusArrangements (&mono, 1, &stereo, 1) == kResultOk
             && component.setActive (true) == kResultOk && processor->setProcessing (true) == kResultOk,
             "VST3 mono to stereo setup failed");
    std::array<double, frames> left {}, right {};
    double* channels[] { left.data(), right.data() };
    AudioBusBuffers input, output;
    input.numChannels = 1;
    output.numChannels = 2;
    input.channelBuffers64 = output.channelBuffers64 = channels; // In-place left channel.
    ProcessContext context {};
    context.sampleRate = setup.sampleRate;
    ProcessData block;
    block.symbolicSampleSize = kSample64;
    block.numSamples = frames;
    block.numInputs = block.numOutputs = 1;
    block.inputs = &input;
    block.outputs = &output;
    block.processContext = &context;
    const auto process = [&] (double impulse = 0.) {
        left.fill (0.);
        left[0] = impulse;
        require (processor->process (block) == kResultOk, "VST3 synced delay processing failed");
        context.projectTimeSamples += frames;
        block.inputParameterChanges = nullptr;
    };

    context.tempo = 60.;
    process();
    require (processor->getTailSamples() == 22800 && context.tempo == 60.,
             "VST3 must start at 120 BPM when the tempo field is invalid");
    context.state = ProcessContext::kTempoValid;
    ProcessData flush;
    flush.processContext = &context;
    require (processor->process (flush) == kResultOk && processor->getTailSamples() == 40800,
             "VST3 ignored tempo in a parameter-only flush");
    process (.5);
    context.tempo = std::numeric_limits<double>::quiet_NaN();
    process();
    context.state = 0;
    context.tempo = 92.;
    process();
    block.processContext = nullptr;
    for (int offset = 3 * frames; offset < 48000; offset += frames)
    {
        process();
        if (offset <= 24000 && 24000 < offset + frames)
            require (std::abs (left[24000 - offset]) > .1, "VST3 lost the 60 BPM left echo");
        if (offset <= 36000 && 36000 < offset + frames)
            require (std::abs (right[36000 - offset]) > .1, "VST3 lost the 60 BPM right echo");
    }
    require (processor->getTailSamples() == 40800, "VST3 lost the last valid tempo");

    // A pending echo must expire during bypass. The last dry hit must never enter the delay.
    process (.5);
    bypass.value = 1.;
    block.inputParameterChanges = &bypass;
    for (int i = 0; i < 200; ++i) process();
    const auto checkBypass = [&] (int32 expected) {
        MemoryStream state;
        require (controller->getParamNormalized (bypass.id) == expected
                 && component.getState (&state) == kResultOk && state.getSize() >= sizeof (expected)
                 && std::memcmp (state.getData() + state.getSize() - sizeof (expected), &expected, sizeof (expected)) == 0,
                 "Processor-only VST3 bypass differs from the controller or saved state");
        tickIdle();
        require (controller->getParamNormalized (bypass.id) == expected, "Idle reverted VST3 bypass");
    };
    checkBypass (1);
    output.silenceFlags = 3;
    process (-.6123456789);
    require (left[0] == -.6123456789 && right == left && output.silenceFlags == 0,
             "VST3 in-place mono bypass lost a channel");
    left[0] = std::numeric_limits<double>::quiet_NaN();
    left[1] = std::numeric_limits<double>::infinity();
    left[2] = -std::numeric_limits<double>::infinity();
    left[3] = -.375;
    require (processor->process (block) == kResultOk && left == right
             && !left[0] && !left[1] && !left[2] && left[3] == -.375,
             "VST3 bypass passed non-finite input or lost a finite sample");
    bypass.value = 0.;
    block.inputParameterChanges = &bypass;
    for (int i = 0; i < 200; ++i)
    {
        process();
        const auto silent = [] (double v) { return std::abs (v) < 1e-6; };
        require (std::all_of (left.begin(), left.end(), silent) && std::all_of (right.begin(), right.end(), silent),
                 "VST3 replayed an expired or bypassed echo");
    }
    checkBypass (0);
    process (.5);
    require (std::abs (left[0]) < 1e-6 && std::abs (right[0]) < 1e-6, "VST3 bypass remained active");

    bypass.firstOffset = 128;
    bypass.value = 1.;
    bypass.secondOffset = 203;
    bypass.secondValue = 0.;
    block.inputParameterChanges = &bypass;
    left.fill (.125);
    require (processor->process (block) == kResultOk, "VST3 bypass automation failed");
    for (int i = 0; i < frames; ++i)
        for (const auto* channel : channels)
            require (i >= 128 && i < 203 ? channel[i] == .125 : std::abs (channel[i]) < 1e-6,
                     "VST3 bypass changed at the wrong sample");
    bypass.firstOffset = 0;
    bypass.secondOffset = -1;
    flush.inputParameterChanges = &bypass;
    require (processor->process (flush) == kResultOk, "VST3 bypass flush failed");
    block.inputParameterChanges = nullptr;
    process (.375);
    require (left[0] == .375 && left == right, "VST3 ignored a parameter-only bypass");
    bypass.value = 0.;
    require (processor->process (flush) == kResultOk, "VST3 bypass flush release failed");

    // Only the dry signal is audible before the first echo. Jump to dry at
    // sample 240, then return to wet mid-block while bypass crosses the ramp.
    Changes mix;
    mix.id = static_cast<int> (softlotus::parameterCount) + outputMix;
    // The main thread receives the controller notification first.
    set (outputMix, 0);
    mix.firstOffset = 239;
    mix.value = 1.;
    mix.secondOffset = 240;
    mix.secondValue = 0.;
    block.inputParameterChanges = &mix;
    left.fill (.5);
    require (processor->process (block) == kResultOk && left == right, "VST3 Mix jump failed");
    for (int i = 0; i < frames; ++i)
        require (std::abs (left[i] - .5 * std::max (0, i - 239) / 1440.) < 1e-6,
                 "VST3 Mix ramp started before or after the requested offset");
    mix.firstOffset = 31;
    mix.value = 0.;
    mix.secondOffset = 32;
    mix.secondValue = 1.;
    bypass.firstOffset = 48;
    bypass.value = 1.;
    bypass.secondOffset = 64;
    bypass.secondValue = 0.;
    mix.other = &bypass;
    left.fill (.5);
    require (processor->process (block) == kResultOk && left == right
             && left[31] > left[30] && left[32] < left[31]
             && left[47] < left[32] && left[48] == .5 && left[63] == .5 && left[64] < left[47],
             "VST3 lost a Mix or bypass point while merging automation lanes");
    mix.other = nullptr;
    block.inputParameterChanges = nullptr;

    // A single endpoint describes the whole linear curve from sample -1.
    // Feed the same per-sample targets through the 30 ms Mix smoother.
    for (int i = 0; i < 8; ++i) process();
    mix.firstOffset = frames - 1;
    mix.secondOffset = -1;
    block.inputParameterChanges = &mix;
    left.fill (.5);
    require (processor->process (block) == kResultOk && left == right, "VST3 sparse Mix ramp failed");
    float wet = 1;
    for (int i = 0; i < frames; ++i)
    {
        const float target = 1.f - float (i + 1) / frames;
        wet += (target - wet) / 1440.f;
        require (std::abs (left[i] - .5 * (1 - wet)) < 1e-6, "VST3 treated a linear segment as a jump");
    }
    mix.firstOffset = 0;
    block.inputParameterChanges = nullptr;

    // With Mix at zero the bypass bit cannot affect either channel. Race state
    // restore against an in-place mono render, keeping host UI calls off audio.
    set (outputMix, 0);
    for (int i = 0; i < 12; ++i) process();
    MemoryStream saved;
    require (component.getState (&saved) == kResultOk, "VST3 race state setup failed");
    // Finish a restore while the host is supplying points to an older
    // block. Neither its earlier Decay nor its later Mix may leak through.
    std::barrier restore (2);
    Changes decay;
    decay.id = softlotus::decay;
    decay.value = 1.;
    decay.other = &mix;
    mix.firstOffset = 127;
    mix.secondOffset = 128;
    mix.secondValue = .8;
    mix.restoreAtSecondPoint = &restore;
    block.inputParameterChanges = &decay;
    tresult oldResult {};
    std::thread oldBlock ([&] { oldResult = processor->process (block); });
    restore.arrive_and_wait();
    const bool loaded = saved.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
        && component.setState (&saved) == kResultOk;
    restore.arrive_and_wait();
    oldBlock.join();
    mix.restoreAtSecondPoint = nullptr;
    mix.firstOffset = 0;
    mix.secondOffset = -1;
    block.inputParameterChanges = nullptr;
    MemoryStream afterRestore;
    require (loaded && oldResult == kResultOk && component.getState (&afterRestore) == kResultOk
             && sameState (afterRestore, saved),
             "An older VST3 block overwrote part of a restored session");
    for (int i = 0; i < 12; ++i) process();

    std::atomic<bool> running { true };
    bool correct = true;
    std::thread audio ([&] {
        for (int i = 0; i < 2000; ++i)
        {
            left.fill (.5);
            right.fill (0.);
            if (processor->process (block) != kResultOk || left[0] != .5 || left != right) correct = false;
        }
        running = false;
    });
    bool restored = true;
    for (int32 on = 0; running.load(); on ^= 1)
    {
        std::memcpy (saved.getData() + saved.getSize() - sizeof (on), &on, sizeof (on));
        if (saved.seek (0, IBStream::kIBSeekSet, nullptr) != kResultOk || component.setState (&saved) != kResultOk)
            restored = false;
    }
    audio.join();
    require (restored && correct, "Concurrent VST3 restore lost a dry output channel");

    // Remove the racing bypass state before testing program changes.
    int32 off = 0;
    std::memcpy (saved.getData() + saved.getSize() - sizeof (off), &off, sizeof (off));
    program.value = .2;
    program.firstOffset = 128;
    // The implicit Mix value at -1 and the first point at 240 are both
    // zero. A program inside that flat segment cannot change the Mix.
    mix.firstOffset = 240;
    mix.secondOffset = 241;
    mix.secondValue = 1.;
    mix.other = &program;
    block.inputParameterChanges = &mix;
    left.fill (.5);
    require (saved.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk && component.setState (&saved) == kResultOk
             && processor->process (block) == kResultOk
             && std::all_of (left.begin(), left.begin() + 241, [] (double v) { return v == .5; })
             && controller->getParamNormalized (mix.id) == 1., "VST3 program interrupted a flat automation segment");
    mix.firstOffset = 0;
    mix.secondOffset = -1;
    mix.other = nullptr;
    block.inputParameterChanges = nullptr;
    require (saved.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk && component.setState (&saved) == kResultOk,
             "VST3 flat automation reset failed");
    for (int i = 0; i < 12; ++i) process();
    // An early controller notification must not move the program to the
    // beginning of the audio block.
    require (controller->setParamNormalized (program.id, program.value) == kResultOk,
             "VST3 program notification failed");
    left.fill (.5);
    block.inputParameterChanges = &program;
    require (processor->process (block) == kResultOk
             && std::all_of (left.begin(), left.begin() + 128, [] (double value) { return value == .5; })
             && left.back() != .5, "VST3 program started at the wrong offset");
    program.firstOffset = 0;

    // A processor-only program must be visible to a host saving immediately,
    // even before an idle callback and without a restart on the audio thread.
    program.value = .8;
    block.inputParameterChanges = &program;
    process();
    require (controller->getParamNormalized (program.id) == .8 && handler->refreshes == 0,
             "Processor program was ignored or called the controller on the audio thread");
    checkPreset (*controller, softlotus::factoryPresets[4], "Wrong processor-only VST3 program");
    mix.value = .37;
    mix.other = &program;
    block.inputParameterChanges = &mix;
    process();
    MemoryStream edited;
    require (component.getState (&edited) == kResultOk
             && controller->setParamNormalized (program.id, .8) == kResultOk
             && std::abs (controller->getParamNormalized (mix.id) - .37) < .001,
             "A VST3 program echo erased same-block automation");
    require (controller->setParamNormalized (program.id, .2) == kResultOk
             && edited.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk && component.setState (&edited) == kResultOk
             && controller->getParamNormalized (program.id) == .8
             && std::abs (controller->getParamNormalized (mix.id) - .37) < .001,
             "Immediate VST3 save lost a processor program or its automation");
    block.inputParameterChanges = &mix;
    process();
    tickIdle();
    MemoryStream afterIdle;
    require (controller->setParamNormalized (mix.id, mix.value) == kResultOk
             && controller->setParamNormalized (program.id, program.value) == kResultOk
             && std::abs (controller->getParamNormalized (mix.id) - .37) < .001
             && component.getState (&afterIdle) == kResultOk && sameState (afterIdle, edited),
             "Delayed VST3 acknowledgement changed the automated sound or saved state");
    require (controller->setParamNormalized (program.id, program.value) == kResultOk,
             "Intentional VST3 program reselection failed");
    checkPreset (*controller, softlotus::factoryPresets[4], "VST3 discarded an intentional reselection");
    block.inputParameterChanges = &program;
    process();
    tickIdle();
    require (controller->setParamNormalized (mix.id, .15) == kResultOk
             && controller->setParamNormalized (program.id, program.value) == kResultOk,
             "VST3 reselection after an edit failed");
    checkPreset (*controller, softlotus::factoryPresets[4], "VST3 treated a new selection as a stale acknowledgement");
    // The controller can lag by several blocks. Acknowledging the older
    // program must not invalidate the newer program's simultaneous Mix edit.
    const auto send = [&] (double slot, double value) {
        program.value = slot;
        mix.value = value;
        block.inputParameterChanges = &mix;
        process();
    };
    const auto acknowledge = [&] (double slot, double value) {
        require (controller->setParamNormalized (mix.id, value) == kResultOk
                 && controller->setParamNormalized (program.id, slot) == kResultOk, "VST3 acknowledgement failed");
    };
    send (.2, .15);
    send (.8, .37);
    tickIdle();
    acknowledge (.2, .15);
    acknowledge (.8, .37);
    const auto checkLatestEdit = [&] (const char* message) {
        MemoryStream current;
        require (controller->getParamNormalized (program.id) == .8
                 && std::abs (controller->getParamNormalized (mix.id) - .37) < .001
                 && component.getState (&current) == kResultOk && sameState (current, edited), message);
    };
    checkLatestEdit ("Delayed VST3 acknowledgements replaced a newer edit");
    // The first and last programs are identical. Both expect a callback.
    send (.8, .37);
    send (.2, .15);
    send (.8, .37);
    tickIdle();
    acknowledge (.8, .37);
    acknowledge (.2, .15);
    acknowledge (.8, .37);
    checkLatestEdit ("Repeated VST3 program acknowledgements erased automation");
    // The controller can preview both changes together, but the host may
    // split the processor queues across an intervening idle refresh.
    require (controller->setParamNormalized (program.id, .8) == kResultOk
             && controller->setParamNormalized (mix.id, .37) == kResultOk, "VST3 split preview failed");
    block.inputParameterChanges = &program;
    process();
    tickIdle();
    mix.other = nullptr;
    block.inputParameterChanges = &mix;
    process();
    tickIdle();
    checkLatestEdit ("VST3 lost a processor edit after the program refresh");
    mix.other = &program;
    send (.2, .15);
    send (.8, .37);
    tickIdle();
    require (processor->setProcessing (false) == kResultOk, "VST3 stop failed");
    acknowledge (.2, .15);
    checkLatestEdit ("An older VST3 program overwrote the stopped state");
    acknowledge (.8, .37);
    checkLatestEdit ("A VST3 program acknowledgement erased the stopped Mix");
    require (processor->setProcessing (true) == kResultOk, "VST3 slot-first setup failed");
    send (.2, .15);
    send (.8, .37);
    tickIdle();
    require (processor->setProcessing (false) == kResultOk
             && controller->setParamNormalized (program.id, .2) == kResultOk
             && controller->setParamNormalized (mix.id, .15) == kResultOk, "VST3 slot-first update failed");
    checkLatestEdit ("VST3 saved an older Mix between two slot-first acknowledgements");
    require (controller->setParamNormalized (program.id, .8) == kResultOk
             && controller->setParamNormalized (mix.id, .37) == kResultOk, "VST3 second slot-first update failed");
    checkLatestEdit ("VST3 slot-first acknowledgements changed the final Mix");
    require (processor->setProcessing (true) == kResultOk, "VST3 repeated program setup failed");
    send (.8, .15);
    send (.8, .37);
    tickIdle();
    require (processor->setProcessing (false) == kResultOk, "VST3 repeated program stop failed");
    acknowledge (.8, .15);
    acknowledge (.8, .37);
    checkLatestEdit ("An earlier Mix on the same VST3 program replaced the latest edit");
    set (outputMix, 0);
    require (processor->getTailSamples() == 0
             && controller->setParamNormalized (program.id, .8) == kResultOk && processor->getTailSamples() > 0,
             "VST3 ignored a fresh edit or reselection while stopped");
    checkPreset (*controller, softlotus::factoryPresets[4], "Stopped VST3 program selection lost factory values");
    // Controller-first notifications can also span multiple programs.
    require (processor->setProcessing (true) == kResultOk
             && controller->setParamNormalized (program.id, .2) == kResultOk
             && controller->setParamNormalized (program.id, .8) == kResultOk, "VST3 program previews failed");
    send (.2, .15);
    send (.8, .37);
    tickIdle();
    require (processor->setProcessing (false) == kResultOk
             && controller->setParamNormalized (program.id, .2) == kResultOk,
             "VST3 stopped program selection after early notifications failed");
    checkPreset (*controller, softlotus::factoryPresets[1], "VST3 retained an acknowledged program");
    // Some hosts never send controller callbacks for processor programs.
    require (processor->setProcessing (true) == kResultOk, "VST3 restart failed");
    send (.8, .37);
    tickIdle();
    require (processor->setProcessing (false) == kResultOk, "VST3 second stop failed");
    set (outputMix, 0);
    require (processor->getTailSamples() == 0, "A processor-only program blocked a fresh stopped Mix edit");
    for (int32 enabled : { 1, 0 })
    {
        MemoryStream state;
        require (controller->setParamNormalized (bypass.id, enabled) == kResultOk
                 && component.getState (&state) == kResultOk && state.getSize() >= sizeof (enabled)
                 && std::memcmp (state.getData() + state.getSize() - sizeof (enabled), &enabled, sizeof (enabled)) == 0,
                 "VST3 failed to save a stopped bypass edit");
    }

    const auto start = [&] {
        require (processor->setProcessing (true) == kResultOk, "VST3 restart failed");
    };
    const auto stop = [&] {
        tickIdle();
        require (processor->setProcessing (false) == kResultOk, "VST3 stop failed");
    };
    const auto checkStoppedMix = [&] (double expected, const char* message) {
        MemoryStream current;
        require (component.getState (&current) == kResultOk, "Stopped VST3 state could not be read");
        const double savedMix = checkedSession (vstSessionBytes (current)).active[mix.id];
        require (std::abs (controller->getParamNormalized (mix.id) - expected / 100.) < 1e-6
                 && std::abs (savedMix - expected) < .001, message);
    };

    // A delayed bypass value is part of the same processor update. It
    // must not invalidate the pending program and Mix callbacks.
    start();
    program.other = &bypass;
    bypass.value = 1.;
    send (.2, .15);
    bypass.value = 0.;
    send (.8, .37);
    program.other = nullptr;
    stop();
    require (controller->setParamNormalized (bypass.id, 1.) == kResultOk, "VST3 bypass callback failed");
    checkBypass (0);
    acknowledge (.2, .15);
    checkLatestEdit ("A delayed VST3 bypass callback invalidated an earlier program");
    require (controller->setParamNormalized (bypass.id, 0.) == kResultOk, "VST3 bypass release failed");
    acknowledge (.8, .37);
    checkLatestEdit ("A delayed VST3 bypass change erased the final program override");
    for (int enabled : { 1, 0 })
    {
        require (controller->setParamNormalized (bypass.id, enabled) == kResultOk, "Stopped bypass edit failed");
        checkBypass (enabled);
    }

    // A host can queue the entire bank before its controller catches up.
    // Revisiting other slots must not evict the first slot's Mix callback.
    for (bool programFirst : { false, true })
    {
        constexpr std::array slots { 0., .2, .4, .6, 1., .8 };
        constexpr std::array levels { .17, .22, .27, .32, .35, .37 };
        start();
        for (size_t i = 0; i < slots.size(); ++i) send (slots[i], levels[i]);
        stop();
        for (size_t i = 0; i < slots.size(); ++i)
        {
            if (programFirst)
                require (controller->setParamNormalized (program.id, slots[i]) == kResultOk
                         && controller->setParamNormalized (mix.id, levels[i]) == kResultOk,
                         "VST3 bank callbacks failed");
            else acknowledge (slots[i], levels[i]);
            checkLatestEdit ("A different VST3 slot evicted pending Mix automation");
        }
        set (outputMix, 17);
        checkStoppedMix (17, "A consumed VST3 bank callback blocked a fresh edit");
    }

    // Preview either pair early. Neither packing the points into a single
    // call nor splitting at the second point should create an extra echo.
    for (bool split : { false, true })
        for (bool second : { false, true })
        {
            start();
            if (second) acknowledge (.8, .37);
            else acknowledge (.2, .15);
            if (!split)
            {
                program.secondOffset = mix.secondOffset = frames / 2;
                program.secondValue = .8;
                mix.secondValue = .37;
            }
            block.numSamples = split ? frames / 2 : frames;
            send (.2, .15);
            if (split) send (.8, .37);
            block.numSamples = frames;
            program.secondOffset = mix.secondOffset = -1;
            stop();
            if (second) acknowledge (.2, .15);
            else acknowledge (.8, .37);
            checkLatestEdit ("Mixed VST3 notification order lost the final override");
            if (second)
            {
                require (controller->setParamNormalized (program.id, .8) == kResultOk, "VST3 reselection failed");
                checkPreset (*controller, softlotus::factoryPresets[4], "A preview blocked a fresh VST3 selection");
            }
            else
            {
                set (outputMix, 15);
                checkStoppedMix (15, "An early VST3 notification blocked a fresh stopped edit");
            }
        }

    // The first Mix can precede the processor while both slots arrive late.
    start();
    set (outputMix, 15);
    send (.2, .15);
    send (.8, .37);
    stop();
    require (controller->setParamNormalized (program.id, .2) == kResultOk, "VST3 delayed slot failed");
    acknowledge (.8, .37);
    set (outputMix, 15);
    checkStoppedMix (15, "An early Mix without its slot was matched twice");

    start();
    send (.2, .15);
    send (.8, .37);
    stop();
    acknowledge (.2, .15f);
    acknowledge (.8, .37f);
    checkLatestEdit ("Float-rounded VST3 acknowledgements replaced a newer edit");

    const auto slotOnly = [&] {
        program.value = .8;
        block.inputParameterChanges = &program;
        process();
    };
    const auto mixOnly = [&] (double value) {
        mix.other = nullptr;
        mix.value = value;
        block.inputParameterChanges = &mix;
        process();
        mix.other = &program;
    };

    // The second preview may refer to the program just heard. Matching
    // the first slot must leave that second preview available.
    start();
    slotOnly();
    require (controller->setParamNormalized (program.id, .8) == kResultOk, "Initial slot acknowledgement failed");
    acknowledge (.2, .15);
    acknowledge (.8, .37);
    send (.2, .15);
    send (.8, .37);
    stop();
    require (controller->setParamNormalized (program.id, .8) == kResultOk, "Repeated slot selection failed");
    checkPreset (*controller, softlotus::factoryPresets[4], "A prior VST3 slot cancelled a later preview");

    for (bool split : { false, true })
    {
        // Slot first. Both Mix points can share the following host buffer.
        start();
        slotOnly();
        block.numSamples = split ? frames / 2 : frames;
        mix.secondOffset = split ? -1 : frames / 2;
        mix.secondValue = .23;
        mixOnly (.37);
        mix.secondOffset = -1;
        if (split) mixOnly (.23);
        block.numSamples = frames;
        stop();
        set (outputMix, 37);
        checkStoppedMix (23, "A split VST3 program acknowledgement erased subsequent automation");
        acknowledge (.8, .23);
        checkStoppedMix (23, "A delayed slot reset the latest Mix");
        set (outputMix, 37);
        checkLatestEdit ("A split VST3 program acknowledgement was applied twice");

        // Mix first. The earlier value is explicit even before the slot.
        start();
        if (split)
        {
            block.numSamples = frames / 2;
            mixOnly (.15);
            send (.8, .37);
            block.numSamples = frames;
        }
        else
        {
            program.firstOffset = mix.secondOffset = frames / 2;
            mix.secondValue = .37;
            send (.8, .15);
            program.firstOffset = 0;
            mix.secondOffset = -1;
        }
        stop();
        set (outputMix, 15);
        checkLatestEdit ("A Mix point before a VST3 program erased the later override");
        acknowledge (.8, .37);
        checkLatestEdit ("A delayed program after a leading Mix reset the override");
    }

    // Ordinary automation must not block a fresh stopped edit back to an
    // earlier value. A resolved slot or an intervening buffer closes the pair.
    const auto checkIndependentMix = [&] {
        mix.secondOffset = frames / 2;
        mix.secondValue = .23;
        mixOnly (.37);
        mix.secondOffset = -1;
        stop();
        set (outputMix, 37);
        checkStoppedMix (37, "Ordinary VST3 automation blocked a fresh stopped edit");
    };
    start();
    slotOnly();
    require (controller->setParamNormalized (program.id, .8) == kResultOk, "Slot acknowledgement failed");
    checkIndependentMix();
    start();
    send (.8, .15);
    checkIndependentMix();
    start();
    slotOnly();
    process();
    checkIndependentMix();
    start();
    mixOnly (.15);
    process();
    send (.8, .37);
    stop();
    set (outputMix, 15);
    checkStoppedMix (15, "An earlier VST3 block was attached to a later program across silence");

    // A program recall changes all controls, but only explicit parameter
    // points have corresponding automation notifications. Delay On is 1
    // in the first program and 0 in the second.
    start();
    for (double slot : { .2, .8 })
    {
        program.value = slot;
        block.inputParameterChanges = &program;
        process();
    }
    stop();
    const ParamID delayID = static_cast<int> (softlotus::parameterCount) + delayOn;
    require (controller->getParamNormalized (delayID) == 0., "Wrong processor-only Delay On setup");
    set (delayOn, 1);
    MemoryStream stoppedDelay;
    require (component.getState (&stoppedDelay) == kResultOk, "Stopped Delay On save failed");
    const double savedDelay = checkedSession (vstSessionBytes (stoppedDelay)).active[delayID];
    require (controller->getParamNormalized (delayID) == 1. && savedDelay == 1.,
             "A processor-only program blocked a fresh Delay On edit");

    start();
    send (.2, .15);
    send (.8, .37);
    stop();
    set (outputMix, 0);
    set (outputMix, 37);
    checkLatestEdit ("An old program blocked a stopped Mix edit back to its earlier value");
    require (controller->setParamNormalized (program.id, .2) == kResultOk, "Stopped reselection failed");
    checkPreset (*controller, softlotus::factoryPresets[1], "A fresh stopped selection matched a stale program");

    // Both programs have an explicit Mix override in a single host block.
    for (double first : { .2, .8 })
    {
        start();
        program.secondOffset = mix.secondOffset = 128;
        program.secondValue = .8;
        mix.secondValue = .37;
        send (first, .15);
        program.secondOffset = mix.secondOffset = -1;
        stop();
        acknowledge (first, .15);
        checkLatestEdit ("An earlier point from the same VST3 block replaced the final Mix");
        acknowledge (.8, .37);
        checkLatestEdit ("Two programs in one VST3 block lost the second Mix edit");
    }

    // The same program may repeat many times before the UI thread catches
    // up. Receiving the early Mix points confirms a longer queue. They must
    // not undo the final edit or consume a subsequent deliberate selection.
    for (bool programFirst : { false, true })
    {
        constexpr std::array levels { .05, .07, .11, .15, .19, .22, .25, .29, .31, .37 };
        start();
        for (auto level : levels) send (.8, level);
        stop();
        for (auto level : levels)
        {
            if (programFirst)
                require (controller->setParamNormalized (program.id, .8) == kResultOk
                         && controller->setParamNormalized (mix.id, level) == kResultOk,
                         "VST3 repeated program callbacks failed");
            else acknowledge (.8, level);
            checkLatestEdit ("A long series of VST3 callbacks reset the final Mix");
        }
        require (controller->setParamNormalized (program.id, .8) == kResultOk, "VST3 reselection failed");
        checkPreset (*controller, softlotus::factoryPresets[4], "VST3 counted excess program callbacks");
    }

    // If the host drops the first callback, only the four newest pairs
    // remain outstanding. The next selection must recall the factory sound.
    start();
    for (double value : { .05, .15, .22, .29, .37 }) send (.8, value);
    stop();
    for (double value : { .15, .22, .29, .37 })
    {
        acknowledge (.8, value);
        checkLatestEdit ("A delayed VST3 update escaped the notification history");
    }
    require (controller->setParamNormalized (program.id, .8) == kResultOk, "VST3 reselection after dropped callback failed");
    checkPreset (*controller, softlotus::factoryPresets[4], "A dropped VST3 callback blocked a new selection");

    // A host can refresh another control between playback and the
    // outstanding acknowledgements without changing the sound.
    start();
    send (.2, .15);
    send (.8, .37);
    stop();
    require (controller->setParamNormalized (bypass.id, 0.) == kResultOk, "Bypass refresh failed");
    set (delayOn, 0);
    acknowledge (.2, .15);
    acknowledge (.8, .37);
    checkLatestEdit ("A redundant VST3 refresh discarded pending program notifications");

    // A point already previewed on the controller has no delayed callback
    // left to consume the next independent stopped edit.
    start();
    require (controller->setParamNormalized (program.id, .8) == kResultOk, "VST3 program preview failed");
    set (outputMix, 37);
    send (.8, .37);
    mix.other = nullptr;
    mix.value = .23;
    block.inputParameterChanges = &mix;
    process();
    stop();
    set (outputMix, 37);
    checkLatestEdit ("A VST3 preview was counted again as a processed edit");
    mix.other = &program;

    // An explicit point may arrive after its slot, even for the last
    // program. Match the delayed point once without blocking a new edit.
    start();
    send (.8, .37);
    mix.other = nullptr;
    mix.value = .23;
    block.inputParameterChanges = &mix;
    process();
    stop();
    require (controller->setParamNormalized (program.id, .8) == kResultOk
             && controller->setParamNormalized (mix.id, .37) == kResultOk
             && std::abs (controller->getParamNormalized (mix.id) - .23) < .001,
             "A slot-first VST3 update erased subsequent automation");
    set (outputMix, 37);
    checkLatestEdit ("A VST3 acknowledgement was applied more than once");

    start();
    checkConcurrentSave (component, *processor, *controller, block, program.id, bypass.id);
    stop();

    // An inactive input can still have a bus descriptor and channel pointers.
    require (component.setActive (false) == kResultOk
             && component.activateBus (kAudio, kInput, 0, false) == kResultOk
             && processor->setBusArrangements (&mono, 1, &stereo, 1) == kResultOk
             && component.setActive (true) == kResultOk && processor->setProcessing (true) == kResultOk,
             "VST3 inactive input setup failed");
    bypass.firstOffset = 0;
    bypass.secondOffset = -1;
    block.inputParameterChanges = &bypass;
    process (.5);
    require (left.front() == 0 && right.front() == 0, "VST3 processed an inactive input bus");
    require (processor->setProcessing (false) == kResultOk && component.setActive (false) == kResultOk,
             "VST3 synced delay deactivation failed");
    // When stopped, the host may save without another processor callback.
    set (outputMix, 0);
    MemoryStream stopped;
    require (component.getState (&stopped) == kResultOk && !processor->getTailSamples()
             && stopped.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk && component.setState (&stopped) == kResultOk
             && controller->getParamNormalized (mix.id) == 0., "VST3 dropped a stopped controller edit");
    require (!handler->latencyChanges && !processor->getLatencySamples(),
             "VST3 requested a latency restart for a fixed zero-latency plug-in");
}

void checkCombinedRamps (auto createComponent)
{
    // Compare the same warmed reverb with each lane encoded as a single
    // endpoint or a point per sample. Keep the tail to expose EQ and Decay.
    constexpr int frames = 257;
    constexpr ParamID fx = softlotus::parameterCount;
    const auto render = [&] (bool dense) {
        auto component = createComponent();
        auto controller = getInterface<IEditController> (*component, INLINE_UID_OF (IEditController));
        Changes mix, frequency, decay;
        mix.other = &frequency;
        frequency.other = &decay;
        const auto ramp = [&] (Changes& lane, ParamID id, double from, double to) {
            require (controller->setParamNormalized (id, from) == kResultOk, "VST3 ramp initialization failed");
            lane.id = id;
            lane.firstOffset = frames - 1;
            lane.value = to;
            lane.rampStart = from;
            lane.rampSamples = dense ? frames : 0;
        };
        ramp (mix, fx + softlotus::effects::outputMix, .25, .875);
        ramp (frequency, fx + softlotus::effects::eqFrequency, 0., .625);
        ramp (decay, softlotus::decay, 1., .125);
        // An unchanged fourth lane makes the dense reference use the general
        // per-sample path, independently of the batched three-lane render.
        Changes unchanged;
        unchanged.id = softlotus::feedback;
        unchanged.value = controller->getParamNormalized (unchanged.id);
        if (dense) decay.other = &unchanged;
        std::vector<float> audio;
        processStereo (*component, 48000, frames, [&] (IAudioProcessor& processor, ProcessData& data) {
            std::array<float, frames> input {}, left {}, right {};
            input.front() = .25f;
            float* in[] { input.data(), input.data() };
            float* out[] { left.data(), right.data() };
            data.inputs->channelBuffers32 = in;
            data.outputs->channelBuffers32 = out;
            for (int block = 0; block < 96; ++block)
            {
                data.inputParameterChanges = block == 48 ? &mix : nullptr;
                require (processor.process (data) == kResultOk, "VST3 combined ramp processing failed");
                data.processContext->projectTimeSamples += frames;
                if (block < 48) continue;
                audio.insert (audio.end(), left.begin(), left.end());
                audio.insert (audio.end(), right.begin(), right.end());
            }
            for (auto* lane : { &mix, &frequency, &decay })
                require (std::abs (controller->getParamNormalized (lane->id) - lane->value) < 1e-6,
                         "VST3 lost a combined ramp endpoint");
        });
        return audio;
    };
    const auto sparse = render (false), dense = render (true);
    require (std::equal (sparse.begin(), sparse.end(), dense.begin(), dense.end(),
                         [] (float a, float b) { return std::abs (a - b) < 1e-6f; }),
             "VST3 sparse Mix, EQ and Decay ramps differ from per-sample automation");
}
}
