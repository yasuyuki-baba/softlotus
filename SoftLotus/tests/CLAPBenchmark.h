#pragma once

#include "../bench/HostBenchmark.h"
#include "CLAPState.h"

#include <cmath>
#include <stdexcept>
#include <vector>

namespace
{
void benchmarkProcessing (softlotus::bench::HostBenchmark& suite, auto createPlugin)
{
    using namespace softlotus::effects;
    enum class Motion { steady, tempo, mix, routing, wake };
    const auto run = [&] (const char* name, Motion motion) {
        suite.run (name, [&] (int rate, int frames, auto measure) {
            const auto* plugin = createPlugin();
            using Events = std::vector<clap_event_param_value_t>;
            Events points;
            points.reserve (frames);
            const auto change = [&] (FXParameter param, double value, int offset = 0) {
                auto& event = points.emplace_back();
                event.header = { sizeof (event), static_cast<uint32_t> (offset), CLAP_CORE_EVENT_SPACE_ID,
                                 CLAP_EVENT_PARAM_VALUE, 0 };
                event.param_id = fxID (param);
                event.note_id = event.port_index = event.channel = event.key = -1;
                event.value = value;
            };
            clap_input_events_t events { &points,
                [] (const clap_input_events_t* list) {
                    return static_cast<uint32_t> (static_cast<const Events*> (list->ctx)->size());
                },
                [] (const clap_input_events_t* list, uint32_t i) {
                    return &(*static_cast<const Events*> (list->ctx))[i].header;
                } };
            clap_output_events_t replies { nullptr, [] (const clap_output_events_t*, const clap_event_header_t*) { return true; } };
            if (motion == Motion::tempo) change (delaySync, 1.);
            if (motion == Motion::mix) change (outputMix, 0.);
            if (!points.empty())
            {
                const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
                if (!params) throw std::runtime_error ("Missing CLAP parameters");
                params->flush (plugin, &events, &replies);
            }

            if (!plugin->activate (plugin, rate, frames, frames))
                throw std::runtime_error ("CLAP benchmark activation failed");
            const auto* latency = static_cast<const clap_plugin_latency_t*> (plugin->get_extension (plugin, CLAP_EXT_LATENCY));
            if (!latency || !plugin->start_processing (plugin))
                throw std::runtime_error ("Cannot start CLAP benchmark");
            clap_event_transport_t transport {};
            transport.header = { sizeof (transport), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
            transport.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_IS_PLAYING;
            transport.tempo = 120.;
            clap_process_t process {};
            process.transport = &transport;
            process.frames_count = frames;
            process.audio_inputs_count = process.audio_outputs_count = 1;
            process.in_events = &events;
            process.out_events = &replies;
            const int interval = static_cast<int> (std::round (rate / (5. * frames)));
            measure ([&] (int block, float** input, float** output, auto timed) {
                clap_audio_buffer_t in { input, nullptr, 2, 0, 0 }, out { output, nullptr, 2, 0, 0 };
                process.audio_inputs = &in;
                process.audio_outputs = &out;
                points.clear();
                bool switching = false;
                if (motion == Motion::tempo)
                {
                    // Sweep 100 to 140 BPM and back over four seconds.
                    const auto phase = process.steady_time % (4 * rate);
                    transport.tempo = 140. - 20. * std::abs (phase - 2 * rate) / rate;
                    transport.tempo_inc = (phase < 2 * rate ? 20. : -20.) / rate;
                }
                else if (motion == Motion::mix)
                {
                    // Match the VST3 ramp with an explicit point per sample.
                    for (int i = 0; i < frames; ++i)
                    {
                        const auto phase = (process.steady_time + i + 1) % (2 * rate);
                        change (outputMix, 1. - std::abs (double (phase) / rate - 1.), i);
                    }
                }
                else if (motion == Motion::routing && block % interval == 0)
                {
                    const bool reverse = (block / interval) % 2;
                    change (reverbFirst, reverse);
                    change (modPre, !reverse);
                    switching = true;
                }
                else if (motion == Motion::wake && block && block % 16 == 0)
                {
                    // One missing buffer exercises the bounded silent catch-up.
                    process.steady_time += frames;
                    switching = true;
                }
                if (timed ([&] { return plugin->process (plugin, &process); }, switching) == CLAP_PROCESS_ERROR)
                    throw std::runtime_error ("CLAP benchmark processing failed");
                process.steady_time += frames;
            }, latency->get (plugin));
            plugin->stop_processing (plugin);
            plugin->deactivate (plugin);
            plugin->destroy (plugin);
        });
    };
    run ("steady", Motion::steady);
    run ("tempo_ramp", Motion::tempo);
    run ("dense_mix", Motion::mix);
    run ("routing_switch", Motion::routing);
    run ("wake", Motion::wake);
}
}
