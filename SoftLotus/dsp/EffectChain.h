#pragma once

#include "../Parameters.h"
#include "Routing.h"
#include "Simd.h"
#include "effects/FXParameters.h"

#include <numbers>
#include <type_traits>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <xmmintrin.h>
#endif

namespace softlotus
{
class EffectChain
{
public:
    void reset (double sampleRate, const Parameters& parameters, bool enableSymphonic = true,
                const effects::FXParameters& fx = effects::defaultFXParameters(), double bpm = 120.);
    int latencySamples() const { return 0; }
    bool tailTransitioning() const;
    bool reverbIdle() const { return reverb.isIdle(); }
    void setFXParameters (const effects::FXParameters& settings, double bpm = 120.);

    // Optional one-to-one targets for a contiguous run of audio. Every other
    // control is constant for the run. The caller owns the data until return.
    struct Automation
    {
        float mix, frequency, seconds;
        double tempo;
    };

    template<typename Sample>
    void process (const Sample* const* inputs, int inputChannels, Sample* const* outputs,
                  int outputChannels, int frames, Parameters parameters, const Automation* targets = nullptr)
    {
        if (frames <= 0)
            return;

        [[maybe_unused]] const ScopedNoDenormals noDenormals;
        if (targets) parameters[decay] = targets[0].seconds;
        update (parameters);
        int firstFrame = 0;
#if SOFTLOTUS_HAS_SIMD4
        if constexpr (std::is_same_v<Sample, float> || std::is_same_v<Sample, double>)
        {
            if (frames >= tileSize && modulationFade.current == 1 && !modulationFade.remaining && !chainTap.moving()
                && !spaceFade.remaining && !routeFade.remaining && !routeWarmup && !modulationSend.remaining)
            {
                if ((inputChannels == 1 || inputChannels == 2) && outputChannels == 2)
                {
                    const Sample* stereo[] { inputs[0], inputs[inputChannels - 1] };
                    firstFrame = processStereoTiles (stereo, outputs, frames, targets);
                }
                else if (!inputChannels && !outputChannels && !targets)
                    firstFrame = processStereoTiles<float> (nullptr, nullptr, frames, nullptr);
            }
        }
#endif
        for (int frame = firstFrame; frame < frames; ++frame)
        {
            const Sample left = inputChannels > 0 ? inputs[0][frame] : Sample {};
            const Sample right = inputChannels > 1 ? inputs[1][frame] : left;
            if (targets)
            {
                automateInput (targets[frame]);
                automateTempo (targets[frame]);
                automateDecay (targets[frame]);
                automateMix (targets[frame]);
            }
            const auto result = processFrame (static_cast<float> (left), static_cast<float> (right));
            const Sample mix = static_cast<Sample> (outputMixRamp.next());
            if (outputChannels == 1)
            {
                // Fold both returns down at unity gain for a centered signal.
                const Sample wet = (Sample (result[0]) + Sample (result[1])) * Sample { 0.5 };
                outputs[0][frame] = mix == Sample { 1 } ? wet : blendOutput (left, wet, mix);
                continue;
            }
            for (int channel = 0; channel < outputChannels; ++channel)
            {
                const Sample wet = channel < 2 ? static_cast<Sample> (result[channel]) : Sample {};
                if (mix == Sample { 1 } || channel >= 2)
                    outputs[channel][frame] = wet;
                else
                {
                    const Sample dry = channel == 0 ? left : right;
                    outputs[channel][frame] = blendOutput (dry, wet, mix);
                }
            }
        }
    }

private:
#if SOFTLOTUS_HAS_SIMD4
    static constexpr int tileSize = 16;
    template<typename Sample> using Tile = std::array<std::array<Sample, 2>, tileSize>;
    using StereoTile = Tile<float>;
    template<typename Sample>
    int processStereoTiles (const Sample* const* inputs, Sample* const* outputs, int frames, const Automation* targets);
    void processPreDelayTile (StereoTile& wet);
    void mixStereoTile (const StereoTile& dry, const StereoTile& wet, float* left, float* right, const Automation* targets);
    void mixStereoTile (const Tile<double>& dry, const StereoTile& wet, double* left, double* right, const Automation* targets);
#endif
    void automateInput (const Automation& targets);
    void automateTempo (const Automation& targets);
    void automateDecay (const Automation& targets);
    void automateMix (const Automation& targets);
    std::array<float, 2> prepareFrame (float left, float right);

    template<typename Sample>
    static Sample blendOutput (Sample dry, Sample wet, Sample mix)
    {
        if (!std::isfinite (dry)) dry = Sample {};
        if constexpr (std::is_same_v<Sample, float>)
            return simd::interpolateSample (dry, wet, mix);
        else
            return std::lerp (dry, wet, mix);
    }

    // Preserve the host thread's floating-point mode across processing.
    struct ScopedNoDenormals
    {
#if defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH)
        static constexpr bool hardwareFlush = false;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
        ScopedNoDenormals() { _mm_setcsr (previous | 0x8040); }
        ~ScopedNoDenormals() { _mm_setcsr (previous); }
        unsigned previous = _mm_getcsr();
        static constexpr bool hardwareFlush = true;
#elif defined(__aarch64__) && !defined(_MSC_VER)
        ScopedNoDenormals()
        {
            asm volatile ("mrs %0, fpcr" : "=r" (previous));
            const auto mode = previous | (1UL << 24);
            asm volatile ("msr fpcr, %0" : : "r" (mode));
        }
        ~ScopedNoDenormals() { asm volatile ("msr fpcr, %0" : : "r" (previous)); }
        unsigned long previous;
        static constexpr bool hardwareFlush = true;
#else
        static constexpr bool hardwareFlush = false;
#endif
    };

    static float flushTiny (float sample)
    {
        if constexpr (ScopedNoDenormals::hardwareFlush)
            return sample;
        return std::abs (sample) < 1.0e-25f ? 0.0f : sample;
    }

    using Stereo = std::array<float, 2>;
    friend struct IsolatedEffects;
    struct Emphasis
    {
        void reset (double rate, double zeroTime, double poleTime);
        Stereo process (Stereo input);
        Stereo history {};
        float pole = 0, gain = 1;
    };
    Emphasis preEmphasis, deEmphasis;
    void finishFrame (Stereo& wet);

    template<class T>
    struct LinearRamp
    {
        void reset (T value, int samples)
        {
            current = target = value;
            step = 0;
            length = std::max (1, samples);
            remaining = 0;
        }
        void setTarget (T value)
        {
            if (value == target) return;
            target = value;
            remaining = length;
            step = (target - current) / static_cast<T> (length);
        }
        T next()
        {
            if (remaining > 0)
                current = --remaining == 0 ? target : current + step;
            return current;
        }
        void configure (T value, int samples, bool initial)
        {
            if (initial) reset (value, samples);
            else if (target != value)
            {
                length = std::max (1, samples);
                setTarget (value);
            }
        }
        T current = 0, target = 0, step = 0;
        int length = 1, remaining = 0;
    };
    using Ramp = LinearRamp<float>;

    // Finish a two-head crossfade before taking the latest automation value.
    // Neither read head moves during the fade, so repeats keep their pitch.
    template<class Tap>
    struct TapFade
    {
        Tap previous {}, current {}, requested {};
        Ramp fade;
        bool pending = false;
        void request (Tap tap)
        {
            requested = tap;
            pending = tap != current;
        }
        void reset (Tap tap, int length)
        {
            previous = current = requested = tap;
            pending = false;
            fade.reset (1, length);
        }
        bool moving() const { return fade.remaining || pending; }
        float next()
        {
            if (pending && !fade.remaining)
            {
                pending = false;
                previous = current;
                current = requested;
                fade.reset (0, fade.length);
                fade.setTarget (1);
            }
            return fade.next();
        }
    };

    struct Filter
    {
        void configure (double sampleRate, float cutoff);
        void setPrewarpedCutoff (float value)
        {
            g = value;
            h = 1.0f / (1.0f + g * (std::numbers::sqrt2_v<float> + g));
        }
        float process (float input, bool highPass);
        float g = 0.0f, h = 1.0f, state1 = 0.0f, state2 = 0.0f;
    };

    struct DelayLine
    {
        void reset (int size);
        float diffuse (float input, float gain = 0.56f)
        {
            return diffuse (input, gain, buffer[position]);
        }
        float diffuse (float input, float gain, float delayed)
        {
            // Unity-magnitude all-pass: spread an attack over time without boosting
            // individual frequencies as it passes through the cascade.
            const auto output = delayed - gain * input;
            push (input + gain * output);
            return output;
        }
        float front (auto valid) const
        {
            return valid >= buffer.size() ? buffer[position] : 0.f;
        }
        void push (float value)
        {
            buffer[position] = flushTiny (value);
            if (++position == buffer.size())
                position = 0;
        }
        std::vector<float> buffer;
        size_t position = 0;
    };

    struct StereoDelay
    {
        void reset (double rate, float feedback, float pan);
        double tempo = 120.;
        bool hasReverbHistory() const { return reverbFrames[0] || reverbFrames[1]; }
        bool transitioning() const
        {
            if (active.remaining) return true;
            if (active.current == 0) return false;
            if (mixAmount.remaining) return true;
            return mixAmount.current > 0 && (taps.moving() || feedbackRamp.remaining || outputLevel.remaining);
        }
        void configure (double rate, const effects::FXParameters& fx);
        void retime (double rate, const effects::FXParameters& fx);
        void setFeedback (float feedback);
        void restartRecording();
        Stereo process (const Stereo& input, bool wetOnly = false, bool reverbInput = false);

    private:
        void clearHistory();
        std::array<DelayLine, 2> echoes;
        TapFade<std::array<size_t, 2>> taps;
        size_t validFrames = 0;
        std::array<size_t, 2> reverbFrames {};
        std::array<int, 2> wetFilterFrames {};
        int filterMemory = 0;
        std::array<float, 2> previousReturn {};
        std::array<float, 2> returnBass {};
        float returnBassCoefficient = 0.0f;
        bool configured = false;
        Ramp feedbackRamp, balance, outputLevel, mixAmount, active, writeGain;
    };

    struct Symphonic
    {
        void reset (double rate, bool enabled);
        void clearHistory();
        void configure (double rate, const effects::FXParameters& fx);
        std::array<float, 2> process (std::array<float, 2> input);
        bool isAvailable() const { return available; }
#if SOFTLOTUS_HAS_SIMD4
        void processTile (StereoTile& wet);
#endif

    private:
        using Voices = std::array<float, 3>;
        struct Stage
        {
            void reset (double rate);
            void setStep (double cyclesPerSample);
            Voices nextSweeps();
            Voices process (Voices input, float depth);

            std::vector<float> buffer; // Three contiguous rings with a shared write index.
            float baseDelay = 0;
            int samplesUntilSync = 0;
            double phase = 0, step = 0, sine = 0, cosine = 1, stepSine = 0, stepCosine = 1;
            size_t index = 0;
        };
        using Stereo = std::array<float, 2>;
        Stereo combine (Stereo input, float left, float center, float right);
        Stage firstStage, secondStage;
        Filter sideHighPass;
        std::array<DelayLine, 2> sideDiffusers;
        Ramp depth, secondDepth, sideGain, correction;
        Ramp outputLevel, mixAmount, voiceLevel, centerLevel, outerLevel, ratioLimit;
        bool configured = false;
        double tapHeadroom = 0.67;
        int tapHoldFrames = 0, tapHoldRemaining = 0;
        double tapGain = 1, tapTarget = 1, tapAttack = 0, tapRelease = 0;
        float tracking = 0, referencePower = 0, mixedPower = 0;
        bool available = true;
    };

    // The two parts of the live route change at independent fade boundaries.
    Routing routing;
    Ramp routeFade, modulationFade, parallelFade, modulationSend;
    int routeWarmup = 0;
    Stereo modulate (Stereo input);
    Stereo parallelSpace (Stereo input);
    Ramp spaceFade, hallShare, spaceMix, spaceGain, thresholdGain;
    StereoDelay delay;
    Symphonic symphonic;

    float equalizeInput (int channel, float input);
    float compressInput (float detector);
    effects::FXParameters fx = effects::defaultFXParameters();
    bool fxConfigured = false;
    Ramp compFade, compAttack, compMakeupGain, compExponent, eqFade;
    float compRelease = 0, compEnvelope = 0;
    std::array<float, 2> bass {}, eqState1 {}, eqState2 {}, treble {};
    struct EqualizerSettings
    {
        float low, high, level, bassPole, treblePole;
        std::array<double, 4> bell; // b0, b1, b2, a2
        bool operator== (const EqualizerSettings&) const = default;
    };
    EqualizerSettings eq {}, eqStart {}, eqTarget {};
    std::array<float, 4> bellCoefficients {};
    double eqBellGain = 1.;
    float eqBellFrequency = 0;
    bool eqShelvesMoving = false;
    Ramp eqBlend;
    struct EQChanges { bool initial, low, high, mid, level; };
    void configureEQ (EQChanges changes);
    void advanceEQ();

    void update (const Parameters& parameters);
    std::array<float, 2> processFrame (float left, float right);
    std::array<float, 2> preDelayFrame (const std::array<float, 2>& input);

    struct Reverb
    {
        float wetAmount() const { return active.current * mixAmount.current; }
        bool isIdle() const { return validFrames == 0; }
        bool transitioning() const
        {
            if (active.remaining) return true;
            if (active.current == 0) return false;
            if (mixAmount.remaining) return true;
            if (mixAmount.current == 0) return false;
            return wetTap.moving() || shimmerAmount.remaining || outputLevel.remaining
                || tailNetwork.transitioning();
        }
        void reset (double rate);
        void configure (const effects::FXParameters& fx);
        void setDecay (float seconds);
        Stereo process (const Stereo& input, bool wetOnly = false, bool* recordedWet = nullptr);

    private:
        struct FeedbackNetwork
        {
            void reset (double rate);
            void setDecay (float seconds, int length, bool initial);
            void advance();
            bool transitioning() const { return damping.remaining || bassCut.remaining || attenuation.front().remaining; }
            Stereo process (const Stereo& input, auto valid);

            struct ModulatedAllPass
            {
                using Frame = std::array<float, 4>;
                void reset (double rate, size_t stage);
                void process (Frame& input, auto valid);

                std::vector<Frame> ring;
                size_t position = 0;
                std::array<size_t, 4> lengths {};
                std::array<double, 4> sine {}, cosine {}, stepSine {}, stepCosine {}, initialSine {}, initialCosine {};
                float center = 0;
            };

            std::array<ModulatedAllPass, 3> scatter;
            std::array<DelayLine, 4> delay, diffuser;
            std::array<float, 4> previous {}, filtered {}, bass {};
            float bassRate = 0;
            Ramp damping, bassCut;
            // All lanes share one fade duration. Round only the final normalized gains to float.
            std::array<LinearRamp<double>, 4> attenuation;
            std::array<float, 4> gains {};
            void normalizeGains();
        };

        void clearHistory();
        Stereo renderWet (float input, float blend, double phaseTime, auto valid);
        size_t validFrames = 0;
        int quietFrames = 0, quietWindow = 0;

        struct Diffusion
        {
            void reset (double rate, int channel);
            float scatter (float input, auto valid);
            float diffuseReflections (float input, auto valid);
            float spreadTail (float input, const std::array<float, 2>& taps, auto valid);

            std::array<DelayLine, 4> early;
            std::array<DelayLine, 9> reflections;
            std::array<DelayLine, 5> late;
            DelayLine upperBand, tailDelay;
            float high = 0, low = 0, highRate = 0, lowRate = 0;
        };

        struct Bell
        {
            void reset (double rate, double hz, double q, double db);
            void clear() { s1 = s2 = {}; }
            float process (size_t channel, float input);

            float b0 = 1, b1 = 0, b2 = 0, a2 = 0;
            Stereo s1 {}, s2 {};
        };

        Bell warmth, presence;
        // Feed-forward octave return. Buffers are allocated only at reset.
        struct Choir
        {
            using Frame = std::array<float, 4>;
            struct Voice
            {
                std::vector<float> window;
                size_t phase = 0, delay = 0;
                double cycle = 0, step = 0;
            };
            struct Stage
            {
                std::vector<Frame> ring;
                std::array<size_t, 4> length {};
                size_t position = 0;
            };
            void reset (double rate);
            void clear();
            Stereo process (Stereo input, float amount);
            std::vector<Stereo> history;
            size_t write = 0, valid = 0;
            std::array<Voice, 4> voices;
            std::array<Stage, 8> stages;
            std::array<Filter, 2> low, high, antiAlias;
            float softG = 0, brightG = 0;
            struct Formant
            {
                void reset (double rate, Frame centers, double q, double db, float sweep);
                void process (Frame& input, const Frame& motion);
                Frame gain {}, center {}, range {}, pole {}, s1 {}, s2 {};
            };
            Formant vowel, air;
            float driftSamples = 0;
        } choir;
        Ramp shimmerAmount;
        std::array<Diffusion, 2> diffusion;
        std::array<double, 2> sweepSin {}, sweepCos {}, stepSin {}, stepCos {};
        int sweepRemaining = 0;
        double time = 0, secondsPerSample = 0, samplesPerMs = 0;
        std::array<Filter, 2> reflectionHighPass, reflectionLowPass, reverbLowPass;
        FeedbackNetwork tailNetwork;
        float highDecay = 0.0f;
        std::array<DelayLine, 4> entranceDiffusers;
        TapFade<float> wetTap;
        std::vector<float> wetHistory;
        size_t wetIndex = 0;
        bool configured = false;
        float decaySeconds = 0.0f;
        Ramp outputLevel, mixAmount, active;
    };

    Reverb reverb;

    struct StereoSpread
    {
        void reset (double rate);
        void process (Stereo& wet);

        Ramp amount;
        DelayLine onset;
        std::array<DelayLine, 5> diffusers;
        size_t valid = 0;
        float midRate = 0, sideRate = 0;
        float lowMid = 0, lowMid2 = 0, lowSide = 0;
    };
    StereoSpread spread;

    struct PeakLimiter
    {
        void reset (double rate);
        void process (std::array<float, 2>& wet);

        double gain = 1, release = 0;
        int holdFrames = 0, remaining = 0;
    };
    PeakLimiter limiter;
    Ramp outputMixRamp;
    int preDelaySize = 0;
    std::vector<std::array<float, 2>> preDelayBuffer;
    Parameters cachedParameters {};
    bool parametersValid = false;
    double sampleRate = 44100.0;
    int preDelayIndex = 0;
    struct ChainTap
    {
        int offset;
        std::array<float, 4> weights;
        bool operator== (const ChainTap&) const = default;
    };
    TapFade<ChainTap> chainTap;
};
}
