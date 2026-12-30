#pragma once

#include "../bench/HostBenchmark.h"
#include "VST3TestHost.h"

namespace
{
void benchmarkProcessing (softlotus::bench::HostBenchmark& suite, auto createComponent)
{
    using namespace softlotus::effects;
    constexpr ParamID fx = softlotus::parameterCount;
    enum class Motion { steady, ramp, program, routing };
    const auto run = [&] (const char* name, Motion motion, ParamID id = kNoParamId) {
        suite.run (name, [&] (int rate, int frames, auto measure) {
#if defined(__linux__)
            auto loop = owned (new TimerLoop);
            auto component = createComponent (loop);
#else
            auto component = createComponent();
#endif
            auto controller = getInterface<IEditController> (*component, INLINE_UID_OF (IEditController));
            Changes point, modulation;
            point.id = id;
            if (motion == Motion::ramp)
            {
                // The host supplies only the endpoint. Sample -1 starts at zero.
                require (controller->setParamNormalized (id, 0.) == kResultOk, "VST3 ramp setup failed");
                point.firstOffset = frames - 1;
            }
            else if (motion == Motion::program)
            {
                for (int i = 0; i < controller->getParameterCount(); ++i)
                {
                    ParameterInfo info {};
                    if (controller->getParameterInfo (i, info) == kResultOk && (info.flags & ParameterInfo::kIsProgramChange))
                        point.id = info.id;
                }
                require (point.id != kNoParamId, "VST3 program parameter missing");
            }
            else if (motion == Motion::routing)
            {
                modulation.id = fx + modPre;
                point.other = &modulation;
            }

            processStereo (*component, rate, frames, [&] (IAudioProcessor& processor, ProcessData& data) {
                const int interval = std::max (1, static_cast<int> (std::round (rate / (5. * frames))));
                measure ([&] (int block, float** input, float** output, auto timed) {
                    data.inputs->channelBuffers32 = input;
                    data.outputs->channelBuffers32 = output;
                    data.processContext->projectTimeSamples = int64 (block) * frames;
                    const bool switching = (motion == Motion::program || motion == Motion::routing) && block % interval == 0;
                    data.inputParameterChanges = motion == Motion::ramp || switching ? &point : nullptr;
                    if (motion == Motion::ramp)
                    {
                        const auto phase = (data.processContext->projectTimeSamples + frames) % (2 * rate);
                        point.value = 1. - std::abs (double (phase) / rate - 1.);
                    }
                    else if (switching && motion == Motion::program)
                    {
                        constexpr int count = softlotus::factoryPresets.size();
                        point.value = double ((block / interval + 1) % count) / (count - 1);
                    }
                    else if (switching)
                    {
                        point.value = (block / interval) % 2;
                        modulation.value = 1. - point.value;
                    }
                    require (timed ([&] { return processor.process (data); }, switching) == kResultOk,
                             "VST3 benchmark processing failed");
                }, processor.getLatencySamples());
            });
        });
    };
    run ("steady", Motion::steady);
    run ("mix_ramp", Motion::ramp, fx + outputMix);
    run ("eq_ramp", Motion::ramp, fx + eqFrequency);
    run ("decay_ramp", Motion::ramp, softlotus::decay);
    run ("program_switch", Motion::program);
    run ("routing_switch", Motion::routing, fx + reverbFirst);
}
}
