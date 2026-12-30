#include "CLAPBenchmark.h"
#include "CLAPState.h"
#include "ComparisonState.h"
#include "SoftLotusVersion.h"

#include <algorithm>
#include <array>
#include <barrier>
#include <clocale>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{
void require (bool condition, const char* message)
{
    if (! condition)
        throw std::runtime_error (message);
}

int tailChanges = 0;
int latencyChanges = 0;
int restartRequests = 0;

void checkDecimalInput (const clap_plugin_t* plugin)
{
    const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    require (params, "Missing CLAP parameters");
    const auto parse = [&] (clap_id id, const char* text) {
        double value = 0;
        require (params->text_to_value (plugin, id, text, &value), "CLAP text conversion failed");
        return value;
    };
    // Compare to a known normalized value so two equally truncated inputs cannot pass.
    const auto decay = softlotus::decay;
    const auto& spec = softlotus::parameterSpecs[decay];
    const double expected = std::pow ((3.45 - spec.minimum) / (spec.maximum - spec.minimum), spec.skew);
    for (auto text : { "3.45", "3,45", "3.45 s", " 3,45s " })
        require (std::abs (parse (decay, text) - expected) < 1e-6, "CLAP truncated fractional Decay");
    char display[64] {};
    require (params->value_to_text (plugin, decay, expected, display, sizeof (display))
                 && std::abs (parse (decay, display) - expected) < 1e-6, "CLAP Decay display did not round trip");
    constexpr auto mix = fxID (softlotus::effects::outputMix);
    for (auto text : { "42.5 %", "42,5%", "4,25e1" })
        require (std::abs (parse (mix, text) - .425) < 1e-6, "CLAP lost a fractional percentage");
    double original = 0;
    require (params->get_value (plugin, mix, &original), "Cannot read Output Mix");
    for (auto text : { "4,2.5", "4,,2", "nan", "42 s", "" })
        require (parse (mix, text) == original, "Malformed input changed Output Mix");
    constexpr auto sync = fxID (softlotus::effects::delaySync);
    constexpr auto note = fxID (softlotus::effects::delayRightNote);
    require (parse (sync, "ON") == 1. && parse (sync, " off ") == 0., "CLAP lost toggle labels");
    require (parse (note, "1/8D") == 10. && parse (note, " 1/8d ") == 10., "CLAP lost note labels");
    for (auto text : { "1/64", "bad", "", " " })
        for (auto id : { note, sync })
        {
            double result = .375;
            require (!params->text_to_value (plugin, id, text, &result) && result == .375,
                     "CLAP silently mapped an unknown label to a value");
        }
}

// The comparison fixture contains two user references, followed by the A/B record.
void checkSessionRecords (const clap_plugin_t* plugin, const CLAPState& original, const CLAPState& comparison)
{
    constexpr auto sound = sizeof (softlotus::SoundValues);
    constexpr auto name = sizeof (softlotus::UserPreset::name);
    constexpr auto mask = sound + 3 * sizeof (int32_t);
    constexpr auto active = mask + sizeof (int32_t);
    constexpr auto alternate = active + name + sound;
    constexpr auto pair = alternate + name + sound;
    constexpr uint32_t factoryTag = 0x534c4631;
    CLAPState saved;
    const auto reject = [&] (CLAPState& broken) {
        require (!broken.load (plugin) && saved.save (plugin) && saved.bytes == original.bytes,
                 "Malformed session record accepted or changed the current sound");
    };
    const auto corrupt = [&] (size_t offset, auto value) {
        auto broken = comparison;
        std::memcpy (broken.bytes.data() + offset, &value, sizeof (value));
        reject (broken);
    };
    corrupt (sound, factoryTag); // Internal recalls cannot carry user or A/B records.
    corrupt (mask, int32_t { 4 });
    corrupt (pair + sizeof (int32_t), int32_t { 2 }); // Invalid active side.
    corrupt (pair + 2 * sizeof (int32_t), int32_t { -1 });
    for (auto ref : { active, alternate })
    {
        corrupt (ref + name - 1, 'x'); // Missing final NUL.
        corrupt (ref + name, std::numeric_limits<double>::quiet_NaN());
    }
    auto orphan = comparison;
    orphan.bytes.resize (pair);
    reject (orphan);

    // Recalling a factory preset replaces the active reference only. Keep
    // the edited opposite sound, its reference and the B-side selection.
    auto factory = original;
    std::memcpy (factory.bytes.data() + sound, &factoryTag, sizeof (factoryTag));
    auto expected = comparison;
    std::copy (original.bytes.begin(), original.bytes.end(), expected.bytes.begin());
    expected.bytes.erase (expected.bytes.begin() + active, expected.bytes.begin() + alternate);
    constexpr int32_t alternateOnly = 2;
    std::memcpy (expected.bytes.data() + mask, &alternateOnly, sizeof (alternateOnly));
    auto both = comparison;
    require (both.load (plugin) && factory.load (plugin) && saved.save (plugin) && saved.bytes == expected.bytes
             && expected.load (plugin) && saved.save (plugin) && saved.bytes == expected.bytes,
             "Factory recall lost the alternate user sound or restored the active reference");
}

void checkState (const clap_plugin_t* plugin)
{
    const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    require (params && params->count (plugin) == 43, "Expected 43 CLAP parameters");
    constexpr auto mixID = fxID (softlotus::effects::outputMix);
    const auto mix = [&] {
        double value = 0;
        require (params->get_value (plugin, mixID, &value), "Output Mix unavailable");
        return value;
    };
    CLAPState original, edited;
    require (original.save (plugin), "CLAP state save failed");
    const auto initial = mix();
    clap_event_param_value_t event {};
    event.header = { sizeof (event), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
    event.note_id = event.port_index = event.channel = event.key = -1;
    clap_input_events_t in { &event, [] (const clap_input_events_t*) { return 1u; },
        [] (const clap_input_events_t* list, uint32_t) { return &static_cast<const clap_event_param_value_t*> (list->ctx)->header; } };
    clap_output_events_t out { nullptr, [] (const clap_output_events_t*, const clap_event_header_t*) { return true; } };
    const auto before = tailChanges;
    // CLAP stepped controls truncate fractional values before display and use.
    for (auto id : { fxID (softlotus::effects::delaySync), fxID (softlotus::effects::delayRightNote) })
    {
        event.param_id = id;
        event.value = id == fxID (softlotus::effects::delaySync) ? .75 : 9.75;
        params->flush (plugin, &in, &out);
        char display[64] {};
        double actual {}, parsed {};
        require (params->get_value (plugin, id, &actual) && actual == std::trunc (event.value)
                 && params->value_to_text (plugin, id, event.value, display, sizeof (display))
                 && params->text_to_value (plugin, id, display, &parsed) && parsed == actual,
                 "CLAP rounded a stepped parameter in flush or display");
    }
    require (original.load (plugin), "CLAP stepped parameter reset failed");
    event.param_id = mixID;
    event.value = 0.;
    params->flush (plugin, &in, &out);
    event.value = .37;
    params->flush (plugin, &in, &out);
    require (tailChanges == before, "Inactive flush called the audio-thread tail extension");
    require (std::abs (mix() - .37) < 1e-6 && edited.save (plugin), "CLAP edit failed");
    CLAPState comparison, roundTrip;
    comparison.bytes = comparisonState (edited.bytes);
    require (comparison.load (plugin) && roundTrip.save (plugin) && roundTrip.bytes == comparison.bytes,
             "CLAP lost the slot, user references or A/B settings");
    // Reject invalid values on either side before applying any of the edited sound.
    require (original.load (plugin), "CLAP original state restore failed");
    const auto rejectValue = [&] (clap_id id, double invalid) {
        for (bool active : { true, false })
        {
            auto broken = comparison;
            const auto start = active ? 0 : broken.bytes.size() - sizeof (softlotus::SoundValues);
            std::memcpy (broken.bytes.data() + start + id * sizeof (double), &invalid, sizeof (invalid));
            require (!broken.load (plugin), active ? "Invalid active sound accepted" : "Invalid alternate sound accepted");
            require (roundTrip.save (plugin) && roundTrip.bytes == original.bytes, "Failed CLAP restore changed state");
        }
    };
    rejectValue (softlotus::decay, 41.);
    rejectValue (fxID (softlotus::effects::compOn), .5);
    rejectValue (fxID (softlotus::effects::shimmer), std::numeric_limits<double>::quiet_NaN());
    rejectValue (fxID (softlotus::effects::delayRightNote), 10.5);
    checkSessionRecords (plugin, original, comparison);
    // Recover manual times on both sides and both embedded references.
    for (int32_t oldSlot : { 3, 4, 5, 6, 7, 8 })
    {
        auto legacy = comparison;
        auto expected = comparison;
        const auto setSlots = [] (auto& bytes, int32_t tag, int32_t active, int32_t other) {
            constexpr auto size = sizeof (softlotus::SoundValues);
            std::memcpy (bytes.data() + size, &tag, sizeof (tag));
            std::memcpy (bytes.data() + size + sizeof (tag), &active, sizeof (active));
            std::memcpy (bytes.data() + bytes.size() - size - sizeof (other), &other, sizeof (other));
        };
        const bool sixPrograms = oldSlot == 3;
        setSlots (legacy.bytes, sixPrograms ? 0x534c5034 : 0x534c5033, oldSlot, sixPrograms ? 5 : 8);
        setSlots (expected.bytes, 0x534c5035, sixPrograms ? 3 : oldSlot == 5 ? 4 : oldSlot == 8 ? 5 : 0, 5);
        constexpr auto size = sizeof (softlotus::SoundValues);
        constexpr auto name = sizeof (softlotus::UserPreset::name);
        constexpr std::array<double, 3> defaults { 0, 9, 10 };
        for (auto end : { expected.bytes.size(), 3 * size + 16 + 2 * name, 2 * size + 16 + name, size })
        {
            const auto start = end - sizeof (defaults);
            legacy.bytes.erase (legacy.bytes.begin() + start, legacy.bytes.begin() + end);
            std::memcpy (expected.bytes.data() + start, defaults.data(), sizeof (defaults));
        }
        require (legacy.load (plugin) && roundTrip.save (plugin) && roundTrip.bytes == expected.bytes,
                 "Legacy A/B slot migration changed saved sounds");
    }
    auto obsolete = original;
    const uint32_t previousTag = 0x534c5032;
    std::memcpy (obsolete.bytes.data() + sizeof (softlotus::SoundValues), &previousTag, sizeof (previousTag));
    require (!obsolete.load (plugin), "Accepted retired session tag");
    auto truncated = comparison;
    truncated.bytes.pop_back();
    require (original.load (plugin) && !truncated.load (plugin) && roundTrip.save (plugin)
             && roundTrip.bytes == original.bytes && comparison.load (plugin),
             "Truncated comparison changed the CLAP state");
    for (const int change : { -1, 1, 4 })
    {
        auto broken = original;
        broken.bytes.resize (original.bytes.size() + change);
        require (!broken.load (plugin) && std::abs (mix() - .37) < 1e-6,
                 "Invalid CLAP state accepted or partially applied");
    }
    require (original.load (plugin) && mix() == initial
             && edited.load (plugin) && std::abs (mix() - .37) < 1e-6
             && original.load (plugin), "CLAP parameter round trip failed");
}

// Run a second instance without the host tail extension. Only the process
// return code can tell this host to keep rendering until both taps arrive.
void checkLocalTail (const clap_plugin_t* plugin)
{
    using namespace softlotus::effects;
    CLAPState state;
    require (state.save (plugin), "Cannot capture delay test state");
    const auto set = [&] (clap_id id, double value) {
        std::memcpy (state.bytes.data() + id * sizeof (double), &value, sizeof (value));
    };
    for (auto id : { compOn, eqOn, reverbOn, symOn }) set (fxID (id), 0);
    set (softlotus::feedback, 0);
    set (fxID (delayMix), 100);
    set (fxID (delayLevel), 0);
    require (state.load (plugin), "Cannot isolate the synced delay");

    static constexpr int frames = 256;
    require (plugin->activate (plugin, 48000, 1, frames) && plugin->start_processing (plugin),
             "Cannot start local CLAP tail test");
    std::array<float, frames> signal {}, left {}, right {};
    float* in[] { signal.data(), signal.data() };
    float* out[] { left.data(), right.data() };
    clap_audio_buffer_t input { in, nullptr, 2, 0, 0 }, output { out, nullptr, 2, 0, 0 };
    clap_event_param_value_t mix {};
    mix.header = { sizeof (mix), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
    mix.param_id = fxID (outputMix);
    mix.note_id = mix.port_index = mix.channel = mix.key = -1;
    clap_input_events_t events { nullptr,
        [] (const clap_input_events_t* list) { return list->ctx ? 1u : 0u; },
        [] (const clap_input_events_t* list, uint32_t) {
            return &static_cast<const clap_event_param_value_t*> (list->ctx)->header;
        } };
    clap_output_events_t replies { nullptr, [] (const clap_output_events_t*, const clap_event_header_t*) { return true; } };
    clap_process_t block {};
    block.frames_count = frames;
    block.audio_inputs = &input;
    block.audio_outputs = &output;
    block.audio_inputs_count = block.audio_outputs_count = 1;
    block.in_events = &events;
    block.out_events = &replies;
    const auto process = [&] (double amount = -1.) {
        events.ctx = amount < 0 ? nullptr : &mix;
        mix.value = amount;
        const auto status = plugin->process (plugin, &block);
        require (status != CLAP_PROCESS_ERROR, "Local CLAP processing failed");
        if (block.steady_time >= 0) block.steady_time += frames;
        signal.front() = 0;
        return status;
    };
    const auto checkEchoes = [&] (int first, int second) {
        signal.front() = .4f;
        std::array<int, 2> heard { -1, -1 };
        for (int start = 0; start <= second; start += frames)
        {
            require (process (start == 0 ? 1. : -1.) == CLAP_PROCESS_CONTINUE, "CLAP slept before an echo");
            if (start == 0) continue; // The Mix ramp passes some of the dry impulse.
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < frames; ++i)
                    if (heard[ch] < 0 && std::abs (out[ch][i]) > .01f) heard[ch] = start + i;
        }
        require (heard == std::array { first, second }, "Incorrect CLAP echo times");
    };

    // Left Note 9.75 must select the straight eighth at index 9.
    mix.param_id = fxID (delayLeftNote);
    process (9.75);
    mix.param_id = fxID (outputMix);
    checkEchoes (12000, 18000);
    plugin->reset (plugin);

    // With no echo due yet, only the dry part of the 30 ms Mix ramp is audible.
    std::array points { mix, mix, mix };
    points[0].header.time = points[1].header.time = 240;
    points[0].value = .5;
    points[1].value = 0.;
    points[2].header.time = 248;
    points[2].value = 1.;
    clap_input_events_t changes { points.data(),
        [] (const clap_input_events_t*) { return 3u; },
        [] (const clap_input_events_t* list, uint32_t index) {
            return &static_cast<const clap_event_param_value_t*> (list->ctx)[index].header;
        } };
    signal.fill (.5f);
    block.in_events = &changes;
    process();
    for (const auto* channel : out)
    {
        require (std::all_of (channel, channel + 240, [] (float x) { return x == 0; }),
                 "CLAP automation affected earlier samples");
        require (std::abs (channel[240] - .5f / 1440) < 1e-6f && channel[247] > channel[240]
                 && channel[248] < channel[247], "CLAP lost a Mix point or its smoothing");
    }
    block.in_events = &events;
    signal.fill (0);
    plugin->reset (plugin);

    // Hide an impulse in the wet path. A contiguous restart or one skipped
    // buffer preserves its timing. Stale history must not play after sleep.
    const auto checkWake = [&] (int gap, bool stop) {
        plugin->reset (plugin);
        block.steady_time = gap < 0 ? -1 : 0;
        process (0.);
        for (int i = 0; i < 8; ++i) process();
        signal.front() = .4f;
        process();
        require (process() == CLAP_PROCESS_CONTINUE_IF_NOT_QUIET, "Dry CLAP mix would not sleep");
        if (stop) plugin->stop_processing (plugin);
        if (gap > 0) block.steady_time += gap;
        if (stop) require (plugin->start_processing (plugin), "CLAP could not restart after sleep");
        std::array<int, 2> heard { -1, -1 };
        for (int offset = 0; offset < 19000; offset += frames)
        {
            process (offset == 0 ? 1. : -1.);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < frames; ++i)
                    if (heard[ch] < 0 && std::abs (out[ch][i]) > .01f) heard[ch] = offset + i;
        }
        if (gap > frames || (gap < 0 && stop))
            require (heard == std::array { -1, -1 }, "CLAP replayed an impulse from before sleep");
        else
        {
            const int elapsed = 2 * frames + std::max (gap, 0);
            require (heard == std::array { 12000 - elapsed, 18000 - elapsed }, "CLAP lost or mistimed a pending echo");
        }
    };
    checkWake (0, true);
    checkWake (frames, true);
    checkWake (2 * 48000, false);
    checkWake (30 * 48000, true);
    checkWake (-1, false);
    checkWake (-1, true);
    plugin->reset (plugin);
    block.steady_time = 0;

    int silentBlocks = 0;
    while (++silentBlocks < 100 && process() != CLAP_PROCESS_SLEEP) {}
    require (silentBlocks < 100, "CLAP never slept after silence");
    clap_event_transport_t transport {};
    transport.flags = CLAP_TRANSPORT_HAS_TEMPO;
    block.transport = &transport;

    // Prime both taps and compare a dense Mix lane interrupted by a Delay
    // Level event, then a 120-144 BPM sweep and its queued 30 ms crossfades.
    constexpr int mixFrames = 2 * frames, rampFrames = 12 * frames;
    const auto renderMotion = [&] (int stride) {
        require (state.load (plugin), "Cannot reset CLAP automation test");
        plugin->reset (plugin);
        transport.tempo = 120.;
        for (int k = 0; k < 76; ++k)
        {
            for (int i = 0; i < frames; ++i) signal[i] = .25f * std::sin (.071f * (k * frames + i));
            process();
        }
        signal.fill (0);
        std::array<clap_event_param_value_t, mixFrames> lane;
        for (int i = 0; i < mixFrames; ++i)
        {
            lane[i] = mix;
            lane[i].header.time = i % stride;
            lane[i].value = .2 + .6 * i / mixFrames;
        }
        lane[frames + 97].param_id = fxID (delayLevel);
        auto dense = changes;
        dense.size = [] (const clap_input_events_t*) { return uint32_t (frames); };
        if (stride == 1) dense.size = events.size;
        auto span = block;
        span.frames_count = stride;
        std::vector<std::array<float, 2>> audio;
        for (int t = 0; t < mixFrames + 2 * rampFrames; t += stride)
        {
            if (t < mixFrames) dense.ctx = &lane[t];
            span.in_events = t < mixFrames ? &dense : &events;
            // The reference supplies an explicit BPM per sample, without tempo_inc.
            const int ramp = std::clamp (t - mixFrames, 0, rampFrames);
            transport.tempo = 120. + ramp / 128.;
            transport.tempo_inc = stride > 1 && t >= mixFrames && ramp < rampFrames ? 1. / 128. : 0.;
            require (plugin->process (plugin, &span) != CLAP_PROCESS_ERROR, "CLAP automation render failed");
            for (int i = 0; i < stride; ++i) audio.push_back ({ left[i], right[i] });
            span.steady_time += stride;
        }
        return audio;
    };
    const auto reference = renderMotion (1);
    require (std::any_of (reference.begin() + mixFrames + rampFrames, reference.end(),
                         [] (auto sample) { return std::abs (sample[0]) > .01f && std::abs (sample[1]) > .01f; }),
             "CLAP automation reference has no audible tap after the tempo ramp");
    const auto full = renderMotion (frames);
    for (size_t i = 0; i < reference.size(); ++i)
        for (int ch : { 0, 1 })
            require (std::abs (reference[i][ch] - full[i][ch]) < 1.e-6f, "CLAP automation changed with block size");

    // At either tempo the third buffer contains the fading tap. With
    // Symphonic downstream, start the fade two buffers earlier so the
    // voices emerge in the seventh buffer, after the delay has faded out.
    const auto delayOnly = state;
    const auto checkFade = [&] (FXParameter target, bool retime, bool modulated) {
        state = delayOnly;
        if (modulated)
        {
            set (fxID (symOn), 1);
            set (fxID (symMix), 100);
            set (fxID (symDepth), 0);
            set (fxID (symLevel), 0);
        }
        require (state.load (plugin), "Cannot reset the delay test state");
        plugin->reset (plugin);
        transport.tempo = retime ? 60. : 120.;
        for (int i = 0; i < 8; ++i) process();
        signal.front() = .4f;
        const int tap = retime ? 24000 : 12000;
        for (int i = 0; i < tap / frames - (modulated ? 4 : 2); ++i) process();
        mix.param_id = fxID (target);
        transport.tempo = 120.;
        for (int i = 0; i < (modulated ? 7 : 3); ++i)
            require (process (i == 0 && !retime ? 0. : -1.) == CLAP_PROCESS_CONTINUE,
                     "CLAP slept before the fading echo reached the output");
        const auto peak = *std::max_element (left.begin(), left.end());
        require (modulated ? peak > .02f : left[tap % frames] > .1f, "CLAP lost a fading echo");
        const auto expected = !retime && target == outputMix ? CLAP_PROCESS_CONTINUE_IF_NOT_QUIET : CLAP_PROCESS_SLEEP;
        for (int i = 0; i < 100; ++i)
            if (process() == expected) return;
        require (false, "CLAP stayed awake after the new tail expired");
    };
    for (bool modulated : { false, true })
    {
        checkFade (delayMix, false, modulated);
        checkFade (delayOn, false, modulated);
        checkFade (delaySync, true, modulated);
    }
    checkFade (outputMix, false, false);
    plugin->reset (plugin);
    checkEchoes (12000, 18000); // 120 BPM, first wet block also contains the impulse.

    transport.tempo = 60.;
    // Let the first impulse pass the new, longer taps before the next hit.
    for (int i = 0; i < 80; ++i) process();
    transport.flags = CLAP_TRANSPORT_IS_PLAYING;
    transport.tempo = 92.; // Invalid without the flag. Keep 60 BPM.
    checkEchoes (24000, 36000);

    // A point halfway through the block and a ramp over the whole block
    // both arrive at 60 BPM. Later partial updates must retain that tempo.
    const auto* tail = static_cast<const clap_plugin_tail_t*> (plugin->get_extension (plugin, CLAP_EXT_TAIL));
    clap_event_transport_t tick {};
    tick.header = { sizeof (tick), frames / 2, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
    tick.flags = CLAP_TRANSPORT_HAS_TEMPO;
    tick.tempo = 60.;
    clap_input_events_t ticks { &tick,
        [] (const clap_input_events_t*) { return 1u; },
        [] (const clap_input_events_t* list, uint32_t) {
            return &static_cast<const clap_event_transport_t*> (list->ctx)->header;
        } };
    for (bool ramp : { false, true })
    {
        plugin->reset (plugin);
        transport.flags = CLAP_TRANSPORT_HAS_TEMPO;
        transport.tempo = 120.;
        transport.tempo_inc = ramp ? -60. / frames : 0.;
        block.in_events = ramp ? &events : &ticks;
        process();
        require (tail && tail->get (plugin) == 40800, "CLAP missed an in-block tempo change");
        block.in_events = &events;
        transport.flags = CLAP_TRANSPORT_IS_PLAYING;
        for (int i = 0; i < 12; ++i) process();
        checkEchoes (24000, 36000);
    }

    // Restore between two host points, after this block took its snapshot.
    set (softlotus::decay, 5.);
    set (mix.param_id, 37.);
    const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    require (params, "CLAP parameter extension unavailable");
    for (bool flush : { false, true })
    {
        PausedClapEvents old (softlotus::decay, 1., mix.param_id, .8);
        if (flush) plugin->stop_processing (plugin);
        else old.points[1].header.time = frames / 2;
        block.in_events = &old.events;
        clap_process_status result = CLAP_PROCESS_CONTINUE;
        std::thread audio ([&] {
            if (flush) params->flush (plugin, block.in_events, &replies);
            else result = plugin->process (plugin, &block);
        });
        old.paused.arrive_and_wait();
        const bool loaded = state.load (plugin);
        old.paused.arrive_and_wait();
        audio.join();
        block.in_events = &events;
        if (flush) require (plugin->start_processing (plugin), "Cannot resume after parameter flush");
        else block.steady_time += frames;
        CLAPState saved;
        require (loaded && result != CLAP_PROCESS_ERROR && saved.save (plugin) && saved.bytes == state.bytes,
                 "An older CLAP callback overwrote part of a restored session");
        process();
        require (saved.save (plugin) && saved.bytes == state.bytes, "CLAP replayed a stale event after restore");
    }
    plugin->stop_processing (plugin);
    plugin->deactivate (plugin);
}

// The paused-event tests enforce an ordering. Here autosave, recall and host
// readback run alongside processing, with no ordering inside a round.
void checkConcurrentState (const clap_plugin_t* plugin, clap_process_t block, const clap_plugin_tail_t* tail)
{
    using namespace softlotus::effects;
    const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    CLAPState initial, saved;
    require (params && initial.save (plugin) && initial.bytes.size() >= sizeof (softlotus::SoundValues),
             "Cannot capture the initial CLAP sound");
    const auto automated = [&] (double amount) {
        auto expected = initial.bytes;
        const double mix = 100. - amount;
        std::memcpy (expected.data() + fxID (shimmer) * sizeof (double), &amount, sizeof (amount));
        std::memcpy (expected.data() + fxID (outputMix) * sizeof (double), &mix, sizeof (mix));
        return expected;
    };
    const auto low = automated (25.), high = automated (75.);
    constexpr int rounds = 32;
    std::barrier<> next { 2 };
    bool rendered = true;
    std::thread audio ([&] {
        clap_event_param_value_t point {};
        point.header = { sizeof (point), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        point.note_id = point.port_index = point.channel = point.key = -1;
        std::array points { point, point };
        points[0].param_id = fxID (shimmer);
        points[1].param_id = fxID (outputMix);
        points[1].header.time = block.frames_count / 2;
        clap_input_events_t events { points.data(), [] (const clap_input_events_t*) { return 2u; },
            [] (const clap_input_events_t* list, uint32_t i) {
                return &static_cast<const clap_event_param_value_t*> (list->ctx)[i].header;
            } };
        block.in_events = &events;
        for (int i = 0; i < rounds; ++i)
        {
            points[0].value = i % 2 ? .75 : .25;
            points[1].value = 1. - points[0].value;
            block.steady_time += block.frames_count;
            next.arrive_and_wait();
            rendered &= plugin->process (plugin, &block) != CLAP_PROCESS_ERROR;
        }
    });
    bool coherent = true;
    for (int i = 0; i < rounds; ++i)
    {
        next.arrive_and_wait();
        if (i % 4 == 0) coherent &= initial.load (plugin);
        for (int read = 0; read < 4; ++read)
        {
            double mix = 0.;
            coherent &= params->get_value (plugin, fxID (outputMix), &mix) && mix > 0. && mix <= 1.;
            coherent &= tail->get (plugin) > 0;
            coherent &= saved.save (plugin) && (saved.bytes == initial.bytes || saved.bytes == low || saved.bytes == high);
        }
    }
    audio.join();
    require (rendered && coherent && saved.save (plugin) && saved.bytes == high,
             "Concurrent CLAP readback lost or split a block of automation");
    require (initial.load (plugin), "Cannot reset after concurrent CLAP playback");
}

void checkAudio (const clap_plugin_t* plugin, uint32_t inputs, uint32_t outputs)
{
    const auto* ports = static_cast<const clap_plugin_audio_ports_t*> (
        plugin->get_extension (plugin, CLAP_EXT_AUDIO_PORTS));
    require (ports != nullptr, "CLAP audio ports are unavailable");
    for (bool input : { true, false })
    {
        clap_audio_port_info_t port {};
        require (ports->count (plugin, input) == 1 && ports->get (plugin, 0, input, &port)
                     && port.channel_count == (input ? inputs : outputs), "Incorrect CLAP bus layout");
    }

    constexpr int frames = 256;
    require (plugin->activate (plugin, 48000, frames, frames), "CLAP activation failed");
    const auto* latency = static_cast<const clap_plugin_latency_t*> (plugin->get_extension (plugin, CLAP_EXT_LATENCY));
    require (latency && latency->get (plugin) == 0, "Expected zero CLAP latency");
    const int previousRequests = restartRequests, previousChanges = latencyChanges;
    plugin->reset (plugin);
    plugin->on_main_thread (plugin); // Drain any restart queued by the audio-thread reset.
    require (latency->get (plugin) == 0 && restartRequests == previousRequests && latencyChanges == previousChanges,
             "CLAP reset requested a restart or a latency change");
    require (plugin->start_processing (plugin), "CLAP processing could not start");

    std::array<float, frames> leftIn {}, rightIn {}, leftOut {}, rightOut {};
    leftIn.front() = rightIn.front() = 0.5f;
    float* in[] { leftIn.data(), inputs == 2 ? rightIn.data() : nullptr };
    float* out[] { leftOut.data(), rightOut.data() };
    clap_audio_buffer_t input { in, nullptr, inputs, 0, 0 };
    clap_audio_buffer_t output { out, nullptr, outputs, 0, 0 };
    clap_input_events_t inputEvents {};
    inputEvents.size = [] (const clap_input_events_t*) -> uint32_t { return 0; };
    inputEvents.get = [] (const clap_input_events_t*, uint32_t) -> const clap_event_header_t* { return nullptr; };
    clap_output_events_t outputEvents {};
    outputEvents.try_push = [] (const clap_output_events_t*, const clap_event_header_t*) { return true; };
    clap_process_t block {};
    block.frames_count = frames;
    block.audio_inputs = &input;
    block.audio_outputs = &output;
    block.audio_inputs_count = block.audio_outputs_count = 1;
    block.in_events = &inputEvents;
    block.out_events = &outputEvents;

    bool heardTail = false, heardSpread = false;
    for (int i = 0; i < 100; ++i)
    {
        block.steady_time = i * frames;
        require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR, "CLAP processing failed");
        for (const auto& channel : { leftOut, rightOut })
        {
            require (std::all_of (channel.begin(), channel.end(), [] (float x) { return std::isfinite (x); }),
                     "CLAP returned non-finite audio");
            if (i > 0)
                heardTail |= std::any_of (channel.begin(), channel.end(), [] (float x) { return std::abs (x) > 1e-6f; });
        }
        heardSpread |= rightOut != leftOut && std::any_of (rightOut.begin(), rightOut.end(),
            [] (float x) { return std::abs (x) > 1e-6f; });
        leftIn.fill (0);
        rightIn.fill (0);
    }
    const auto* tail = static_cast<const clap_plugin_tail_t*> (plugin->get_extension (plugin, CLAP_EXT_TAIL));
    require (tail && std::abs (double (tail->get (plugin)) - 900001) <= 1, "Incorrect CLAP default tail");
    if (inputs == 2 && outputs == 2)
    {
        leftIn.front() = .25f;
        checkConcurrentState (plugin, block, tail);
    }
    if (inputs == 1 && outputs == 2)
    {
        clap_event_transport_t transport {};
        transport.flags = CLAP_TRANSPORT_HAS_TEMPO;
        transport.tempo = 60.;
        block.transport = &transport;
        block.steady_time += frames;
        require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR
                 && std::abs (double (tail->get (plugin)) - 1410001) <= 1, "CLAP tempo did not retime the tail");
        for (double invalid : { 0., -1., std::numeric_limits<double>::quiet_NaN() })
        {
            transport.tempo = invalid;
            block.steady_time += frames;
            require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR
                     && std::abs (double (tail->get (plugin)) - 1410001) <= 1, "CLAP lost the last valid tempo");
        }
        transport.tempo = 120.;
        block.steady_time += frames;
        require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR
                 && std::abs (double (tail->get (plugin)) - 900001) <= 1, "CLAP tempo reset failed");
        clap_event_param_value_t decay {};
        decay.header = { sizeof (decay), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        decay.param_id = softlotus::decay;
        decay.value = 1;
        decay.note_id = decay.port_index = decay.channel = decay.key = -1;
        inputEvents.ctx = &decay;
        inputEvents.size = [] (const clap_input_events_t*) -> uint32_t { return 1; };
        inputEvents.get = [] (const clap_input_events_t* events, uint32_t) {
            return &static_cast<const clap_event_param_value_t*> (events->ctx)->header;
        };
        tailChanges = 0;
        for (int i = 0; i < 2; ++i)
        {
            block.steady_time += frames;
            require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR, "CLAP automation failed");
        }
        const auto wetTail = tail->get (plugin);
        require (tailChanges == 1 && wetTail > 60 * 48000, "Incorrect CLAP tail update");

        // A host can stop processing but leave the plug-in active. A flush
        // must announce the new tail before the next process() call.
        const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
        clap_event_param_value_t mix = decay;
        mix.param_id = fxID (softlotus::effects::outputMix);
        inputEvents.ctx = &mix;
        for (double amount : { 0., 1. })
        {
            plugin->stop_processing (plugin);
            mix.value = amount;
            tailChanges = 0;
            params->flush (plugin, &inputEvents, &outputEvents);
            require (tailChanges == 1 && tail->get (plugin) == (amount == 0. ? 0u : wetTail),
                     "Active CLAP flush missed a tail change");
            params->flush (plugin, &inputEvents, &outputEvents);
            require (plugin->start_processing (plugin), "CLAP restart after flush failed");
            block.steady_time += frames;
            require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR && tailChanges == 1,
                     "CLAP repeated a tail notification after flush");
        }
    }
    plugin->stop_processing (plugin);
    plugin->deactivate (plugin);
    require (heardTail, "CLAP impulse produced no reverb tail");
    if (outputs == 2) require (heardSpread, "CLAP lost stereo spread");
}
}

int main (int argc, char** argv)
{
    try
    {
        require (argc == 3, "Expected the CLAP module and plug-in paths");
#ifdef _WIN32
        const auto module = LoadLibraryA (argv[1]);
        require (module != nullptr, "Could not load CLAP module");
        const auto* entry = reinterpret_cast<const clap_plugin_entry_t*> (GetProcAddress (module, "clap_entry"));
#else
        const auto module = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
        if (! module)
            throw std::runtime_error (dlerror());
        const auto* entry = static_cast<const clap_plugin_entry_t*> (dlsym (module, "clap_entry"));
#endif
        require (entry && clap_version_is_compatible (entry->clap_version) && entry->init (argv[2]),
                 "CLAP entry initialization failed");
        const auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
        require (factory && factory->get_plugin_count (factory) == 1, "Expected one CLAP plug-in");
        const auto* descriptor = factory->get_plugin_descriptor (factory, 0);
        require (descriptor && std::string_view (descriptor->id) == "io.github.yasuyuki-baba.SoftLotus"
                     && descriptor->version && std::string_view (descriptor->version) == PLUG_VERSION_STR
                     && std::string_view (descriptor->vendor) == "babab"
                     && std::string_view (descriptor->name) == "Soft Lotus Reverb", "Unexpected CLAP descriptor");

        clap_host_t host { CLAP_VERSION, nullptr, "Soft Lotus Tests", "babab", "", "1.0.0" };
        host.get_extension = [] (const clap_host_t*, const char* id) -> const void* {
            static const clap_host_tail_t tail { [] (const clap_host_t*) { ++tailChanges; } };
            static const clap_host_latency_t latency { [] (const clap_host_t*) { ++latencyChanges; } };
            if (std::string_view (id) == CLAP_EXT_LATENCY) return &latency;
            return std::string_view (id) == CLAP_EXT_TAIL ? &tail : nullptr;
        };
        host.request_restart = [] (const clap_host_t*) { ++restartRequests; };
        host.request_process = host.request_callback = [] (const clap_host_t*) {};
        const auto createPlugin = [&] {
            const auto* plugin = factory->create_plugin (factory, &host, descriptor->id);
            require (plugin && plugin->init (plugin), "CLAP plug-in initialization failed");
            return plugin;
        };
        if (softlotus::bench::HostBenchmark::enabled())
        {
            softlotus::bench::HostBenchmark suite ("clap");
            benchmarkProcessing (suite, createPlugin);
        }
        else
        {
            const auto* plugin = createPlugin();
            checkDecimalInput (plugin);
            // Exercise a host with a decimal comma when the system provides that locale.
            const std::string originalLocale = std::setlocale (LC_NUMERIC, nullptr);
            if (std::setlocale (LC_NUMERIC, "de_DE.UTF-8"))
            {
                checkDecimalInput (plugin);
                std::setlocale (LC_NUMERIC, originalLocale.c_str());
            }
            checkState (plugin);
            const auto* configs = static_cast<const clap_plugin_audio_ports_config_t*> (
                plugin->get_extension (plugin, CLAP_EXT_AUDIO_PORTS_CONFIG));
            require (configs && configs->count (plugin) == 3, "Expected three CLAP layouts");
            // Preserve the original stereo default and mono configuration index.
            uint32_t index = 0;
            for (const auto& [inputs, outputs] : { std::pair { 2u, 2u }, std::pair { 1u, 1u }, std::pair { 1u, 2u } })
            {
                clap_audio_ports_config_t config {};
                require (configs->get (plugin, index, &config) && config.main_input_channel_count == inputs
                         && config.main_output_channel_count == outputs, "Incorrect CLAP port configuration");
                if (index != 0) require (configs->select (plugin, config.id), "CLAP layout rejected");
                checkAudio (plugin, inputs, outputs);
                ++index;
            }
            plugin->destroy (plugin);
            host.get_extension = [] (const clap_host_t*, const char*) -> const void* { return nullptr; };
            plugin = createPlugin();
            checkLocalTail (plugin);
            plugin->destroy (plugin);
            std::cout << "CLAP descriptor and mono/stereo processing passed\n";
        }
        entry->deinit();
#ifdef _WIN32
        FreeLibrary (module);
#else
        dlclose (module);
#endif
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
